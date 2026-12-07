/* Unit tests for the preprocessing of vault/CONTRACT.md §3.4: subsumption,
 * self-subsumption, bounded variable elimination, model extension and the
 * DRAT lines of each step, checked by a small forward RUP checker.
 * Self-contained: no test framework, own CHECK macro. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "model.h"
#include "proof.h"
#include "simplify.h"
#include "solver.h"
#include "util.h"

static int checks, failures;

#define CHECK(cond)                                                                \
    do {                                                                           \
        checks++;                                                                  \
        if (!(cond)) {                                                             \
            failures++;                                                            \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                          \
    } while (0)

#define LEN(a) (sizeof(a) / sizeof((a)[0]))

/* ---- helpers ---- */

static void *checked(void *p) {
    if (!p) {
        perror("test_simplify");
        exit(2);
    }
    return p;
}

static uint32_t enc(int dimacs_lit) {
    return dimacs_lit > 0 ? 2u * (uint32_t)dimacs_lit : 2u * (uint32_t)(-dimacs_lit) + 1u;
}

static int dec(uint32_t lit) { return (lit & 1u) ? -(int)(lit >> 1) : (int)(lit >> 1); }

/* Whole content of `f` from the start, NUL-terminated. */
static char *read_all(FILE *f, size_t *len) {
    fflush(f);
    rewind(f);
    size_t cap = 1024, n = 0;
    char *buf = checked(malloc(cap));
    size_t got;
    while ((got = fread(buf + n, 1, cap - n - 1, f)) > 0) {
        n += got;
        if (cap - n - 1 == 0) {
            cap *= 2;
            buf = checked(realloc(buf, cap));
        }
    }
    buf[n] = '\0';
    *len = n;
    return buf;
}

/* Text proof written to a temporary file. */
typedef struct Capture {
    FILE *file;
    Proof proof;
} Capture;

static void capture_open(Capture *c) {
    c->file = checked(tmpfile());
    proof_open_stream(&c->proof, c->file, 0, 0);
}

static char *capture_close(Capture *c) {
    CHECK(proof_close(&c->proof) == 0);
    size_t len;
    char *text = read_all(c->file, &len);
    fclose(c->file);
    return text;
}

static int ends_with(const char *text, const char *suffix) {
    size_t n = strlen(text), k = strlen(suffix);
    return n >= k && strcmp(text + n - k, suffix) == 0;
}

/* Last line of a text proof is exactly "0". */
static int ends_with_empty_clause(const char *text) {
    size_t n = strlen(text);
    return ends_with(text, "0\n") && (n == 2 || text[n - 3] == '\n');
}

/* Simplifier over a formula written as DIMACS literals, clauses ended by 0. */
static Simplifier *build(uint32_t nvars, const int *f, size_t len, Proof *p) {
    Simplifier *sp = simplify_new(nvars, p);
    uint32_t c[64];
    size_t n = 0;
    for (size_t i = 0; i < len; i++) {
        if (f[i] == 0) {
            simplify_add_clause(sp, c, n);
            n = 0;
        } else {
            c[n++] = enc(f[i]);
        }
    }
    return sp;
}

static size_t live_clauses(const Simplifier *sp) {
    size_t live = 0, n;
    for (size_t i = 0; i < simplify_slots(sp); i++)
        if (simplify_clause(sp, i, &n))
            live++;
    return live;
}

/* A live clause with exactly these literals, in any order. */
static int has_clause(const Simplifier *sp, const int *lits, size_t n) {
    for (size_t i = 0; i < simplify_slots(sp); i++) {
        size_t m;
        const uint32_t *c = simplify_clause(sp, i, &m);
        if (!c || m != n)
            continue;
        size_t found = 0;
        for (size_t k = 0; k < n; k++)
            for (size_t j = 0; j < m; j++)
                if (c[j] == enc(lits[k]))
                    found++;
        if (found == n)
            return 1;
    }
    return 0;
}

static int lit_true(const int8_t *value, uint32_t lit) { return (value[lit >> 1] > 0) == !(lit & 1u); }

/* value satisfies every clause of a 0-separated DIMACS formula. */
static int satisfies_ints(const int8_t *value, const int *f, size_t len) {
    int sat = 0;
    for (size_t i = 0; i < len; i++) {
        if (f[i] == 0) {
            if (!sat)
                return 0;
            sat = 0;
        } else if (lit_true(value, enc(f[i]))) {
            sat = 1;
        }
    }
    return 1;
}

