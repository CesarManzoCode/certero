/* Preprocessing of the input formula (vault/CONTRACT.md §3.4): subsumption,
 * self-subsumption and bounded variable elimination over occurrence lists,
 * every step written to the DRAT proof. */
#ifndef CERTERO_SIMPLIFY_H
#define CERTERO_SIMPLIFY_H

#include <stddef.h>
#include <stdint.h>

#include "model.h"
#include "proof.h"

/* Status of a simplifier. */
#define SIMPLIFY_UNKNOWN 0 /* time limit, proof byte limit or proof write error */
#define SIMPLIFY_DONE 1    /* the remaining clauses go to the search */
#define SIMPLIFY_UNSAT 20  /* the empty clause is the last line of the proof */

/* Bounded variable elimination (§3.4): candidates have at most
 * SIMPLIFY_MAX_OCCS occurrences per polarity, and no resolvent may have more
 * than SIMPLIFY_MAX_RESOLVENT literals. */
#define SIMPLIFY_MAX_OCCS 10u
#define SIMPLIFY_MAX_RESOLVENT 20u

/* Work budget of the whole preprocessing, in literal and occurrence visits.
 * Reaching it ends the preprocessing early (the answer does not change);
 * being a count, not a clock, it keeps the run deterministic. */
#define SIMPLIFY_STEP_LIMIT 300000000ull

/* Work budget of each phase of a round (the subsumption, then the
 * elimination): SIMPLIFY_PHASE_STEPS_PER_LIT steps per live literal at the
 * start of the phase plus one per variable, and never less than
 * SIMPLIFY_PHASE_MIN_STEPS. A phase that spends it ends early: the
 * subsumption drops its queue, the elimination ends its round. */
#define SIMPLIFY_PHASE_STEPS_PER_LIT 10u
#define SIMPLIFY_PHASE_MIN_STEPS 1000000ull

typedef struct SimplifyStats {
    uint64_t subsumed;           /* clauses deleted as subsumed */
    uint64_t strengthened;       /* literals removed by self-subsumption */
    uint64_t eliminated_vars;
    uint64_t eliminated_clauses; /* clauses removed with eliminated variables */
    uint64_t resolvents;         /* resolvents added in their place */
    uint64_t rounds;             /* elimination rounds */
    uint64_t phase_limits;       /* phases ended by their own budget */
    int step_limit;              /* the work budget ran out */
} SimplifyStats;

typedef struct Simplifier Simplifier;

/* Simplifier over variables 1..nvars. `proof` may be NULL or disabled; it
 * must outlive the simplifier. */
Simplifier *simplify_new(uint32_t nvars, Proof *proof);
void simplify_free(Simplifier *sp);

/* Capacity hint from the size of the formula about to be added: reserves
 * the clause arena and sets the initial capacity of the occurrence lists to
 * the average number of occurrences per literal. Optional. */
void simplify_reserve(Simplifier *sp, size_t nclauses, size_t nlits);

/* Adds an input clause (literals 2*v + sign, no repeated literal, not a
 * tautology, as the DIMACS reader leaves them). An empty clause makes the
 * status SIMPLIFY_UNSAT at once; later clauses are then ignored. */
void simplify_add_clause(Simplifier *sp, const uint32_t *lits, size_t n);

/* Wall-clock budget, as solver_set_time_limit: the status becomes
 * SIMPLIFY_UNKNOWN once wall_seconds() passes start + limit. Checked every
 * few thousand steps. limit <= 0 means no limit. */
void simplify_set_time_limit(Simplifier *sp, double start, double limit);

/* Runs subsumption and elimination rounds until a round eliminates no
 * variable, the work budget runs out or the status leaves SIMPLIFY_DONE.
 * Returns the status. */
int simplify_run(Simplifier *sp);

int simplify_status(const Simplifier *sp);

/* Clause slots, in creation order (input clauses first, then resolvents).
 * simplify_clause returns NULL for a deleted slot, otherwise its literals
 * with the size in *n. */
size_t simplify_slots(const Simplifier *sp);
const uint32_t *simplify_clause(const Simplifier *sp, size_t slot, size_t *n);

int simplify_is_eliminated(const Simplifier *sp, uint32_t v);

/* Moves the reconstruction stack out of the simplifier into `out`, which the
 * caller frees with extension_free. */
void simplify_take_extension(Simplifier *sp, Extension *out);

const SimplifyStats *simplify_stats(const Simplifier *sp);

/* ---- test hooks: the two steps of simplify_run ---- */

/* Backward subsumption and self-subsumption of every queued clause (all
 * input clauses at first, then every new or strengthened one) until the
 * queue is empty. Returns the status. */
int simplify_subsume(Simplifier *sp);

/* Tries to eliminate variable v under the bounds above. Returns 1 if it was
 * eliminated; 0 if it was rejected or an empty resolvent ended the run with
 * SIMPLIFY_UNSAT. */
int simplify_eliminate(Simplifier *sp, uint32_t v);

#endif
