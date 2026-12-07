/* CDCL search (vault/CONTRACT.md §3.2 and §3.3). */
#ifndef CERTERO_SOLVER_H
#define CERTERO_SOLVER_H

#include <stddef.h>
#include <stdint.h>

#include "proof.h"

#define SOLVER_UNKNOWN 0
#define SOLVER_SAT 10
#define SOLVER_UNSAT 20

typedef struct Solver Solver;

typedef struct SolverStats {
    uint64_t conflicts;
    uint64_t decisions;
    uint64_t propagations;
    uint64_t restarts;
    uint64_t mode_switches;
    uint64_t learned;
    uint64_t learned_literals;
    uint64_t minimized_literals;
    uint64_t reductions;
    uint64_t reduced_clauses;    /* learned clauses deleted by reductions */
    uint64_t simplifications;    /* level-0 simplification rounds */
    uint64_t satisfied_clauses;  /* clauses deleted as satisfied at level 0 */
    uint64_t shortened_clauses;  /* clauses that lost literals false at level 0 */
    uint64_t rephases;           /* stable-mode rephasings */
    uint64_t vivify_rounds;      /* vivification rounds, one after each reduction */
    uint64_t vivify_checked;     /* learned clauses tried by vivification */
    uint64_t vivified;           /* learned clauses strengthened by vivification */
    uint64_t vivified_literals;  /* literals removed by vivification */
    uint64_t vivify_propagations; /* propagations made by vivification, not in `propagations` */
} SolverStats;

/* Schedule of the search and of the inprocessing (vault/CONTRACT.md §3.3 and
 * §3.4). solver_new uses the values of solver_default_tuning; tests shorten
 * them to reach the inprocessing on small formulas. */
typedef struct SolverTuning {
    int inprocess;          /* vivification and rephasing on (1) or off (0) */
    uint32_t mode_first;    /* mode phase i lasts mode_first * 2^i conflicts */
    uint32_t reduce_first;  /* reduction k comes reduce_first + reduce_step * k conflicts after the previous one */
    uint32_t reduce_step;
    uint32_t rephase_unit;  /* rephasing j comes rephase_unit * j stable-mode conflicts after the previous one */
    uint32_t vivify_percent; /* vivification budget: this percent of the search propagations since the last round */
} SolverTuning;

/* Solver over variables 1..nvars. `proof` may be NULL or disabled; it must
 * outlive the solver. */
Solver *solver_new(uint32_t nvars, Proof *proof);
void solver_free(Solver *s);

/* Adds an input clause, literals encoded as 2*v + sign. The clause must have
 * no repeated literals and must not be a tautology (the DIMACS reader
 * guarantees both). Must be called before solver_solve. */
void solver_add_clause(Solver *s, const uint32_t *lits, size_t n);

/* Capacity hint from the size of the formula about to be added: reserves the
 * arena and sets the initial capacity of every watch list to the average
 * number of watches per literal; both still grow geometrically. Optional. */
void solver_reserve(Solver *s, size_t nclauses, size_t nlits);

void solver_default_tuning(SolverTuning *t);
/* Must be called before solver_solve. */
void solver_set_tuning(Solver *s, const SolverTuning *t);

/* Marks v as eliminated by preprocessing (vault/CONTRACT.md §3.4): it occurs
 * in no clause given to the solver and is never decided, so after SOLVER_SAT
 * it is unassigned and solver_value reports it false until model_extend
 * fixes it. */
void solver_eliminate(Solver *s, uint32_t v);

/* Wall-clock budget: give up with SOLVER_UNKNOWN once wall_seconds() passes
 * start + limit. Checked every 1024 conflicts. limit <= 0 means no limit. */
void solver_set_time_limit(Solver *s, double start, double limit);

/* Returns SOLVER_SAT, SOLVER_UNSAT or SOLVER_UNKNOWN. An UNSAT answer ends
 * the proof with the empty clause; every learned clause is written to the
 * proof before it is used and every deleted or shortened clause gets its
 * deletion line. SOLVER_UNKNOWN also when the proof reaches its byte limit. */
int solver_solve(Solver *s);

/* After SOLVER_SAT: 1 if variable v is true, -1 if false. */
int solver_value(const Solver *s, uint32_t v);

const SolverStats *solver_stats(const Solver *s);

/* ---- restart policies (§3.3), public so that tests can drive them ---- */

/* Term i >= 1 of the Luby sequence 1, 1, 2, 1, 1, 2, 4, ... */
uint64_t solver_luby(uint64_t i);

/* Exponential moving averages of the LBD of learned clauses, fast
 * (alpha 1/32) and slow (alpha 1/4096), both started at 0 and read through
 * the bias correction average / (1 - (1 - alpha)^t). */
typedef struct LbdAverages {
    double fast, slow;
    double fast_weight, slow_weight; /* (1 - alpha)^t after t updates */
    uint64_t since_restart;          /* conflicts since the last restart */
} LbdAverages;

void lbd_averages_init(LbdAverages *a);
/* Records the LBD of one conflict. */
void lbd_averages_update(LbdAverages *a, uint32_t lbd);
/* Focused-mode restart test: at least 2 conflicts since the last restart and
 * corrected fast > 1.25 * corrected slow. The caller sets since_restart to 0
 * when it restarts. */
int lbd_averages_restart(const LbdAverages *a);

/* ---- test hooks: internal steps exposed for tests/test_search.c ---- */

/* Adds a learned clause with the given LBD, not written to the proof (the
 * caller vouches for it). n >= 2. */
void solver_add_learnt(Solver *s, const uint32_t *lits, size_t n, uint32_t lbd);

/* Opens a new decision level, assigns `lit` and propagates. Returns 1 on a
 * conflict. Only for a solver that has no pending input units. */
int solver_decide(Solver *s, uint32_t lit);

/* One reduction step as the search runs it: level-0 simplification, deletion
 * of half the unused local clauses, arena compaction. Keeps the current
 * assignment and its reasons. */
void solver_reduce(Solver *s);

/* Vivification round (§3.4) with an explicit budget of propagations, as the
 * search runs it after a reduction: backtracks to level 0 and tries the core
 * and mid-tier learned clauses not tried before, in arena order. Each
 * strengthened clause is added to the proof before the original is deleted.
 * Returns 1 if a unit it found is refuted at level 0 (the caller then ends
 * the proof with the empty clause), 0 otherwise. */
int solver_vivify(Solver *s, uint64_t budget);

/* Rephasing (§3.4): backtracks to level 0 and resets the saved and target
 * phases, alternating SOLVER_REPHASE_BEST (the polarities of the longest
 * conflict-free trail seen, negative for the variables it did not assign)
 * and SOLVER_REPHASE_ORIGINAL (every variable negative), best first.
 * Returns which one it applied. */
#define SOLVER_REPHASE_BEST 1
#define SOLVER_REPHASE_ORIGINAL 2
int solver_rephase(Solver *s);

/* Records the current trail, fully propagated without conflict, as the best
 * phase if it is longer than the best one so far. */
void solver_record_best(Solver *s);

/* Saved phase of v: 1 positive, -1 negative. */
int solver_phase(const Solver *s, uint32_t v);

/* 1 if a live clause with exactly these literals (in any order) is stored,
 * as a binary clause in the watch lists or in the arena. */
int solver_has_clause(const Solver *s, const uint32_t *lits, size_t n);

/* Structural self-check: every live arena clause is watched exactly once on
 * each of its first two literals, no watch points to a deleted clause or
 * inside one, and every reason is live, implies its literal and has all its
 * other literals false. Returns 1 if all of that holds. */
int solver_check(const Solver *s);

#endif