/* value satisfies every live clause of the simplifier. */
static int satisfies_simplified(const int8_t *value, const Simplifier *sp) {
    for (size_t i = 0; i < simplify_slots(sp); i++) {
        size_t n;
        const uint32_t *c = simplify_clause(sp, i, &n);
        if (!c)
            continue;
        int sat = 0;
        for (size_t k = 0; k < n; k++)
            if (lit_true(value, c[k]))
                sat = 1;
        if (!sat)
            return 0;
    }
    return 1;
}

/* value satisfies clause by clause a formula stored as lits[start[i] ..
 * start[i + 1]). */
static int satisfies(const int8_t *value, const uint32_t *lits, const size_t *start, size_t m) {
    for (size_t i = 0; i < m; i++) {
        int sat = 0;
        for (size_t k = start[i]; k < start[i + 1]; k++)
            if (lit_true(value, lits[k]))
                sat = 1;
        if (!sat)
            return 0;
    }
    return 1;
}

/* Every assignment of variables 1..nvars that satisfies the simplified
 * formula, once extended, satisfies the original one; there is at least one. */
static int extension_complete(const Simplifier *sp, const Extension *ext, uint32_t nvars, const int *f, size_t len) {
    int8_t value[32];
    int models = 0;
    for (uint32_t mask = 0; mask < (1u << nvars); mask++) {
        value[0] = 0;
        for (uint32_t v = 1; v <= nvars; v++)
            value[v] = ((mask >> (v - 1)) & 1u) ? 1 : -1;
        if (!satisfies_simplified(value, sp))
            continue;
        model_extend(ext, value);
        if (!satisfies_ints(value, f, len))
            return 0;
        models++;
    }
    return models > 0;
}

/* ---- forward RUP checker ---- */

/* Clause database of DIMACS literals: the input formula, then every proof
 * line in order. An addition must be RUP against the live clauses (every
 * step of certero is); a deletion must match a live clause exactly, which
 * is stricter than drat-trim. */
typedef struct Checker {
    uint32_t nvars;
    int *lits;
    size_t nlits, lits_cap;
    size_t *start;
    uint32_t *len;
    uint8_t *alive;
    size_t n, cap;
    int8_t *val;
} Checker;

static void checker_init(Checker *ck, uint32_t nvars) {
    memset(ck, 0, sizeof *ck);
    ck->nvars = nvars;
    ck->val = checked(calloc((size_t)nvars + 1, 1));
}

static void checker_free(Checker *ck) {
    free(ck->lits);
    free(ck->start);
    free(ck->len);
    free(ck->alive);
    free(ck->val);
}

static void checker_add(Checker *ck, const int *lits, size_t n) {
    if (ck->nlits + n > ck->lits_cap) {
        ck->lits_cap = 2 * (ck->nlits + n) + 64;
        ck->lits = checked(realloc(ck->lits, ck->lits_cap * sizeof *ck->lits));
    }
    if (ck->n == ck->cap) {
        ck->cap = 2 * ck->cap + 64;
        ck->start = checked(realloc(ck->start, ck->cap * sizeof *ck->start));
        ck->len = checked(realloc(ck->len, ck->cap * sizeof *ck->len));
        ck->alive = checked(realloc(ck->alive, ck->cap));
    }
    memcpy(ck->lits + ck->nlits, lits, n * sizeof *lits);
    ck->start[ck->n] = ck->nlits;
    ck->len[ck->n] = (uint32_t)n;
    ck->alive[ck->n] = 1;
    ck->nlits += n;
    ck->n++;
}

static int same_set(const int *a, size_t na, const int *b, size_t nb) {
    if (na != nb)
        return 0;
    for (size_t i = 0; i < na; i++) {
        int found = 0;
        for (size_t j = 0; j < nb; j++)
            if (a[i] == b[j])
                found = 1;
        if (!found)
            return 0;
    }
    return 1;
}

static int checker_delete(Checker *ck, const int *lits, size_t n) {
    for (size_t i = 0; i < ck->n; i++) {
        if (ck->alive[i] && same_set(ck->lits + ck->start[i], ck->len[i], lits, n)) {
            ck->alive[i] = 0;
            return 1;
        }
    }
    return 0;
}

static int value_of(const int8_t *val, int l) { return l > 0 ? val[l] : -val[-l]; }

