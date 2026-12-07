#include "simplify.h"

#include <stdlib.h>
#include <string.h>

#include "util.h"

#define LIT_UNDEF UINT32_MAX

/* Clause layout in the arena: size, flags, signature, literals. A clause
 * shortened by self-subsumption keeps its place; the tail goes unused. */
#define CLAUSE_HEADER 3u
#define FLAG_DELETED 1u
#define FLAG_QUEUED 2u /* waiting in the subsumption queue */
#define ARENA_LIMIT UINT32_MAX

#define TIME_CHECK_STEPS (1u << 16)

typedef struct OccList {
    uint32_t *data;
    size_t size, cap;
} OccList;

/* Sort key of an elimination candidate. */
typedef struct Candidate {
    uint32_t occs, var;
} Candidate;

struct Simplifier {
    uint32_t nvars;
    Proof *proof;
    int status;
    int stopped; /* work budget or time limit reached */

    uint32_t *arena;
    size_t arena_size, arena_cap;
    uint32_t *slots; /* clause offsets in creation order */
    size_t nslots, slots_cap;
    OccList *occs;      /* by literal: clauses containing it; deleted ones are dropped lazily */
    uint32_t *count;    /* by literal: live clauses containing it */
    uint8_t *mark;      /* by literal */
    uint8_t *eliminated; /* by variable */

    uint32_t *queue; /* clauses waiting for backward subsumption */
    size_t qhead, qsize, qcap;
    uint32_t *cand; /* snapshot of occurrence lists */
    size_t cand_size, cand_cap;
    uint32_t *tmp;
    size_t tmp_cap;
    uint32_t *res; /* resolvents of one elimination, each one its size then its literals */
    size_t res_size, res_cap;
    Candidate *vars;
    size_t vars_cap;
    Extension ext;

    uint64_t steps, next_check;
    uint64_t phase_end; /* the current phase stops past this step count */
    int phase_over;     /* the current phase spent its budget */
    uint64_t live_lits; /* literals of the live clauses */
    size_t occ_init;    /* first capacity of an occurrence list */
    double start_time, time_limit;
    SimplifyStats stats;
};

static inline uint32_t *clause_lits(const Simplifier *sp, uint32_t cref) { return sp->arena + cref + CLAUSE_HEADER; }
static inline uint32_t clause_size(const Simplifier *sp, uint32_t cref) { return sp->arena[cref]; }
static inline int is_deleted(const Simplifier *sp, uint32_t cref) { return (sp->arena[cref + 1] & FLAG_DELETED) != 0; }

/* One bit per variable modulo 32: if C's literals are all in D up to
 * polarity, sig(C) has no bit outside sig(D). */
static uint32_t signature(const uint32_t *lits, size_t n) {
    uint32_t sig = 0;
    for (size_t k = 0; k < n; k++)
        sig |= 1u << ((lits[k] >> 1) & 31u);
    return sig;
}

Simplifier *simplify_new(uint32_t nvars, Proof *proof) {
    Simplifier *sp = xcalloc(1, sizeof *sp);
    size_t nv = (size_t)nvars + 1, nl = 2 * (size_t)nvars + 2;
    sp->nvars = nvars;
    sp->proof = proof;
    sp->status = SIMPLIFY_DONE;
    sp->phase_end = UINT64_MAX;
    sp->occs = xcalloc(nl, sizeof *sp->occs);
    sp->count = xcalloc(nl, sizeof *sp->count);
    sp->mark = xcalloc(nl, sizeof *sp->mark);
    sp->eliminated = xcalloc(nv, sizeof *sp->eliminated);
    extension_init(&sp->ext);
    return sp;
}

void simplify_free(Simplifier *sp) {
    if (!sp)
        return;
    for (size_t l = 0; l < 2 * (size_t)sp->nvars + 2; l++)
        free(sp->occs[l].data);
    free(sp->occs);
    free(sp->count);
    free(sp->mark);
    free(sp->eliminated);
    free(sp->arena);
    free(sp->slots);
    free(sp->queue);
    free(sp->cand);
    free(sp->tmp);
    free(sp->res);
    free(sp->vars);
    extension_free(&sp->ext);
    free(sp);
}

void simplify_reserve(Simplifier *sp, size_t nclauses, size_t nlits) {
    if (nclauses < ARENA_LIMIT / CLAUSE_HEADER && nlits < ARENA_LIMIT - CLAUSE_HEADER * nclauses)
        sp->arena = xgrow(sp->arena, &sp->arena_cap, nlits + CLAUSE_HEADER * nclauses, sizeof *sp->arena);
    sp->slots = xgrow(sp->slots, &sp->slots_cap, nclauses, sizeof *sp->slots);
    size_t avg = sp->nvars ? nlits / (2 * (size_t)sp->nvars) + 1 : 1;
    sp->occ_init = avg > 1024 ? 1024 : avg;
}

