#include "solver.h"

#include <stdlib.h>
#include <string.h>

#include "heap.h"
#include "util.h"

/* Literals are 2*v + sign with v >= 1; lit ^ 1 is the negation. */
#define LIT_UNDEF UINT32_MAX

/* Reasons by variable: REASON_NONE for decisions and level-0 facts,
 * REASON_BINARY | other for an implicit binary clause (implied ∨ other),
 * otherwise the arena offset of a clause whose literal 0 is the implied one. */
#define REASON_NONE UINT32_MAX
#define REASON_BINARY 0x80000000u

/* Watch.cref of an implicit binary clause; the blocker is the other literal. */
#define WATCH_BINARY UINT32_MAX

/* Clause layout in the arena: size, flags (with the LBD), activity, literals. */
#define CLAUSE_HEADER 3u
#define FLAG_LEARNT 1u
#define FLAG_DELETED 2u
#define FLAG_USED 4u
#define LBD_SHIFT 3u
#define LBD_MAX ((1u << (32 - LBD_SHIFT)) - 1)
#define ARENA_LIMIT 0x7fffffffu /* offsets must stay clear of the binary tag */

#define RESTART_UNIT 512u
#define TIME_CHECK_INTERVAL 1024u
#define VAR_DECAY 0.95
#define RESCALE_LIMIT 1e100
#define RESCALE_FACTOR 1e-100

enum { MARK_NONE = 0, MARK_SEEN = 1, MARK_REMOVABLE = 2, MARK_POISON = 3 };

typedef struct Watch {
    uint32_t blocker;
    uint32_t cref;
} Watch;

typedef struct WatchList {
    Watch *data;
    size_t size, cap;
} WatchList;

typedef struct Frame {
    uint32_t var;
    uint32_t next; /* index of the next antecedent to visit */
} Frame;

struct Solver {
    uint32_t nvars;
    Proof *proof;

    uint32_t *arena;
    size_t arena_size, arena_cap;
    WatchList *watches; /* by literal: clauses to visit when that literal becomes false */

    int8_t *vals;      /* by literal: 1 true, -1 false, 0 unassigned */
    uint32_t *level;   /* by variable */
    uint32_t *reason;  /* by variable */
    uint8_t *phase;    /* by variable: saved polarity, 1 positive */
    uint32_t *trail;
    uint32_t trail_size, qhead;
    uint32_t *trail_lim; /* trail_lim[d]: trail position of the decision of level d */
    uint32_t decision_level;

    double *activity;
    double var_inc;
    Heap heap;

    uint32_t *units;
    size_t units_size, units_cap;
    int inconsistent;

    uint32_t conflict_cref; /* WATCH_BINARY: conflict is conflict_bin */
    uint32_t conflict_bin[2];

    uint8_t *mark; /* by variable, MARK_* during analysis */
    uint32_t *learnt;
    size_t learnt_size, learnt_cap;
    uint32_t *toclear;
    size_t toclear_size, toclear_cap;
    Frame *stack;
    size_t stack_size, stack_cap;
    uint32_t *level_stamp; /* by level, for LBD */
    uint32_t stamp;

    double start_time, time_limit;
    SolverStats stats;
};

static inline uint32_t *clause_lits(const Solver *s, uint32_t cref) { return s->arena + cref + CLAUSE_HEADER; }
static inline uint32_t clause_size(const Solver *s, uint32_t cref) { return s->arena[cref]; }
static inline int reason_is_binary(uint32_t r) { return r != REASON_NONE && (r & REASON_BINARY); }

Solver *solver_new(uint32_t nvars, Proof *proof) {
    Solver *s = xcalloc(1, sizeof *s);
    size_t nv = (size_t)nvars + 1, nl = 2 * (size_t)nvars + 2;
    s->nvars = nvars;
    s->proof = proof;
    s->watches = xcalloc(nl, sizeof *s->watches);
    s->vals = xcalloc(nl, sizeof *s->vals);
    s->level = xcalloc(nv, sizeof *s->level);
    s->reason = xmalloc(nv * sizeof *s->reason);
    for (size_t v = 0; v < nv; v++)
        s->reason[v] = REASON_NONE;
    s->phase = xcalloc(nv, sizeof *s->phase);
    s->trail = xmalloc(nv * sizeof *s->trail);
    s->trail_lim = xmalloc((nv + 1) * sizeof *s->trail_lim);
    s->activity = xcalloc(nv, sizeof *s->activity);
    s->var_inc = 1.0;
    heap_init(&s->heap, nvars, s->activity);
    for (uint32_t v = 1; v <= nvars; v++)
        heap_insert(&s->heap, v);
    s->mark = xcalloc(nv, sizeof *s->mark);
    s->level_stamp = xcalloc(nv + 1, sizeof *s->level_stamp);
    s->conflict_cref = WATCH_BINARY;
    return s;
}