/* Assigns the negation of the clause and propagates over the live clauses
 * until a conflict (RUP) or a fixpoint (not RUP). */
static int checker_rup(Checker *ck, const int *lits, size_t n) {
    int8_t *val = ck->val;
    memset(val, 0, (size_t)ck->nvars + 1);
    for (size_t k = 0; k < n; k++) {
        if (value_of(val, lits[k]) > 0)
            return 1; /* complementary literals: a tautology */
        val[abs(lits[k])] = lits[k] > 0 ? -1 : 1;
    }
    for (;;) {
        int changed = 0;
        for (size_t i = 0; i < ck->n; i++) {
            if (!ck->alive[i])
                continue;
            const int *c = ck->lits + ck->start[i];
            uint32_t unassigned = 0;
            int last = 0, sat = 0;
            for (uint32_t k = 0; k < ck->len[i] && !sat; k++) {
                int v = value_of(val, c[k]);
                if (v > 0)
                    sat = 1;
                else if (v == 0) {
                    unassigned++;
                    last = c[k];
                }
            }
            if (sat)
                continue;
            if (unassigned == 0)
                return 1;
            if (unassigned == 1) {
                val[abs(last)] = last > 0 ? 1 : -1;
                changed = 1;
            }
        }
        if (!changed)
            return 0;
    }
}

/* Checks a text proof against the formula. Returns the number of bad lines
 * (additions that are not RUP, deletions of no live clause, unparsable
 * text); *ends_empty tells whether the last line adds the empty clause. */
static int check_proof(const char *text, uint32_t nvars, const uint32_t *lits, const size_t *start, size_t m,
                       int *ends_empty) {
    Checker ck;
    checker_init(&ck, nvars);
    int buf[256];
    for (size_t i = 0; i < m; i++) {
        size_t n = 0;
        for (size_t k = start[i]; k < start[i + 1]; k++)
            buf[n++] = dec(lits[k]);
        checker_add(&ck, buf, n);
    }
    int bad = 0;
    *ends_empty = 0;
    const char *p = text;
    while (*p) {
        int deletion = 0;
        if (*p == 'd') {
            deletion = 1;
            p++;
        }
        size_t n = 0;
        for (;;) {
            char *end;
            long x = strtol(p, &end, 10);
            if (end == p || n == LEN(buf)) {
                checker_free(&ck);
                return bad + 1;
            }
            p = end;
            if (x == 0)
                break;
            buf[n++] = (int)x;
        }
        while (*p == ' ' || *p == '\n')
            p++;
        if (deletion) {
            if (!checker_delete(&ck, buf, n))
                bad++;
            *ends_empty = 0;
        } else {
            if (!checker_rup(&ck, buf, n))
                bad++;
            checker_add(&ck, buf, n);
            *ends_empty = n == 0;
        }
    }
    checker_free(&ck);
    return bad;
}

/* Proof check for a formula written as 0-separated DIMACS literals. */
static int check_proof_ints(const char *text, uint32_t nvars, const int *f, size_t len, int *ends_empty) {
    uint32_t lits[256];
    size_t start[64], n = 0, m = 0;
    start[0] = 0;
    for (size_t i = 0; i < len; i++) {
        if (f[i] == 0)
            start[++m] = n;
        else
            lits[n++] = enc(f[i]);
    }
    return check_proof(text, nvars, lits, start, m, ends_empty);
}

/* ---- the pipeline of main.c ---- */

/* Optional preprocessing, search, model extension, as main.c runs them.
 * Returns the answer; after SOLVER_SAT value[1..nvars] is the model. */
static int solve(uint32_t nvars, const uint32_t *lits, const size_t *start, size_t m, int preprocess, Proof *p,
                 int8_t *value, uint64_t *eliminated) {
    Extension ext;
    extension_init(&ext);
    Solver *s = NULL;
    int result = SOLVER_UNKNOWN;
    if (preprocess) {
        Simplifier *sp = simplify_new(nvars, p);
        for (size_t i = 0; i < m; i++)
            simplify_add_clause(sp, lits + start[i], start[i + 1] - start[i]);
        int status = simplify_run(sp);
        *eliminated += simplify_stats(sp)->eliminated_vars;
        if (status == SIMPLIFY_DONE) {
            s = solver_new(nvars, p);
            for (size_t i = 0; i < simplify_slots(sp); i++) {
                size_t n;
                const uint32_t *c = simplify_clause(sp, i, &n);
                if (c)
                    solver_add_clause(s, c, n);
            }
            for (uint32_t v = 1; v <= nvars; v++)
                if (simplify_is_eliminated(sp, v))
                    solver_eliminate(s, v);
            simplify_take_extension(sp, &ext);
        } else if (status == SIMPLIFY_UNSAT) {
            result = SOLVER_UNSAT;
        }
        simplify_free(sp);
    } else {
        s = solver_new(nvars, p);
        for (size_t i = 0; i < m; i++)
            solver_add_clause(s, lits + start[i], start[i + 1] - start[i]);
    }
    if (s)
        result = solver_solve(s);
    if (result == SOLVER_SAT) {
        value[0] = 0;
        for (uint32_t v = 1; v <= nvars; v++)
            value[v] = (int8_t)solver_value(s, v);
        model_extend(&ext, value);
    }
    solver_free(s);
    extension_free(&ext);
    return result;
}