void simplify_set_time_limit(Simplifier *sp, double start, double limit) {
    sp->start_time = start;
    sp->time_limit = limit;
}

int simplify_status(const Simplifier *sp) { return sp->status; }

size_t simplify_slots(const Simplifier *sp) { return sp->nslots; }

const uint32_t *simplify_clause(const Simplifier *sp, size_t slot, size_t *n) {
    uint32_t cref = sp->slots[slot];
    if (is_deleted(sp, cref))
        return NULL;
    *n = clause_size(sp, cref);
    return clause_lits(sp, cref);
}

int simplify_is_eliminated(const Simplifier *sp, uint32_t v) { return sp->eliminated[v]; }

void simplify_take_extension(Simplifier *sp, Extension *out) {
    *out = sp->ext;
    extension_init(&sp->ext);
}

const SimplifyStats *simplify_stats(const Simplifier *sp) { return &sp->stats; }

/* ---- bookkeeping ---- */

/* Charges `work` steps. Returns 1 once preprocessing must stop: the work
 * budget ran out (status unchanged), or the time limit passed or the proof
 * can no longer be completed (status SIMPLIFY_UNKNOWN); or once the current
 * phase must stop, its budget spent (phase_over). */
static int tick(Simplifier *sp, uint64_t work) {
    if (sp->stopped)
        return 1;
    sp->steps += work;
    if (sp->steps > SIMPLIFY_STEP_LIMIT) {
        sp->stopped = 1;
        sp->stats.step_limit = 1;
        return 1;
    }
    if (sp->steps >= sp->next_check) {
        sp->next_check = sp->steps + TIME_CHECK_STEPS;
        if ((sp->time_limit > 0 && wall_seconds() - sp->start_time > sp->time_limit) || proof_failed(sp->proof)) {
            sp->stopped = 1;
            sp->status = SIMPLIFY_UNKNOWN;
            return 1;
        }
    }
    if (sp->steps > sp->phase_end) {
        if (!sp->phase_over)
            sp->stats.phase_limits++;
        sp->phase_over = 1;
        return 1;
    }
    return 0;
}

/* Opens a phase with the budget described in simplify.h. */
static void start_phase(Simplifier *sp) {
    uint64_t budget = SIMPLIFY_PHASE_STEPS_PER_LIT * sp->live_lits + sp->nvars;
    if (budget < SIMPLIFY_PHASE_MIN_STEPS)
        budget = SIMPLIFY_PHASE_MIN_STEPS;
    sp->phase_end = sp->steps + budget;
    sp->phase_over = 0;
}

/* Outside simplify_run (the test hooks) no phase budget applies. */
static void end_phase(Simplifier *sp) {
    sp->phase_end = UINT64_MAX;
    sp->phase_over = 0;
}

/* Writes the empty clause, which ends the proof, and stops. */
static void set_unsat(Simplifier *sp) {
    proof_add(sp->proof, NULL, 0);
    sp->status = proof_failed(sp->proof) ? SIMPLIFY_UNKNOWN : SIMPLIFY_UNSAT;
}

static void enqueue(Simplifier *sp, uint32_t cref) {
    if (sp->arena[cref + 1] & FLAG_QUEUED)
        return;
    sp->arena[cref + 1] |= FLAG_QUEUED;
    sp->queue = xgrow(sp->queue, &sp->qcap, sp->qsize + 1, sizeof *sp->queue);
    sp->queue[sp->qsize++] = cref;
}

static void occ_push(Simplifier *sp, uint32_t lit, uint32_t cref) {
    OccList *ol = &sp->occs[lit];
    if (ol->size == ol->cap)
        ol->data = xgrow(ol->data, &ol->cap, ol->size + 1 > sp->occ_init ? ol->size + 1 : sp->occ_init,
                         sizeof *ol->data);
    ol->data[ol->size++] = cref;
}

/* Removes `cref` from the list of `lit`, keeping the order of the rest. The
 * scan is charged to the work budget, so that strengthening many clauses on
 * a frequent literal cannot turn quadratic past it. */
