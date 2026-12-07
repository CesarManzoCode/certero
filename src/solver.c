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

/* Clause layout in the arena: size, flags (tier and LBD included), the
 * conflict count of its last use (the clause activity), literals. */
#define CLAUSE_HEADER 3u
#define FLAG_LEARNT 1u
#define FLAG_DELETED 2u
#define FLAG_USED 4u /* took part in a conflict since the last reduction */
#define TIER_SHIFT 3u
#define TIER_MASK (3u << TIER_SHIFT)
#define LBD_SHIFT 5u
#define LBD_MAX ((1u << (32 - LBD_SHIFT)) - 1)
#define ARENA_LIMIT 0x7fffffffu /* offsets must stay clear of the binary tag */

/* Learned clause tiers (§3.3): core is never deleted, mid falls to local after
 * MID_IDLE_LIMIT conflicts without use, local is what reductions delete. */
#define TIER_CORE 0u
#define TIER_MID 1u
#define TIER_LOCAL 2u
#define CORE_MAX_LBD 2u
#define MID_MAX_LBD 6u
#define MID_IDLE_LIMIT 10000u

#define REDUCE_FIRST 2000u /* reduction k comes REDUCE_FIRST + REDUCE_STEP * k conflicts after the previous one */
#define REDUCE_STEP 300u
#define MODE_FIRST_PHASE 1000u /* mode phase i lasts MODE_FIRST_PHASE * 2^i conflicts */
#define LUBY_UNIT 1024u
#define EMA_FAST_ALPHA (1.0 / 32.0)
#define EMA_SLOW_ALPHA (1.0 / 4096.0)
#define EMA_MARGIN 1.25
#define EMA_MIN_CONFLICTS 2u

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

/* Sort key of a reduction candidate. */
typedef struct ReduceKey {
    uint32_t lbd, size, cref;
} ReduceKey;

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
    int8_t *target;    /* by variable: target polarity, 1 positive, -1 negative, 0 none yet */
    uint8_t *eliminated; /* by variable: removed by preprocessing, never decided */
    uint32_t target_size; /* longest conflict-free trail since the last restart */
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

    int stable;                /* 0 focused mode, 1 stable mode */
    uint32_t mode_phase;       /* index i of the current mode phase */
    uint64_t next_mode_switch; /* conflict count that ends the current phase */
    uint64_t luby_index;       /* next term of the Luby sequence in stable mode */
    LbdAverages lbd_avg;
    uint64_t next_reduce;      /* conflict count of the next reduction */
    uint32_t simp_trail;       /* level-0 trail prefix already simplified */
    uint32_t *tmp;
    size_t tmp_cap;
    ReduceKey *keys;
    size_t keys_cap;

    double start_time, time_limit;
    SolverStats stats;
};

static inline uint32_t *clause_lits(const Solver *s, uint32_t cref) { return s->arena + cref + CLAUSE_HEADER; }
static inline uint32_t clause_size(const Solver *s, uint32_t cref) { return s->arena[cref]; }
static inline int reason_is_binary(uint32_t r) { return r != REASON_NONE && (r & REASON_BINARY); }
static inline uint32_t flags_tier(uint32_t f) { return (f & TIER_MASK) >> TIER_SHIFT; }
static inline uint32_t flags_lbd(uint32_t f) { return f >> LBD_SHIFT; }

static inline uint32_t tier_of_lbd(uint32_t lbd) {
    return lbd <= CORE_MAX_LBD ? TIER_CORE : lbd <= MID_MAX_LBD ? TIER_MID : TIER_LOCAL;
}

static inline uint32_t learnt_flags(uint32_t base, uint32_t tier, uint32_t lbd) {
    return (base & (FLAG_LEARNT | FLAG_DELETED | FLAG_USED)) | (tier << TIER_SHIFT) | (lbd << LBD_SHIFT);
}

/* True if the clause at `cref` is the reason of its first literal, which is
 * where propagate() and learn() keep the implied literal. */
static inline int is_reason(const Solver *s, uint32_t cref) {
    uint32_t lit = clause_lits(s, cref)[0];
    return s->vals[lit] > 0 && s->reason[lit >> 1] == cref;
}