/* ---- subsumption and self-subsumption ---- */

static void test_subsumption(void) {
    /* (1 2) subsumes (1 2 3) and (1 2 -4); nothing else changes. */
    static const int f[] = {1, 2, 0, 1, 2, 3, 0, 1, 2, -4, 0, -3, 4, 5, 0, 2, 5, 0};
    Capture cap;
    capture_open(&cap);
    Simplifier *sp = build(5, f, LEN(f), &cap.proof);
    CHECK(simplify_subsume(sp) == SIMPLIFY_DONE);
    CHECK(live_clauses(sp) == 3);
    CHECK(has_clause(sp, (int[]){1, 2}, 2));
    CHECK(has_clause(sp, (int[]){-3, 4, 5}, 3));
    CHECK(has_clause(sp, (int[]){2, 5}, 2));
    CHECK(simplify_stats(sp)->subsumed == 2);
    CHECK(simplify_stats(sp)->strengthened == 0);
    simplify_free(sp);
    char *text = capture_close(&cap);
    CHECK(strcmp(text, "d 1 2 3 0\nd 1 2 -4 0\n") == 0);
    int ends;
    CHECK(check_proof_ints(text, 5, f, LEN(f), &ends) == 0);
    free(text);
}

static void test_self_subsumption(void) {
    /* (1 2) and (-1 2 3) resolve to (2 3), which replaces (-1 2 3). */
    static const int f[] = {1, 2, 0, -1, 2, 3, 0, 3, 4, 0, -2, 4, 5, 0};
    Capture cap;
    capture_open(&cap);
    Simplifier *sp = build(5, f, LEN(f), &cap.proof);
    CHECK(simplify_subsume(sp) == SIMPLIFY_DONE);
    CHECK(live_clauses(sp) == 4);
    CHECK(has_clause(sp, (int[]){1, 2}, 2));
    CHECK(has_clause(sp, (int[]){2, 3}, 2));
    CHECK(!has_clause(sp, (int[]){-1, 2, 3}, 3));
    CHECK(has_clause(sp, (int[]){3, 4}, 2));
    CHECK(has_clause(sp, (int[]){-2, 4, 5}, 3));
    CHECK(simplify_stats(sp)->subsumed == 0);
    CHECK(simplify_stats(sp)->strengthened == 1);
    simplify_free(sp);
    char *text = capture_close(&cap);
    /* The shorter clause comes before the deletion of the original. */
    CHECK(strcmp(text, "2 3 0\nd -1 2 3 0\n") == 0);
    int ends;
    CHECK(check_proof_ints(text, 5, f, LEN(f), &ends) == 0);
    free(text);
}

static void test_unit_cascade(void) {
    /* The unit (1) subsumes (1 4 5) and strengthens (-1 2) to (2), which in
     * turn strengthens (-2 3) to (3). */
    static const int f[] = {1, 0, -1, 2, 0, -2, 3, 0, 1, 4, 5, 0};
    Capture cap;
    capture_open(&cap);
    Simplifier *sp = build(5, f, LEN(f), &cap.proof);
    CHECK(simplify_subsume(sp) == SIMPLIFY_DONE);
    CHECK(live_clauses(sp) == 3);
    CHECK(has_clause(sp, (int[]){1}, 1));
    CHECK(has_clause(sp, (int[]){2}, 1));
    CHECK(has_clause(sp, (int[]){3}, 1));
    CHECK(simplify_stats(sp)->subsumed == 1);
    CHECK(simplify_stats(sp)->strengthened == 2);
    simplify_free(sp);
    char *text = capture_close(&cap);
    CHECK(strcmp(text, "d 1 4 5 0\n2 0\nd -1 2 0\n3 0\nd -2 3 0\n") == 0);
    int ends;
    CHECK(check_proof_ints(text, 5, f, LEN(f), &ends) == 0);
    free(text);
}