void solver_free(Solver *s) {
    if (!s)
        return;
    for (size_t l = 0; l < 2 * (size_t)s->nvars + 2; l++)
        free(s->watches[l].data);
    free(s->watches);
    free(s->arena);
    free(s->vals);
    free(s->level);
    free(s->reason);
    free(s->phase);
    free(s->trail);
    free(s->trail_lim);
    free(s->activity);
    heap_free(&s->heap);
    free(s->units);
    free(s->mark);
    free(s->learnt);
    free(s->toclear);
    free(s->stack);
    free(s->level_stamp);
    free(s);
}

void solver_set_time_limit(Solver *s, double start, double limit) {
    s->start_time = start;
    s->time_limit = limit;
}

const SolverStats *solver_stats(const Solver *s) { return &s->stats; }

int solver_value(const Solver *s, uint32_t v) { return s->vals[2 * v] > 0 ? 1 : -1; }

/* ---- clause storage ---- */

static inline void watch_push(Solver *s, uint32_t lit, uint32_t blocker, uint32_t cref) {
    WatchList *wl = &s->watches[lit];
    if (wl->size == wl->cap)
        wl->data = xgrow(wl->data, &wl->cap, wl->size + 1, sizeof *wl->data);
    wl->data[wl->size].blocker = blocker;
    wl->data[wl->size].cref = cref;
    wl->size++;
}

static void watch_binary(Solver *s, uint32_t a, uint32_t b) {
    watch_push(s, a, b, WATCH_BINARY);
    watch_push(s, b, a, WATCH_BINARY);
}

static uint32_t arena_add(Solver *s, const uint32_t *lits, size_t n, uint32_t flags, uint32_t lbd) {
    size_t need = s->arena_size + CLAUSE_HEADER + n;
    if (n > UINT32_MAX || need > ARENA_LIMIT)
        out_of_memory();
    s->arena = xgrow(s->arena, &s->arena_cap, need, sizeof *s->arena);
    uint32_t cref = (uint32_t)s->arena_size;
    if (lbd > LBD_MAX)
        lbd = LBD_MAX;
    s->arena[cref] = (uint32_t)n;
    s->arena[cref + 1] = flags | (lbd << LBD_SHIFT);
    s->arena[cref + 2] = 0; /* activity, used by clause reduction */
    memcpy(s->arena + cref + CLAUSE_HEADER, lits, n * sizeof *lits);
    s->arena_size = need;
    return cref;
}

static void attach_long(Solver *s, uint32_t cref) {
    const uint32_t *c = clause_lits(s, cref);
    watch_push(s, c[0], c[1], cref);
    watch_push(s, c[1], c[0], cref);
}

void solver_add_clause(Solver *s, const uint32_t *lits, size_t n) {
    if (n == 0) {
        s->inconsistent = 1;
    } else if (n == 1) {
        s->units = xgrow(s->units, &s->units_cap, s->units_size + 1, sizeof *s->units);
        s->units[s->units_size++] = lits[0];
    } else if (n == 2) {
        watch_binary(s, lits[0], lits[1]);
    } else {
        attach_long(s, arena_add(s, lits, n, 0, 0));
    }
}

/* ---- assignment ---- */

static inline void assign(Solver *s, uint32_t lit, uint32_t reason) {
    uint32_t v = lit >> 1;
    s->vals[lit] = 1;
    s->vals[lit ^ 1u] = -1;
    s->level[v] = s->decision_level;
    s->reason[v] = reason;
    s->trail[s->trail_size++] = lit;
}

static void backtrack(Solver *s, uint32_t level) {
    if (s->decision_level <= level)
        return;
    uint32_t keep = s->trail_lim[level + 1];
    for (uint32_t i = s->trail_size; i-- > keep;) {
        uint32_t lit = s->trail[i], v = lit >> 1;
        s->vals[lit] = 0;
        s->vals[lit ^ 1u] = 0;
        s->reason[v] = REASON_NONE;
        s->phase[v] = (uint8_t)!(lit & 1u);
        heap_insert(&s->heap, v);
    }
    s->trail_size = keep;
    s->qhead = keep;
    s->decision_level = level;
}