/* Assigned at level 0 (true or false), at any current decision level. */
static inline int fixed(const Solver *s, uint32_t lit) { return s->vals[lit] != 0 && s->level[lit >> 1] == 0; }
static inline int fixed_true(const Solver *s, uint32_t lit) { return s->vals[lit] > 0 && s->level[lit >> 1] == 0; }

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
    s->target = xcalloc(nv, sizeof *s->target);
    s->eliminated = xcalloc(nv, sizeof *s->eliminated);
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
    s->next_mode_switch = MODE_FIRST_PHASE;
    s->luby_index = 1;
    lbd_averages_init(&s->lbd_avg);
    s->next_reduce = REDUCE_FIRST;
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
    free(s->target);
    free(s->eliminated);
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
    free(s->tmp);
    free(s->keys);
    free(s);
}

void solver_set_time_limit(Solver *s, double start, double limit) {
    s->start_time = start;
    s->time_limit = limit;
}

const SolverStats *solver_stats(const Solver *s) { return &s->stats; }

int solver_value(const Solver *s, uint32_t v) { return s->vals[2 * v] > 0 ? 1 : -1; }

void solver_eliminate(Solver *s, uint32_t v) { s->eliminated[v] = 1; }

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

/* Appends a clause; a learned one gets the tier of its LBD and counts as
 * used at the current conflict. */
static uint32_t arena_add(Solver *s, const uint32_t *lits, size_t n, int learnt, uint32_t lbd) {
    size_t need = s->arena_size + CLAUSE_HEADER + n;
    if (n > UINT32_MAX || need > ARENA_LIMIT)
        out_of_memory();
    s->arena = xgrow(s->arena, &s->arena_cap, need, sizeof *s->arena);
    uint32_t cref = (uint32_t)s->arena_size;
    if (lbd > LBD_MAX)
        lbd = LBD_MAX;
    s->arena[cref] = (uint32_t)n;
    s->arena[cref + 1] = learnt ? learnt_flags(FLAG_LEARNT, tier_of_lbd(lbd), lbd) : 0;
    s->arena[cref + 2] = (uint32_t)s->stats.conflicts;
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

/* Number of distinct decision levels above 0 among the (assigned) literals. */
static uint32_t compute_lbd(Solver *s, const uint32_t *lits, size_t n) {
    if (++s->stamp == 0) {
        memset(s->level_stamp, 0, ((size_t)s->nvars + 2) * sizeof *s->level_stamp);
        s->stamp = 1;
    }
    uint32_t lbd = 0;
    for (size_t i = 0; i < n; i++) {
        uint32_t l = s->level[lits[i] >> 1];
        if (l != 0 && s->level_stamp[l] != s->stamp) {
            s->level_stamp[l] = s->stamp;
            lbd++;
        }
    }
    return lbd;
}

/* An arena clause takes part in the current conflict. A learned one is
 * marked used, stamped with the conflict count and gets its LBD recomputed;
 * if the LBD drops, the clause keeps the lower value and moves up to the
 * tier of that value when it is better than its own. */
static void touch_clause(Solver *s, uint32_t cref) {
    uint32_t f = s->arena[cref + 1];
    if (!(f & FLAG_LEARNT))
        return;
    f |= FLAG_USED;
    s->arena[cref + 2] = (uint32_t)s->stats.conflicts;
    uint32_t old = flags_lbd(f);
    if (old > CORE_MAX_LBD) {
        uint32_t lbd = compute_lbd(s, clause_lits(s, cref), clause_size(s, cref));
        if (lbd < old) {
            uint32_t tier = flags_tier(f), better = tier_of_lbd(lbd);
            f = learnt_flags(f, better < tier ? better : tier, lbd);
        }
    }
    s->arena[cref + 1] = f;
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
        touch_clause(s, s->conflict_cref);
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
            touch_clause(s, r);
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
        uint32_t cref = arena_add(s, c, n, 1, lbd);
        attach_long(s, cref);
        assign(s, c[0], cref);
    }
}