static void test_unsat_by_preprocessing(void) {
    /* All four clauses over variables 1 and 2: self-subsumption derives (1),
     * (2), (-2) and then the empty clause, with no search. */
    static const int f[] = {1, 2, 0, 1, -2, 0, -1, 2, 0, -1, -2, 0};
    Capture cap;
    capture_open(&cap);
    Simplifier *sp = build(2, f, LEN(f), &cap.proof);
    CHECK(simplify_run(sp) == SIMPLIFY_UNSAT);
    CHECK(simplify_status(sp) == SIMPLIFY_UNSAT);
    CHECK(simplify_stats(sp)->eliminated_vars == 0);
    simplify_free(sp);
    char *text = capture_close(&cap);
    CHECK(strcmp(text, "1 0\nd 1 -2 0\n2 0\nd -1 2 0\nd 1 2 0\n-2 0\nd -1 -2 0\n0\n") == 0);
    CHECK(ends_with_empty_clause(text));
    int ends;
    CHECK(check_proof_ints(text, 2, f, LEN(f), &ends) == 0);
    CHECK(ends);
    free(text);

    /* Same answer through the pipeline of main.c: the search never starts. */
    uint32_t lits[8];
    size_t start[5];
    for (size_t i = 0, n = 0, m = 0; i < LEN(f); i++) {
        if (f[i] == 0) {
            start[++m] = n;
        } else {
            lits[n++] = enc(f[i]);
        }
    }
    start[0] = 0;
    int8_t value[3];
    uint64_t eliminated = 0;
    capture_open(&cap);
    CHECK(solve(2, lits, start, 4, 1, &cap.proof, value, &eliminated) == SOLVER_UNSAT);
    text = capture_close(&cap);
    CHECK(ends_with_empty_clause(text));
    free(text);
}

static void test_empty_input_clause(void) {
    static const int f[] = {1, 2, 0, 0, -1, 0};
    Capture cap;
    capture_open(&cap);
    Simplifier *sp = build(2, f, LEN(f), &cap.proof);
    CHECK(simplify_status(sp) == SIMPLIFY_UNSAT);
    CHECK(simplify_run(sp) == SIMPLIFY_UNSAT);
    simplify_free(sp);
    char *text = capture_close(&cap);
    CHECK(strcmp(text, "0\n") == 0);
    free(text);
}

/* ---- bounded variable elimination ---- */

static void test_elimination(void) {
    /* Variable 1: P = (1 2) (1 3), N = (-1 4) (-1 -2 5). Of the four
     * resolvents (2 -2 5) is a tautology; the other three replace the four
     * clauses, within the bound. */
    static const int f[] = {1, 2, 0, 1, 3, 0, -1, 4, 0, -1, -2, 5, 0};
    Capture cap;
    capture_open(&cap);
    Simplifier *sp = build(5, f, LEN(f), &cap.proof);
    CHECK(simplify_eliminate(sp, 1) == 1);
    CHECK(simplify_is_eliminated(sp, 1));
    CHECK(simplify_status(sp) == SIMPLIFY_DONE);
    CHECK(live_clauses(sp) == 3);
    CHECK(has_clause(sp, (int[]){2, 4}, 2));
    CHECK(has_clause(sp, (int[]){3, 4}, 2));
    CHECK(has_clause(sp, (int[]){3, -2, 5}, 3));
    const SimplifyStats *st = simplify_stats(sp);
    CHECK(st->eliminated_vars == 1);
    CHECK(st->eliminated_clauses == 4);
    CHECK(st->resolvents == 3);
    /* Already eliminated: no second attempt. */
    CHECK(simplify_eliminate(sp, 1) == 0);

    /* Reconstruction: the clauses of variable 1, pivot first. */
    Extension ext;
    simplify_take_extension(sp, &ext);
    static const uint32_t stack[] = {2, 4, 2, 2, 6, 2, 3, 8, 2, 3, 5, 10, 3};
    CHECK(ext.size == LEN(stack));
    CHECK(ext.size == LEN(stack) && memcmp(ext.data, stack, sizeof stack) == 0);
    CHECK(extension_complete(sp, &ext, 5, f, LEN(f)));
    /* By hand: 2 false, 3 4 true leaves only (1 2) to fix. */
    int8_t value[6] = {0, -1, -1, 1, 1, -1};
    model_extend(&ext, value);
    CHECK(value[1] == 1);
    extension_free(&ext);
    simplify_free(sp);

    char *text = capture_close(&cap);
    /* Every resolvent is added before any clause of the variable is deleted. */
    CHECK(strcmp(text, "2 4 0\n3 4 0\n3 -2 5 0\nd 1 2 0\nd 1 3 0\nd -1 4 0\nd -1 -2 5 0\n") == 0);
    int ends;
    CHECK(check_proof_ints(text, 5, f, LEN(f), &ends) == 0);
    free(text);
}

