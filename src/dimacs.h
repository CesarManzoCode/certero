/* DIMACS CNF reader with token semantics (vault/CONTRACT.md §2.1). */
#ifndef CERTERO_DIMACS_H
#define CERTERO_DIMACS_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "proof.h"

/* Largest variable index accepted; keeps 2*v + 1 below the reason tag bit. */
#define DIMACS_MAX_VARS ((1u << 29) - 1)

typedef struct Cnf {
    uint32_t nvars;            /* V from the header */
    uint64_t header_clauses;   /* C from the header */
    uint64_t read_clauses;     /* clauses read, tautologies included */
    size_t nclauses;           /* clauses kept: tautologies dropped, duplicates removed */
    size_t *start;             /* clause i is lits[start[i] .. start[i+1]) */
    uint32_t *lits;            /* literals encoded as 2*v + sign */
    int has_empty;             /* some kept clause is empty */
    int missing_final_zero;    /* the file ended inside a clause */
    uint64_t tautologies;      /* clauses dropped as tautologies */
    uint64_t reduced;          /* clauses that lost repeated literals */
    char error[160];           /* message when dimacs_read fails */
} Cnf;

/* Reads a whole DIMACS file. Repeated literals and tautologies are logged to
 * `proof` (which may be NULL or disabled). Returns 0 on success, -1 on a
 * read error with the message in cnf->error. The caller frees with cnf_free
 * in both cases. */
int dimacs_read(FILE *in, Cnf *cnf, Proof *proof);

static inline size_t cnf_clause_size(const Cnf *cnf, size_t i) { return cnf->start[i + 1] - cnf->start[i]; }
static inline const uint32_t *cnf_clause(const Cnf *cnf, size_t i) { return cnf->lits + cnf->start[i]; }

void cnf_free(Cnf *cnf);

#endif