/* Unit propagation over the trail. Returns 1 on conflict, recorded in
 * conflict_cref / conflict_bin. */
static int propagate(Solver *s) {
    int8_t *vals = s->vals;
    while (s->qhead < s->trail_size) {
        uint32_t false_lit = s->trail[s->qhead++] ^ 1u;
        s->stats.propagations++;
        WatchList *wl = &s->watches[false_lit];
        Watch *i = wl->data, *j = wl->data, *end = wl->data + wl->size;
        int conflict = 0;
        while (i < end) {
            Watch w = *i++;
            int8_t bv = vals[w.blocker];
            if (bv > 0) {
                *j++ = w;
                continue;
            }
            if (w.cref == WATCH_BINARY) {
                *j++ = w;
                if (bv < 0) {
                    s->conflict_cref = WATCH_BINARY;
                    s->conflict_bin[0] = false_lit;
                    s->conflict_bin[1] = w.blocker;
                    conflict = 1;
                    break;
                }
                assign(s, w.blocker, REASON_BINARY | false_lit);
                continue;
            }
            uint32_t *c = clause_lits(s, w.cref);
            if (c[0] == false_lit) {
                c[0] = c[1];
                c[1] = false_lit;
            }
            uint32_t first = c[0];
            w.blocker = first;
            if (vals[first] > 0) {
                *j++ = w;
                continue;
            }
            uint32_t size = clause_size(s, w.cref);
            int moved = 0;
            for (uint32_t k = 2; k < size; k++) {
                if (vals[c[k]] >= 0) {
                    c[1] = c[k];
                    c[k] = false_lit;
                    /* c[1] != false_lit (no repeated literals), so this is another list. */
                    watch_push(s, c[1], first, w.cref);
                    moved = 1;
                    break;
                }
            }
            if (moved)
                continue;
            *j++ = w;
            if (vals[first] < 0) {
                s->conflict_cref = w.cref;
                conflict = 1;
                break;
            }
            assign(s, first, w.cref);
        }
        while (i < end)
            *j++ = *i++;
        wl->size = (size_t)(j - wl->data);
        if (conflict) {
            s->qhead = s->trail_size;
            return 1;
        }
    }
    return 0;
}

/* ---- activity ---- */

static void rescale(Solver *s) {
    for (uint32_t v = 1; v <= s->nvars; v++)
        s->activity[v] *= RESCALE_FACTOR;
    s->var_inc *= RESCALE_FACTOR;
    heap_rebuild(&s->heap);
}

static inline void bump(Solver *s, uint32_t v) {
    s->activity[v] += s->var_inc;
    if (s->activity[v] > RESCALE_LIMIT)
        rescale(s);
    heap_increased(&s->heap, v);
}

static void decay(Solver *s) {
    s->var_inc *= 1.0 / VAR_DECAY;
    if (s->var_inc > RESCALE_LIMIT)
        rescale(s);
}

/* ---- conflict analysis ---- */

static inline uint32_t level_bit(uint32_t level) { return 1u << (level & 31u); }

static inline void toclear_push(Solver *s, uint32_t v) {
    if (s->toclear_size == s->toclear_cap)
        s->toclear = xgrow(s->toclear, &s->toclear_cap, s->toclear_size + 1, sizeof *s->toclear);
    s->toclear[s->toclear_size++] = v;
}

static inline void learnt_push(Solver *s, uint32_t lit) {
    if (s->learnt_size == s->learnt_cap)
        s->learnt = xgrow(s->learnt, &s->learnt_cap, s->learnt_size + 1, sizeof *s->learnt);
    s->learnt[s->learnt_size++] = lit;
}

static inline void frame_push(Solver *s, uint32_t v) {
    if (s->stack_size == s->stack_cap)
        s->stack = xgrow(s->stack, &s->stack_cap, s->stack_size + 1, sizeof *s->stack);
    s->stack[s->stack_size].var = v;
    s->stack[s->stack_size].next = 0;
    s->stack_size++;
}

/* True if `lit` of the learned clause follows from the other literals of
 * the clause through reasons (iterative depth-first search). Variables proven
 * either way are cached as MARK_REMOVABLE or MARK_POISON. */
