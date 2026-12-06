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
    uint64_t learned;
    uint64_t learned_literals;
    uint64_t minimized_literals;
} SolverStats;

/* Solver over variables 1..nvars. `proof` may be NULL or disabled; it must
 * outlive the solver. */
Solver *solver_new(uint32_t nvars, Proof *proof);
void solver_free(Solver *s);

/* Adds an input clause, literals encoded as 2*v + sign. The clause must have
 * no repeated literals and must not be a tautology (the DIMACS reader
 * guarantees both). Must be called before solver_solve. */
void solver_add_clause(Solver *s, const uint32_t *lits, size_t n);

/* Wall-clock budget: give up with SOLVER_UNKNOWN once wall_seconds() passes
 * start + limit. Checked every 1024 conflicts. limit <= 0 means no limit. */
void solver_set_time_limit(Solver *s, double start, double limit);

/* Returns SOLVER_SAT, SOLVER_UNSAT or SOLVER_UNKNOWN. An UNSAT answer ends
 * the proof with the empty clause; every learned clause is written to the
 * proof before it is used. */
int solver_solve(Solver *s);

/* After SOLVER_SAT: 1 if variable v is true, -1 if false. */
int solver_value(const Solver *s, uint32_t v);

const SolverStats *solver_stats(const Solver *s);

#endif