/* ---- level-0 simplification, reduction and compaction ---- */

/* Trail prefix assigned at level 0. */
static inline uint32_t level0_end(const Solver *s) { return s->decision_level ? s->trail_lim[1] : s->trail_size; }

/* First half of the level-0 simplification. Each level-0 literal that came
 * from a clause is written to the proof as a unit and forgets its reason, so
 * that the clauses satisfied at level 0 (its reason among them) can go; those
 * arena clauses are then deleted. collect() does the rest: it shortens the
 * clauses with literals false at level 0 and drops the satisfied binary
 * clauses. Only level-0 assignments are used, so it is valid at any decision
 * level: a clause satisfied at level 0 is never the reason of a literal of a
 * higher level. Does nothing if no level-0 literal appeared since last time
 * (learned clauses never contain level-0 variables). */
static void simplify(Solver *s) {
    uint32_t end = level0_end(s);
    if (end == s->simp_trail)
        return;
    for (uint32_t i = s->simp_trail; i < end; i++) {
        uint32_t lit = s->trail[i];
        if (s->reason[lit >> 1] != REASON_NONE) {
            proof_add(s->proof, &lit, 1);
            s->reason[lit >> 1] = REASON_NONE;
        }
    }
    s->simp_trail = end;
    s->stats.simplifications++;
    for (size_t cref = 0; cref < s->arena_size; cref += CLAUSE_HEADER + s->arena[cref]) {
        if (s->arena[cref + 1] & FLAG_DELETED)
            continue;
        const uint32_t *c = clause_lits(s, (uint32_t)cref);
        uint32_t n = clause_size(s, (uint32_t)cref);
        for (uint32_t k = 0; k < n; k++) {
            if (fixed_true(s, c[k])) {
                proof_delete(s->proof, c, n);
                s->arena[cref + 1] |= FLAG_DELETED;
                s->stats.satisfied_clauses++;
                break;
            }
        }
    }
}

/* Worst first: higher LBD, then longer; the offset breaks ties so that the
 * order does not depend on the qsort implementation. */
static int reduce_order(const void *a, const void *b) {
    const ReduceKey *x = a, *y = b;
    if (x->lbd != y->lbd)
        return x->lbd > y->lbd ? -1 : 1;
    if (x->size != y->size)
        return x->size > y->size ? -1 : 1;
    return x->cref < y->cref ? -1 : x->cref > y->cref;
}

/* Moves to local the mid-tier clauses unused for MID_IDLE_LIMIT conflicts,
 * deletes (with their proof lines) the worst half of the local clauses that
 * are unused since the previous reduction and are not reasons, and clears
 * every used flag. Only marks the deletions; collect() reclaims the space. */
static void reduce_db(Solver *s) {
    uint32_t now = (uint32_t)s->stats.conflicts;
    size_t m = 0;
    for (size_t cref = 0; cref < s->arena_size; cref += CLAUSE_HEADER + s->arena[cref]) {
        uint32_t f = s->arena[cref + 1];
        if (!(f & FLAG_LEARNT) || (f & FLAG_DELETED))
            continue;
        uint32_t tier = flags_tier(f);
        /* Wrapping difference: the stamp keeps the low 32 bits of the count. */
        if (tier == TIER_MID && now - s->arena[cref + 2] >= MID_IDLE_LIMIT) {
            tier = TIER_LOCAL;
            f = learnt_flags(f, tier, flags_lbd(f));
        }
        if (tier == TIER_LOCAL && !(f & FLAG_USED) && !is_reason(s, (uint32_t)cref)) {
            if (m == s->keys_cap)
                s->keys = xgrow(s->keys, &s->keys_cap, m + 1, sizeof *s->keys);
            s->keys[m].lbd = flags_lbd(f);
            s->keys[m].size = s->arena[cref];
            s->keys[m].cref = (uint32_t)cref;
            m++;
        }
        s->arena[cref + 1] = f & ~FLAG_USED;
    }
    if (m > 1)
        qsort(s->keys, m, sizeof *s->keys, reduce_order);
    for (size_t i = 0; i < m / 2; i++) {
        uint32_t cref = s->keys[i].cref;
        proof_delete(s->proof, clause_lits(s, cref), clause_size(s, cref));
        s->arena[cref + 1] |= FLAG_DELETED;
    }
    s->stats.reductions++;
    s->stats.reduced_clauses += m / 2;
}