static int redundant(Solver *s, uint32_t lit, uint32_t levels) {
    s->stack_size = 0;
    frame_push(s, lit >> 1);
    while (s->stack_size > 0) {
        Frame *f = &s->stack[s->stack_size - 1];
        uint32_t r = s->reason[f->var];
        uint32_t q = LIT_UNDEF;
        if (reason_is_binary(r)) {
            if (f->next == 0)
                q = r & ~REASON_BINARY;
        } else if (f->next + 1 < clause_size(s, r)) {
            q = clause_lits(s, r)[f->next + 1];
        }
        f->next++;
        if (q == LIT_UNDEF) {
            uint32_t v = f->var;
            s->stack_size--;
            if (s->stack_size > 0) {
                s->mark[v] = MARK_REMOVABLE;
                toclear_push(s, v);
            }
            continue;
        }
        uint32_t u = q >> 1;
        uint8_t m = s->mark[u];
        if (s->level[u] == 0 || m == MARK_SEEN || m == MARK_REMOVABLE)
            continue;
        if (m == MARK_POISON || s->reason[u] == REASON_NONE || !(levels & level_bit(s->level[u]))) {
            for (size_t k = 1; k < s->stack_size; k++) {
                s->mark[s->stack[k].var] = MARK_POISON;
                toclear_push(s, s->stack[k].var);
            }
            if (m == MARK_NONE) {
                s->mark[u] = MARK_POISON;
                toclear_push(s, u);
            }
            return 0;
        }
        frame_push(s, u);
    }
    return 1;
}

static uint32_t compute_lbd(Solver *s, const uint32_t *lits, size_t n) {
    if (++s->stamp == 0) {
        memset(s->level_stamp, 0, ((size_t)s->nvars + 2) * sizeof *s->level_stamp);
        s->stamp = 1;
    }
    uint32_t lbd = 0;
    for (size_t i = 0; i < n; i++) {
        uint32_t l = s->level[lits[i] >> 1];
        if (s->level_stamp[l] != s->stamp) {
            s->level_stamp[l] = s->stamp;
            lbd++;
        }
    }
    return lbd;
}

/* 1-UIP analysis of the current conflict. Leaves the learned clause in
 * learnt[0..learnt_size) with the asserting literal first and a literal of
 * the backjump level second; returns the backjump level. */
static uint32_t analyze(Solver *s, uint32_t *lbd_out) {
    s->learnt_size = 0;
    s->toclear_size = 0;
    learnt_push(s, LIT_UNDEF);

    uint32_t bin[2];
    const uint32_t *cl;
    uint32_t n;
    if (s->conflict_cref == WATCH_BINARY) {
        bin[0] = s->conflict_bin[0];
        bin[1] = s->conflict_bin[1];
        cl = bin;
        n = 2;
    } else {
        s->arena[s->conflict_cref + 1] |= FLAG_USED;
        cl = clause_lits(s, s->conflict_cref);
        n = clause_size(s, s->conflict_cref);
    }

    uint32_t pending = 0, p = LIT_UNDEF, idx = s->trail_size;
    for (;;) {
        for (uint32_t k = 0; k < n; k++) {
            uint32_t q = cl[k];
            if (q == p)
                continue;
            uint32_t v = q >> 1;
            if (s->mark[v] != MARK_NONE || s->level[v] == 0)
                continue;
            s->mark[v] = MARK_SEEN;
            bump(s, v);
            if (s->level[v] == s->decision_level)
                pending++;
            else
                learnt_push(s, q);
        }
        do
            idx--;
        while (s->mark[s->trail[idx] >> 1] == MARK_NONE);
        p = s->trail[idx];
        s->mark[p >> 1] = MARK_NONE;
        if (--pending == 0)
            break;
        uint32_t r = s->reason[p >> 1];
        if (reason_is_binary(r)) {
            bin[0] = p;
            bin[1] = r & ~REASON_BINARY;
            cl = bin;
            n = 2;
        } else {
            s->arena[r + 1] |= FLAG_USED;
            cl = clause_lits(s, r);
            n = clause_size(s, r);
        }
    }
    s->learnt[0] = p ^ 1u;

    /* Recursive minimization. */
    uint32_t levels = 0;
    for (size_t i = 1; i < s->learnt_size; i++) {
        uint32_t v = s->learnt[i] >> 1;
        toclear_push(s, v);
        levels |= level_bit(s->level[v]);
    }
    size_t kept = 1;
    for (size_t i = 1; i < s->learnt_size; i++) {
        uint32_t l = s->learnt[i];
        if (s->reason[l >> 1] == REASON_NONE || !redundant(s, l, levels))
            s->learnt[kept++] = l;
    }
    s->stats.minimized_literals += s->learnt_size - kept;
    s->learnt_size = kept;

    for (size_t i = 0; i < s->toclear_size; i++)
        s->mark[s->toclear[i]] = MARK_NONE;

    uint32_t back = 0;
    if (s->learnt_size > 1) {
        size_t best = 1;
        for (size_t i = 2; i < s->learnt_size; i++)
            if (s->level[s->learnt[i] >> 1] > s->level[s->learnt[best] >> 1])
                best = i;
        uint32_t tmp = s->learnt[1];
        s->learnt[1] = s->learnt[best];
        s->learnt[best] = tmp;
        back = s->level[s->learnt[1] >> 1];
    }
    *lbd_out = compute_lbd(s, s->learnt, s->learnt_size);
    return back;
}