static void occ_remove(Simplifier *sp, uint32_t lit, uint32_t cref) {
    OccList *ol = &sp->occs[lit];
    sp->steps += ol->size;
    for (size_t i = 0; i < ol->size; i++) {
        if (ol->data[i] == cref) {
            memmove(ol->data + i, ol->data + i + 1, (ol->size - i - 1) * sizeof *ol->data);
            ol->size--;
            return;
        }
    }
}

/* Drops the deleted clauses from the list of `lit` and appends the live ones
 * to the candidate snapshot. */
static void gather(Simplifier *sp, uint32_t lit) {
    OccList *ol = &sp->occs[lit];
    sp->cand = xgrow(sp->cand, &sp->cand_cap, sp->cand_size + ol->size, sizeof *sp->cand);
    size_t j = 0;
    for (size_t i = 0; i < ol->size; i++) {
        uint32_t cref = ol->data[i];
        if (is_deleted(sp, cref))
            continue;
        ol->data[j++] = cref;
        sp->cand[sp->cand_size++] = cref;
    }
    ol->size = j;
}

/* Stores a clause, without a proof line (an input clause is in the formula;
 * the caller has written a resolvent already), and queues it. */
static uint32_t clause_new(Simplifier *sp, const uint32_t *lits, size_t n) {
    size_t need = sp->arena_size + CLAUSE_HEADER + n;
    if (need > ARENA_LIMIT)
        out_of_memory();
    sp->arena = xgrow(sp->arena, &sp->arena_cap, need, sizeof *sp->arena);
    uint32_t cref = (uint32_t)sp->arena_size;
    sp->arena[cref] = (uint32_t)n;
    sp->arena[cref + 1] = 0;
    sp->arena[cref + 2] = signature(lits, n);
    memcpy(sp->arena + cref + CLAUSE_HEADER, lits, n * sizeof *lits);
    sp->arena_size = need;
    sp->slots = xgrow(sp->slots, &sp->slots_cap, sp->nslots + 1, sizeof *sp->slots);
    sp->slots[sp->nslots++] = cref;
    for (size_t k = 0; k < n; k++) {
        occ_push(sp, lits[k], cref);
        sp->count[lits[k]]++;
    }
    sp->live_lits += n;
    enqueue(sp, cref);
    return cref;
}

/* Deletes a clause with its 'd' line. Its occurrences go lazily. */
static void clause_delete(Simplifier *sp, uint32_t cref) {
    const uint32_t *c = clause_lits(sp, cref);
    uint32_t n = clause_size(sp, cref);
    proof_delete(sp->proof, c, n);
    for (uint32_t k = 0; k < n; k++)
        sp->count[c[k]]--;
    sp->live_lits -= n;
    sp->arena[cref + 1] |= FLAG_DELETED;
}

/* Removes `lit` from the clause: the shorter clause is added to the proof
 * before the original is deleted. Removing the only literal derives the
 * empty clause. */
static void strengthen(Simplifier *sp, uint32_t cref, uint32_t lit) {
    uint32_t *c = clause_lits(sp, cref);
    uint32_t n = clause_size(sp, cref);
    if (n == 1) {
        set_unsat(sp);
        return;
    }
    sp->tmp = xgrow(sp->tmp, &sp->tmp_cap, n, sizeof *sp->tmp);
    uint32_t m = 0;
    for (uint32_t k = 0; k < n; k++)
        if (c[k] != lit)
            sp->tmp[m++] = c[k];
    proof_add(sp->proof, sp->tmp, m);
    proof_delete(sp->proof, c, n);
    memcpy(c, sp->tmp, m * sizeof *c);
    sp->arena[cref] = m;
    sp->arena[cref + 2] = signature(c, m);
    sp->count[lit]--;
    sp->live_lits--;
    occ_remove(sp, lit, cref);
    sp->stats.strengthened++;
    enqueue(sp, cref);
}

void simplify_add_clause(Simplifier *sp, const uint32_t *lits, size_t n) {
    if (sp->status != SIMPLIFY_DONE)
        return;
    if (n == 0) {
        set_unsat(sp);
        return;
    }
    clause_new(sp, lits, n);
}

/* ---- subsumption ---- */

/* Every clause D that C = `cref` subsumes is deleted; every D that contains
 * all of C but with exactly one literal negated loses that literal (the
 * resolvent of C and D on it, which subsumes D). Such a D contains the
 * least frequent variable of C in one polarity or the other, so the two
 * occurrence lists of that variable hold every candidate. */