/* Compacts the arena after simplify() and reduce_db(): deleted clauses go,
 * live ones slide down keeping their order, and literals false at level 0
 * are removed (the shorter clause is added to the proof before the original
 * is deleted; it is RUP because the level-0 units are in the proof). The
 * first two literals are never removed: a clause watching a literal false at
 * level 0 is satisfied at level 0 and already deleted. Reasons follow their
 * clause; then every watch list is rebuilt, dropping the binary clauses
 * satisfied at level 0 with one deletion line per stored copy. */
static void collect(Solver *s) {
    size_t to = 0;
    for (size_t from = 0; from < s->arena_size;) {
        uint32_t n = s->arena[from], f = s->arena[from + 1], used = s->arena[from + 2];
        size_t next = from + CLAUSE_HEADER + n;
        if (!(f & FLAG_DELETED)) {
            const uint32_t *c = s->arena + from + CLAUSE_HEADER;
            uint32_t first = c[0];
            if (s->vals[first] > 0 && s->reason[first >> 1] == from)
                s->reason[first >> 1] = (uint32_t)to;
            uint32_t k = 0;
            while (k < n && !fixed(s, c[k]))
                k++;
            if (k == n) {
                if (to != from)
                    memmove(s->arena + to, s->arena + from, (CLAUSE_HEADER + n) * sizeof *s->arena);
                to += CLAUSE_HEADER + n;
            } else {
                s->tmp = xgrow(s->tmp, &s->tmp_cap, n, sizeof *s->tmp);
                uint32_t m = 0;
                for (k = 0; k < n; k++)
                    if (!fixed(s, c[k]))
                        s->tmp[m++] = c[k];
                proof_add(s->proof, s->tmp, m);
                proof_delete(s->proof, c, n);
                s->stats.shortened_clauses++;
                /* Writes stay at or below `from`, and c was fully read. */
                s->arena[to] = m;
                s->arena[to + 1] = f;
                s->arena[to + 2] = used;
                memcpy(s->arena + to + CLAUSE_HEADER, s->tmp, m * sizeof *s->tmp);
                to += CLAUSE_HEADER + m;
            }
        }
        from = next;
    }
    s->arena_size = to;

    for (uint32_t l = 2; l < 2 * s->nvars + 2; l++) {
        WatchList *wl = &s->watches[l];
        size_t j = 0;
        for (size_t i = 0; i < wl->size; i++) {
            Watch w = wl->data[i];
            if (w.cref != WATCH_BINARY)
                continue;
            if (fixed(s, l) || fixed(s, w.blocker)) {
                if (l < w.blocker) {
                    uint32_t c[2] = {l, w.blocker};
                    proof_delete(s->proof, c, 2);
                    s->stats.satisfied_clauses++;
                }
                continue;
            }
            wl->data[j++] = w;
        }
        wl->size = j;
    }
    for (size_t cref = 0; cref < s->arena_size; cref += CLAUSE_HEADER + s->arena[cref])
        attach_long(s, (uint32_t)cref);
}

void solver_reduce(Solver *s) {
    simplify(s);
    reduce_db(s);
    collect(s);
}

/* ---- restart policies ---- */

uint64_t solver_luby(uint64_t i) {
    for (;;) {
        unsigned k = 1;
        while ((((uint64_t)1 << k) - 1) < i)
            k++;
        if ((((uint64_t)1 << k) - 1) == i)
            return (uint64_t)1 << (k - 1);
        i -= ((uint64_t)1 << (k - 1)) - 1;
    }
}

void lbd_averages_init(LbdAverages *a) {
    a->fast = 0.0;
    a->slow = 0.0;
    a->fast_weight = 1.0;
    a->slow_weight = 1.0;
    a->since_restart = 0;
}