static void test_elimination_rejected(void) {
    /* 3 x 3 clauses give 9 resolvents for 6 clauses: rejected, nothing written. */
    static const int f[] = {1, 2, 0, 1, 3, 0, 1, 4, 0, -1, 5, 0, -1, 6, 0, -1, 7, 0};
    Capture cap;
    capture_open(&cap);
    Simplifier *sp = build(7, f, LEN(f), &cap.proof);
    CHECK(simplify_eliminate(sp, 1) == 0);
    CHECK(!simplify_is_eliminated(sp, 1));
    CHECK(simplify_status(sp) == SIMPLIFY_DONE);
    CHECK(live_clauses(sp) == 6);
    CHECK(simplify_stats(sp)->eliminated_vars == 0);
    simplify_free(sp);
    char *text = capture_close(&cap);
    CHECK(strcmp(text, "") == 0);
    free(text);
}

static void test_resolvent_length(void) {
    /* One resolvent of 21 literals: rejected although 1 <= 2. */
    static const int longer[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 0, -1, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 0};
    Simplifier *sp = build(22, longer, LEN(longer), NULL);
    CHECK(simplify_eliminate(sp, 1) == 0);
    CHECK(live_clauses(sp) == 2);
    simplify_free(sp);

    /* 20 literals is still allowed. */
    static const int limit[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 0, -1, 13, 14, 15, 16, 17, 18, 19, 20, 21, 0};
    sp = build(21, limit, LEN(limit), NULL);
    CHECK(simplify_eliminate(sp, 1) == 1);
    CHECK(live_clauses(sp) == 1);
    CHECK(has_clause(sp, (int[]){2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21}, 20));
    simplify_free(sp);
}

static void test_elimination_unsat(void) {
    /* Eliminating 1 leaves (2) and (-2); eliminating 2 then meets the empty
     * resolvent, which closes the proof. */
    static const int f[] = {1, 2, 0, 1, -2, 0, -1, 2, 0, -1, -2, 0};
    Capture cap;
    capture_open(&cap);
    Simplifier *sp = build(2, f, LEN(f), &cap.proof);
    CHECK(simplify_eliminate(sp, 1) == 1);
    CHECK(live_clauses(sp) == 2);
    CHECK(has_clause(sp, (int[]){2}, 1));
    CHECK(has_clause(sp, (int[]){-2}, 1));
    CHECK(simplify_eliminate(sp, 2) == 0);
    CHECK(simplify_status(sp) == SIMPLIFY_UNSAT);
    simplify_free(sp);
    char *text = capture_close(&cap);
    CHECK(strcmp(text, "2 0\n-2 0\nd 1 2 0\nd 1 -2 0\nd -1 2 0\nd -1 -2 0\n0\n") == 0);
    int ends;
    CHECK(check_proof_ints(text, 2, f, LEN(f), &ends) == 0);
    CHECK(ends);
    free(text);
}

static void test_pure_literals(void) {
    /* (1 2) (-1 3): variables 2 and 3 (one occurrence each) go first, with no
     * resolvents; the empty formula leaves variable 1 to the search. */
    static const int f[] = {1, 2, 0, -1, 3, 0};
    uint32_t lits[4] = {enc(1), enc(2), enc(-1), enc(3)};
    size_t start[3] = {0, 2, 4};
    Capture cap;
    capture_open(&cap);
    Simplifier *sp = build(3, f, LEN(f), &cap.proof);
    CHECK(simplify_run(sp) == SIMPLIFY_DONE);
    CHECK(simplify_is_eliminated(sp, 2));
    CHECK(simplify_is_eliminated(sp, 3));
    CHECK(!simplify_is_eliminated(sp, 1));
    CHECK(live_clauses(sp) == 0);
    simplify_free(sp);
    char *text = capture_close(&cap);
    CHECK(strcmp(text, "d 1 2 0\nd -1 3 0\n") == 0);
    free(text);

    int8_t value[4];
    uint64_t eliminated = 0;
    CHECK(solve(3, lits, start, 2, 1, NULL, value, &eliminated) == SOLVER_SAT);
    CHECK(eliminated == 2);
    CHECK(satisfies(value, lits, start, 2));
}