/* Stores the learned clause (already in the proof) and asserts literal 0.
 * Must run after backtracking to the backjump level. */
static void learn(Solver *s, uint32_t lbd) {
    const uint32_t *c = s->learnt;
    size_t n = s->learnt_size;
    s->stats.learned++;
    s->stats.learned_literals += n;
    if (n == 1) {
        assign(s, c[0], REASON_NONE);
    } else if (n == 2) {
        watch_binary(s, c[0], c[1]);
        assign(s, c[0], REASON_BINARY | c[1]);
    } else {
        uint32_t cref = arena_add(s, c, n, FLAG_LEARNT, lbd);
        attach_long(s, cref);
        assign(s, c[0], cref);
    }
}

/* ---- search ---- */

/* Luby sequence 1, 1, 2, 1, 1, 2, 4, ... for i >= 1. */
static uint64_t luby(uint64_t i) {
    for (;;) {
        unsigned k = 1;
        while ((((uint64_t)1 << k) - 1) < i)
            k++;
        if ((((uint64_t)1 << k) - 1) == i)
            return (uint64_t)1 << (k - 1);
        i -= ((uint64_t)1 << (k - 1)) - 1;
    }
}

static uint32_t pick_branch(Solver *s) {
    while (!heap_empty(&s->heap)) {
        uint32_t v = heap_pop(&s->heap);
        if (s->vals[2 * v] == 0)
            return 2 * v + (s->phase[v] ? 0u : 1u);
    }
    return LIT_UNDEF;
}

static int answer_unsat(Solver *s) {
    proof_add(s->proof, NULL, 0);
    return proof_failed(s->proof) ? SOLVER_UNKNOWN : SOLVER_UNSAT;
}

static int out_of_time(const Solver *s) {
    return s->time_limit > 0 && wall_seconds() - s->start_time > s->time_limit;
}

int solver_solve(Solver *s) {
    if (proof_failed(s->proof))
        return SOLVER_UNKNOWN;
    if (s->inconsistent)
        return answer_unsat(s);
    for (size_t i = 0; i < s->units_size; i++) {
        uint32_t l = s->units[i];
        if (s->vals[l] > 0)
            continue;
        if (s->vals[l] < 0)
            return answer_unsat(s);
        assign(s, l, REASON_NONE);
    }
    if (propagate(s))
        return answer_unsat(s);

    uint64_t restart_index = 1;
    uint64_t restart_budget = luby(restart_index) * RESTART_UNIT;
    uint64_t since_restart = 0;
    for (;;) {
        if (propagate(s)) {
            s->stats.conflicts++;
            since_restart++;
            if (s->decision_level == 0)
                return answer_unsat(s);
            uint32_t lbd;
            uint32_t back = analyze(s, &lbd);
            proof_add(s->proof, s->learnt, s->learnt_size);
            if (proof_failed(s->proof))
                return SOLVER_UNKNOWN;
            backtrack(s, back);
            learn(s, lbd);
            decay(s);
            if (s->stats.conflicts % TIME_CHECK_INTERVAL == 0 && out_of_time(s))
                return SOLVER_UNKNOWN;
            continue;
        }
        if (since_restart >= restart_budget) {
            backtrack(s, 0);
            s->stats.restarts++;
            since_restart = 0;
            restart_index++;
            restart_budget = luby(restart_index) * RESTART_UNIT;
            continue;
        }
        uint32_t lit = pick_branch(s);
        if (lit == LIT_UNDEF)
            return SOLVER_SAT;
        s->stats.decisions++;
        s->decision_level++;
        s->trail_lim[s->decision_level] = s->trail_size;
        assign(s, lit, REASON_NONE);
    }
}