void lbd_averages_update(LbdAverages *a, uint32_t lbd) {
    double x = (double)lbd;
    a->fast += EMA_FAST_ALPHA * (x - a->fast);
    a->slow += EMA_SLOW_ALPHA * (x - a->slow);
    a->fast_weight *= 1.0 - EMA_FAST_ALPHA;
    a->slow_weight *= 1.0 - EMA_SLOW_ALPHA;
    a->since_restart++;
}

int lbd_averages_restart(const LbdAverages *a) {
    if (a->since_restart < EMA_MIN_CONFLICTS)
        return 0;
    double fast = a->fast / (1.0 - a->fast_weight);
    double slow = a->slow / (1.0 - a->slow_weight);
    return fast > EMA_MARGIN * slow;
}

/* ---- search ---- */

/* An eliminated variable leaves the heap at its first pop and, never being
 * assigned, is never put back by backtrack(). */
static uint32_t pick_branch(Solver *s) {
    while (!heap_empty(&s->heap)) {
        uint32_t v = heap_pop(&s->heap);
        if (s->vals[2 * v] == 0 && !s->eliminated[v]) {
            int positive = s->phase[v];
            if (s->stable && s->target[v] != 0)
                positive = s->target[v] > 0;
            return 2 * v + (positive ? 0u : 1u);
        }
    }
    return LIT_UNDEF;
}

/* Stable mode, at a conflict: the trail before the last decision was fully
 * propagated without conflict; if it is the longest such trail since the
 * last restart, its polarities become the target phase. */
static void update_target(Solver *s) {
    uint32_t n = s->trail_lim[s->decision_level];
    if (n <= s->target_size)
        return;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t lit = s->trail[i];
        s->target[lit >> 1] = (lit & 1u) ? -1 : 1;
    }
    s->target_size = n;
}

static void restart(Solver *s) {
    backtrack(s, 0);
    s->stats.restarts++;
    s->lbd_avg.since_restart = 0;
    s->target_size = 0;
}

static int restart_due(const Solver *s) {
    if (s->stable)
        return s->lbd_avg.since_restart >= solver_luby(s->luby_index) * LUBY_UNIT;
    return lbd_averages_restart(&s->lbd_avg);
}

static uint64_t add_saturating(uint64_t a, uint64_t b) { return b > UINT64_MAX - a ? UINT64_MAX : a + b; }

/* Ends the current mode phase: the other mode starts with a restart and
 * phase i + 1 lasts MODE_FIRST_PHASE * 2^(i + 1) conflicts, counted from the
 * scheduled end of phase i. */
static void switch_mode(Solver *s) {
    s->stable = !s->stable;
    s->mode_phase++;
    uint64_t length = s->mode_phase < 40 ? (uint64_t)MODE_FIRST_PHASE << s->mode_phase : UINT64_MAX;
    s->next_mode_switch = add_saturating(s->next_mode_switch, length);
    s->stats.mode_switches++;
    restart(s);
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

    for (;;) {
        if (propagate(s)) {
            s->stats.conflicts++;
            if (s->decision_level == 0)
                return answer_unsat(s);
            if (s->stable)
                update_target(s);
            uint32_t lbd;
            uint32_t back = analyze(s, &lbd);
            proof_add(s->proof, s->learnt, s->learnt_size);
            if (proof_failed(s->proof))
                return SOLVER_UNKNOWN;
            backtrack(s, back);
            learn(s, lbd);
            decay(s);
            lbd_averages_update(&s->lbd_avg, lbd);
            if (s->stats.conflicts % TIME_CHECK_INTERVAL == 0 && out_of_time(s))
                return SOLVER_UNKNOWN;
            continue;
        }
        /* Fully propagated, no conflict: maintenance, then a decision. */
        if (s->decision_level == 0 && s->trail_size > s->simp_trail) {
            simplify(s);
            collect(s);
            if (proof_failed(s->proof))
                return SOLVER_UNKNOWN;
        }
        if (s->stats.conflicts >= s->next_mode_switch) {
            switch_mode(s);
            continue;
        }
        if (restart_due(s)) {
            restart(s);
            if (s->stable)
                s->luby_index++;
            continue;
        }
        if (s->stats.conflicts >= s->next_reduce) {
            solver_reduce(s);
            s->next_reduce = add_saturating(s->next_reduce, REDUCE_FIRST + REDUCE_STEP * s->stats.reductions);
            if (proof_failed(s->proof))
                return SOLVER_UNKNOWN;
        }
        uint32_t lit = pick_branch(s);
        if (lit == LIT_UNDEF)
            return proof_failed(s->proof) ? SOLVER_UNKNOWN : SOLVER_SAT;
        s->stats.decisions++;
        s->decision_level++;
        s->trail_lim[s->decision_level] = s->trail_size;
        assign(s, lit, REASON_NONE);
    }
}