static void test_eliminated_never_decided(void) {
    Solver *s = solver_new(3, NULL);
    for (uint32_t v = 1; v <= 3; v++)
        solver_eliminate(s, v);
    CHECK(solver_solve(s) == SOLVER_SAT);
    CHECK(solver_stats(s)->decisions == 0);
    solver_free(s);
}

static void test_time_limit(void) {
    static const int f[] = {1, 2, 0, 1, 2, 3, 0};
    Simplifier *sp = build(3, f, LEN(f), NULL);
    simplify_set_time_limit(sp, wall_seconds() - 10.0, 1.0);
    CHECK(simplify_run(sp) == SIMPLIFY_UNKNOWN);
    simplify_free(sp);
}

/* ---- random 3-SAT with and without preprocessing ---- */

static uint64_t rng_state = 0x5eed5eed12345678ull;

/* splitmix64 */
static uint64_t rng_next(void) {
    uint64_t z = (rng_state += 0x9e3779b97f4a7c15ull);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
    return z ^ (z >> 31);
}

static uint32_t rng(uint32_t bound) { return (uint32_t)(rng_next() % bound); }

static void test_random_formulas(void) {
    enum { N = 20, FORMULAS = 200, MAX_M = 100 };
    uint32_t lits[3 * MAX_M];
    size_t start[MAX_M + 1];
    int sat = 0, unsat = 0, agree = 0, models_ok = 0, proofs_ok = 0;
    uint64_t eliminated = 0;
    for (int f = 0; f < FORMULAS; f++) {
        /* 3 to 5 clauses per variable: both answers occur. */
        size_t m = 60 + (size_t)(f % 41);
        for (size_t i = 0; i < m; i++) {
            uint32_t a = 1 + rng(N), b, c;
            do
                b = 1 + rng(N);
            while (b == a);
            do
                c = 1 + rng(N);
            while (c == a || c == b);
            start[i] = 3 * i;
            lits[3 * i] = 2 * a + rng(2);
            lits[3 * i + 1] = 2 * b + rng(2);
            lits[3 * i + 2] = 2 * c + rng(2);
        }
        start[m] = 3 * m;

        int8_t plain_value[N + 1], pre_value[N + 1];
        int plain = solve(N, lits, start, m, 0, NULL, plain_value, &eliminated);
        Capture cap;
        capture_open(&cap);
        int pre = solve(N, lits, start, m, 1, &cap.proof, pre_value, &eliminated);
        char *text = capture_close(&cap);

        int ok = plain != SOLVER_UNKNOWN && plain == pre;
        agree += ok;
        if (ok && pre == SOLVER_SAT) {
            sat++;
            models_ok += satisfies(plain_value, lits, start, m) && satisfies(pre_value, lits, start, m);
        } else if (ok && pre == SOLVER_UNSAT) {
            unsat++;
            models_ok++;
        }
        int ends;
        int bad = check_proof(text, N, lits, start, m, &ends);
        proofs_ok += bad == 0 && (pre != SOLVER_UNSAT || (ends && ends_with_empty_clause(text)));
        free(text);
    }
    CHECK(agree == FORMULAS);
    CHECK(models_ok == FORMULAS);
    CHECK(proofs_ok == FORMULAS);
    CHECK(sat > 0);
    CHECK(unsat > 0);
    CHECK(eliminated > 0);
}

int main(void) {
    test_subsumption();
    test_self_subsumption();
    test_unit_cascade();
    test_unsat_by_preprocessing();
    test_empty_input_clause();
    test_elimination();
    test_elimination_rejected();
    test_resolvent_length();
    test_elimination_unsat();
    test_pure_literals();
    test_eliminated_never_decided();
    test_time_limit();
    test_random_formulas();
    if (failures) {
        fprintf(stderr, "test_simplify: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("test_simplify: %d checks passed\n", checks);
    return 0;
}