static void backward(Simplifier *sp, uint32_t cref) {
    const uint32_t *c = clause_lits(sp, cref);
    uint32_t n = clause_size(sp, cref);
    uint32_t best = c[0];
    uint64_t best_occs = UINT64_MAX;
    for (uint32_t k = 0; k < n; k++) {
        uint64_t o = (uint64_t)sp->count[c[k]] + sp->count[c[k] ^ 1u];
        if (o < best_occs) {
            best_occs = o;
            best = c[k];
        }
    }
    sp->cand_size = 0;
    gather(sp, best);
    gather(sp, best ^ 1u);
    if (tick(sp, sp->cand_size + n))
        return;
    for (uint32_t k = 0; k < n; k++)
        sp->mark[c[k]] = 1;
    uint32_t sig = sp->arena[cref + 2];
    for (size_t i = 0; i < sp->cand_size; i++) {
        uint32_t d = sp->cand[i];
        if (d == cref || is_deleted(sp, d))
            continue;
        uint32_t m = clause_size(sp, d);
        if (m < n || (sig & ~sp->arena[d + 2]))
            continue;
        if (tick(sp, m))
            break;
        const uint32_t *dl = clause_lits(sp, d);
        uint32_t hits = 0, negs = 0, neg = LIT_UNDEF;
        for (uint32_t k = 0; k < m; k++) {
            if (sp->mark[dl[k]]) {
                hits++;
            } else if (sp->mark[dl[k] ^ 1u]) {
                negs++;
                neg = dl[k];
            }
        }
        /* D has no repeated or complementary literals, so each literal of C
         * is matched at most once. */
        if (hits + negs != n || negs > 1)
            continue;
        if (negs == 0) {
            clause_delete(sp, d);
            sp->stats.subsumed++;
        } else {
            strengthen(sp, d, neg);
            if (sp->status != SIMPLIFY_DONE)
                break;
        }
    }
    for (uint32_t k = 0; k < n; k++)
        sp->mark[c[k]] = 0;
}

int simplify_subsume(Simplifier *sp) {
    while (sp->status == SIMPLIFY_DONE && !sp->stopped && !sp->phase_over && sp->qhead < sp->qsize) {
        uint32_t cref = sp->queue[sp->qhead++];
        sp->arena[cref + 1] &= ~FLAG_QUEUED;
        if (!is_deleted(sp, cref))
            backward(sp, cref);
    }
    if (sp->phase_over) {
        /* Out of budget: the clauses still queued are not checked. */
        for (size_t i = sp->qhead; i < sp->qsize; i++)
            sp->arena[sp->queue[i] + 1] &= ~FLAG_QUEUED;
        sp->qhead = sp->qsize;
    }
    if (sp->qhead == sp->qsize)
        sp->qhead = sp->qsize = 0;
    return sp->status;
}

/* ---- bounded variable elimination ---- */

static void unmark_clause(Simplifier *sp, const uint32_t *c, uint32_t n) {
    for (uint32_t k = 0; k < n; k++)
        sp->mark[c[k]] = 0;
}

/* Resolves every clause with `pos` against every clause with `neg` into
 * sp->res, skipping tautologies. Returns the number of resolvents, or -1 if
 * the variable must stay: a resolvent longer than SIMPLIFY_MAX_RESOLVENT,
 * more resolvents than `bound`, or a stop of the run (an empty resolvent
 * included, which makes the answer UNSAT). */
static long resolve_all(Simplifier *sp, uint32_t pos, size_t np, size_t nn, size_t bound) {
    uint32_t neg = pos ^ 1u;
    size_t nres = 0;
    sp->res_size = 0;
    for (size_t i = 0; i < np; i++) {
        uint32_t pref = sp->cand[i];
        const uint32_t *p = clause_lits(sp, pref);
        uint32_t ps = clause_size(sp, pref);
        for (uint32_t k = 0; k < ps; k++)
            if (p[k] != pos)
                sp->mark[p[k]] = 1;
        for (size_t j = 0; j < nn; j++) {
            uint32_t nref = sp->cand[np + j];
            const uint32_t *q = clause_lits(sp, nref);
            uint32_t qs = clause_size(sp, nref);
            if (tick(sp, (uint64_t)ps + qs)) {
                unmark_clause(sp, p, ps);
                return -1;
            }
            size_t start = sp->res_size;
            sp->res = xgrow(sp->res, &sp->res_cap, start + 1 + ps + qs, sizeof *sp->res);
            uint32_t len = 0;
            for (uint32_t k = 0; k < ps; k++)
                if (p[k] != pos)
                    sp->res[start + 1 + len++] = p[k];
            int tautology = 0;
            for (uint32_t k = 0; k < qs && !tautology; k++) {
                uint32_t l = q[k];
                if (l == neg || sp->mark[l])
                    continue;
                if (sp->mark[l ^ 1u])
                    tautology = 1;
                else
                    sp->res[start + 1 + len++] = l;
            }
            if (tautology)
                continue;
            if (len == 0) {
                unmark_clause(sp, p, ps);
                set_unsat(sp);
                return -1;
            }
            if (len > SIMPLIFY_MAX_RESOLVENT || ++nres > bound) {
                unmark_clause(sp, p, ps);
                return -1;
            }
            sp->res[start] = len;
            sp->res_size = start + 1 + len;
        }
        unmark_clause(sp, p, ps);
    }
    return (long)nres;
}