/* ---- test hooks ---- */

void solver_add_learnt(Solver *s, const uint32_t *lits, size_t n, uint32_t lbd) {
    if (n == 2)
        watch_binary(s, lits[0], lits[1]);
    else
        attach_long(s, arena_add(s, lits, n, 1, lbd));
}

int solver_decide(Solver *s, uint32_t lit) {
    s->decision_level++;
    s->trail_lim[s->decision_level] = s->trail_size;
    assign(s, lit, REASON_NONE);
    return propagate(s);
}

static int same_literals(const uint32_t *a, const uint32_t *b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        size_t k = 0;
        while (k < n && b[k] != a[i])
            k++;
        if (k == n)
            return 0;
    }
    return 1;
}

int solver_has_clause(const Solver *s, const uint32_t *lits, size_t n) {
    if (n < 2)
        return 0;
    if (n == 2) {
        const WatchList *wl = &s->watches[lits[0]];
        for (size_t i = 0; i < wl->size; i++)
            if (wl->data[i].cref == WATCH_BINARY && wl->data[i].blocker == lits[1])
                return 1;
    }
    for (size_t cref = 0; cref < s->arena_size; cref += CLAUSE_HEADER + s->arena[cref])
        if (!(s->arena[cref + 1] & FLAG_DELETED) && s->arena[cref] == n &&
            same_literals(lits, clause_lits(s, (uint32_t)cref), n))
            return 1;
    return 0;
}

int solver_check(const Solver *s) {
    size_t n = s->arena_size;
    /* count[cref]: 0 if no live clause starts there, else 1 + its watches. */
    uint32_t *count = xcalloc(n + 1, sizeof *count);
    int ok = 1;
    for (size_t cref = 0; cref < n; cref += CLAUSE_HEADER + s->arena[cref])
        if (!(s->arena[cref + 1] & FLAG_DELETED))
            count[cref] = 1;
    for (uint32_t l = 2; l < 2 * s->nvars + 2; l++) {
        const WatchList *wl = &s->watches[l];
        for (size_t i = 0; i < wl->size; i++) {
            uint32_t cref = wl->data[i].cref;
            if (cref == WATCH_BINARY)
                continue;
            if (cref >= n || count[cref] == 0) {
                ok = 0;
                continue;
            }
            const uint32_t *c = clause_lits(s, cref);
            if (c[0] != l && c[1] != l)
                ok = 0;
            count[cref]++;
        }
    }
    for (size_t cref = 0; cref < n; cref += CLAUSE_HEADER + s->arena[cref])
        if (count[cref] != 0 && count[cref] != 3)
            ok = 0;
    for (uint32_t v = 1; v <= s->nvars; v++) {
        uint32_t r = s->reason[v];
        if (s->vals[2 * v] == 0 || r == REASON_NONE)
            continue;
        uint32_t lit = s->vals[2 * v] > 0 ? 2 * v : 2 * v + 1;
        if (reason_is_binary(r)) {
            if (s->vals[r & ~REASON_BINARY] >= 0)
                ok = 0;
            continue;
        }
        if (r >= n || count[r] == 0) {
            ok = 0;
            continue;
        }
        const uint32_t *c = clause_lits(s, r);
        if (c[0] != lit)
            ok = 0;
        for (uint32_t k = 1; k < clause_size(s, r); k++)
            if (s->vals[c[k]] >= 0)
                ok = 0;
    }
    free(count);
    return ok;
}