int simplify_eliminate(Simplifier *sp, uint32_t v) {
    uint32_t pos = 2 * v, neg = pos + 1;
    if (sp->status != SIMPLIFY_DONE || sp->stopped || sp->phase_over || sp->eliminated[v])
        return 0;
    if (sp->count[pos] > SIMPLIFY_MAX_OCCS || sp->count[neg] > SIMPLIFY_MAX_OCCS || sp->count[pos] + sp->count[neg] == 0)
        return 0;
    /* sp->cand holds the clauses with pos, then those with neg. */
    sp->cand_size = 0;
    gather(sp, pos);
    size_t np = sp->cand_size;
    gather(sp, neg);
    size_t nn = sp->cand_size - np;
    long nres = resolve_all(sp, pos, np, nn, np + nn);
    if (nres < 0)
        return 0;

    /* Resolvents first: each is RUP from the two clauses it comes from,
     * which are still in the proof's formula. */
    for (size_t off = 0; off < sp->res_size; off += 1 + sp->res[off])
        proof_add(sp->proof, sp->res + off + 1, sp->res[off]);
    for (size_t i = 0; i < np + nn; i++) {
        uint32_t cref = sp->cand[i];
        extension_push(&sp->ext, i < np ? pos : neg, clause_lits(sp, cref), clause_size(sp, cref));
        clause_delete(sp, cref);
    }
    sp->eliminated[v] = 1;
    for (size_t off = 0; off < sp->res_size; off += 1 + sp->res[off])
        clause_new(sp, sp->res + off + 1, sp->res[off]);
    sp->stats.eliminated_vars++;
    sp->stats.eliminated_clauses += np + nn;
    sp->stats.resolvents += (uint64_t)nres;
    return 1;
}

/* Fewer occurrences first, then the smaller index. */
static int candidate_order(const void *a, const void *b) {
    const Candidate *x = a, *y = b;
    if (x->occs != y->occs)
        return x->occs < y->occs ? -1 : 1;
    return x->var < y->var ? -1 : x->var > y->var;
}

/* One pass over the candidates, in the order fixed at its start; each one is
 * checked again against the current counts when its turn comes. Returns the
 * number of eliminated variables. */
static uint64_t eliminate_round(Simplifier *sp) {
    if (tick(sp, sp->nvars))
        return 0;
    sp->vars = xgrow(sp->vars, &sp->vars_cap, sp->nvars, sizeof *sp->vars);
    size_t m = 0;
    for (uint32_t v = 1; v <= sp->nvars; v++) {
        uint32_t p = sp->count[2 * v], q = sp->count[2 * v + 1];
        if (sp->eliminated[v] || p > SIMPLIFY_MAX_OCCS || q > SIMPLIFY_MAX_OCCS || p + q == 0)
            continue;
        sp->vars[m].occs = p + q;
        sp->vars[m].var = v;
        m++;
    }
    if (m > 1)
        qsort(sp->vars, m, sizeof *sp->vars, candidate_order);
    uint64_t done = 0;
    for (size_t i = 0; i < m && sp->status == SIMPLIFY_DONE && !sp->stopped && !sp->phase_over; i++)
        done += (uint64_t)simplify_eliminate(sp, sp->vars[i].var);
    sp->stats.rounds++;
    return done;
}

int simplify_run(Simplifier *sp) {
    while (sp->status == SIMPLIFY_DONE && !sp->stopped) {
        start_phase(sp);
        simplify_subsume(sp);
        if (sp->status != SIMPLIFY_DONE || sp->stopped)
            break;
        start_phase(sp);
        if (eliminate_round(sp) == 0)
            break;
    }
    end_phase(sp);
    if (sp->status == SIMPLIFY_DONE && proof_failed(sp->proof))
        sp->status = SIMPLIFY_UNKNOWN;
    return sp->status;
}
