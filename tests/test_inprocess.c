/* Unit tests for the inprocessing of vault/CONTRACT.md §3.4 and the reading
 * of large instances: vivification of learned clauses and its DRAT lines,
 * the order of the rephasings, a DIMACS file of 200 000 variables and
 * 800 000 clauses, and random 3-SAT formulas solved with and without
 * inprocessing, their proofs checked by a small forward RUP checker.
 * Self-contained: no test framework, own CHECK macro. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dimacs.h"
#include "proof.h"
#include "solver.h"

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
        perror("test_inprocess");
        exit(2);
    }
    return p;
}

static uint32_t enc(int dimacs_lit) {
    return dimacs_lit > 0 ? 2u * (uint32_t)dimacs_lit : 2u * (uint32_t)(-dimacs_lit) + 1u;
}

static int dec(uint32_t lit) { return (lit & 1u) ? -(int)(lit >> 1) : (int)(lit >> 1); }

/* Whole content of `f` from the start, NUL-terminated. */
static char *read_all(FILE *f) {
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
    char *text = read_all(c->file);
    fclose(c->file);
    return text;
}

/* Clauses written as DIMACS literals, each ended by 0, encoded into
 * lits/start; returns the clause count. */
static size_t encode_formula(const int *f, size_t len, uint32_t *lits, size_t *start) {
    size_t n = 0, m = 0;
    start[0] = 0;
    for (size_t i = 0; i < len; i++) {
        if (f[i] == 0)
            start[++m] = n;
        else
            lits[n++] = enc(f[i]);
    }
    return m;
}

/* splitmix64 with a fixed seed. */
static uint64_t rng_state;

static uint64_t rng_next(void) {
    uint64_t z = (rng_state += 0x9e3779b97f4a7c15ull);
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
    return z ^ (z >> 31);
}

static uint32_t rng(uint32_t bound) { return (uint32_t)(rng_next() % bound); }

/* Three literals over distinct variables of 1..nvars, random signs. */
static void random_clause(uint32_t nvars, uint32_t *c) {
    uint32_t a = 1 + rng(nvars), b, d;
    do
        b = 1 + rng(nvars);
    while (b == a);
    do
        d = 1 + rng(nvars);
    while (d == a || d == b);
    c[0] = 2 * a + rng(2);
    c[1] = 2 * b + rng(2);
    c[2] = 2 * d + rng(2);
}

/* ---- forward RUP checker ---- */

/* Clause database of DIMACS literals: the formula, then every proof line in
 * order. An addition must be RUP against the live clauses; a deletion must
 * match a live clause exactly, which is stricter than drat-trim. */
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

/* One parsed line of a text proof. */
typedef struct Line {
    int deletion;
    int lits[64];
    size_t n;
} Line;

/* Parses the next line of a text proof at *p. Returns 0 at the end of the
 * text, -1 on unparsable text, 1 otherwise. */
static int next_line(const char **p, Line *line) {
    const char *q = *p;
    if (!*q)
        return 0;
    line->deletion = 0;
    line->n = 0;
    if (*q == 'd') {
        line->deletion = 1;
        q++;
    }
    for (;;) {
        char *end;
        long x = strtol(q, &end, 10);
        if (end == q || line->n == LEN(line->lits))
            return -1;
        q = end;
        if (x == 0)
            break;
        line->lits[line->n++] = (int)x;
    }
    while (*q == ' ' || *q == '\n')
        q++;
    *p = q;
    return 1;
}

/* Checks a text proof against the formula (lits/start, m clauses). Returns
 * the number of bad lines (additions that are not RUP, deletions of no live
 * clause, unparsable text); *ends_empty tells whether the last line adds the
 * empty clause. */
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
    int bad = 0, r;
    *ends_empty = 0;
    Line line;
    const char *p = text;
    while ((r = next_line(&p, &line)) > 0) {
        if (line.deletion) {
            if (!checker_delete(&ck, line.lits, line.n))
                bad++;
            *ends_empty = 0;
        } else {
            if (!checker_rup(&ck, line.lits, line.n))
                bad++;
            checker_add(&ck, line.lits, line.n);
            *ends_empty = line.n == 0;
        }
    }
    checker_free(&ck);
    return bad + (r < 0);
}

/* ---- vivification ---- */

static void test_vivification(void) {
    /* Input clauses, then the learned clauses, in arena order:
     *   C1 (1 2 3 4) core: -1 -2 propagate 5 and conflict on (1 2 -5),
     *      so (1 2) replaces it;
     *   C2 (6 7 8 9) core: -6 propagates 10, then 8, true in C2: (6 8);
     *   C3 (11 12 13 14 15) mid: -11 -12 propagate 16, then 13: (11 12 13);
     *   L (21 .. 28) local: would shrink to (21 22), but local clauses are
     *      not vivified;
     *   K (31 32 33) core: nothing to gain, stays;
     *   C5 (34 35 36) core: -34 conflicts at once, so the unit (34) replaces
     *      it, is asserted at level 0 and ends the round. */
    static const int input[] = {1,  2,   5,  0, 1,  2,  -5,  0, 6,  10, 0,  -10, 8,  0,
                                11, 12,  16, 0, 11, 13, -16, 0, 21, 22, 29, 0,   21, 22,
                                -29, 0, 34, 37, 0,  34, -37, 0};
    static const int C1[] = {1, 2, 3, 4}, C2[] = {6, 7, 8, 9}, C3[] = {11, 12, 13, 14, 15};
    static const int L[] = {21, 22, 23, 24, 25, 26, 27, 28}, K[] = {31, 32, 33}, C5[] = {34, 35, 36};
    static const int *learned[] = {C1, C2, C3, L, K, C5};
    static const size_t learned_len[] = {LEN(C1), LEN(C2), LEN(C3), LEN(L), LEN(K), LEN(C5)};
    static const uint32_t learned_lbd[] = {2, 2, 4, 8, 2, 2};
    enum { NVARS = 40 };

    /* The formula of the proof: input and learned clauses. */
    uint32_t lits[128];
    size_t start[32];
    size_t m = encode_formula(input, LEN(input), lits, start);
    Capture cap;
    capture_open(&cap);
    Solver *s = solver_new(NVARS, &cap.proof);
    for (size_t i = 0; i < m; i++)
        solver_add_clause(s, lits + start[i], start[i + 1] - start[i]);
    for (size_t j = 0; j < LEN(learned); j++) {
        uint32_t c[16];
        for (size_t k = 0; k < learned_len[j]; k++)
            c[k] = enc(learned[j][k]);
        solver_add_learnt(s, c, learned_len[j], learned_lbd[j]);
        start[m + 1] = start[m] + learned_len[j];
        memcpy(lits + start[m], c, learned_len[j] * sizeof *c);
        m++;
    }

    CHECK(solver_vivify(s, UINT64_MAX) == 0);
    const SolverStats *st = solver_stats(s);
    CHECK(st->vivify_checked == 5);
    CHECK(st->vivified == 4);
    CHECK(st->vivified_literals == 8);
    uint32_t d1[2] = {enc(1), enc(2)}, d2[2] = {enc(6), enc(8)}, d3[3] = {enc(11), enc(12), enc(13)};
    CHECK(solver_has_clause(s, d1, 2));
    CHECK(solver_has_clause(s, d2, 2));
    CHECK(solver_has_clause(s, d3, 3));
    for (size_t j = 0; j < LEN(learned); j++) {
        uint32_t c[16];
        for (size_t k = 0; k < learned_len[j]; k++)
            c[k] = enc(learned[j][k]);
        int kept = learned[j] == L || learned[j] == K;
        CHECK(solver_has_clause(s, c, learned_len[j]) == kept);
    }
    CHECK(solver_value(s, 34) == 1);
    CHECK(solver_check(s));

    /* Every clause tried once: a second round has nothing left to try. */
    CHECK(solver_vivify(s, UINT64_MAX) == 0);
    CHECK(st->vivify_checked == 5);
    CHECK(st->vivified == 4);
    CHECK(solver_check(s));
    solver_free(s);
    char *text = capture_close(&cap);

    /* Each strengthened clause is added right before its original is
     * deleted (the deletion lists the literals in their current order). */
    static const int add1[] = {1, 2}, add2[] = {6, 8}, add3[] = {11, 12, 13}, add5[] = {34};
    static const int *expect[] = {add1, C1, add2, C2, add3, C3, add5, C5};
    static const size_t expect_len[] = {LEN(add1), LEN(C1), LEN(add2), LEN(C2),
                                        LEN(add3), LEN(C3), LEN(add5), LEN(C5)};
    const char *p = text;
    Line line;
    size_t count = 0;
    int r;
    while ((r = next_line(&p, &line)) > 0) {
        if (count < LEN(expect)) {
            CHECK(line.deletion == (int)(count % 2));
            CHECK(same_set(line.lits, line.n, expect[count], expect_len[count]));
        }
        count++;
    }
    CHECK(r == 0);
    CHECK(count == LEN(expect));
    /* The additions come in the clause order of the walk. */
    CHECK(strncmp(text, "1 2 0\n", 6) == 0);

    int ends;
    CHECK(check_proof(text, NVARS, lits, start, m, &ends) == 0);
    free(text);
}

/* ---- rephasing ---- */

static void test_rephase_order(void) {
    /* (-1 2): deciding 1 propagates 2; then -3. That trail, recorded as the
     * best one, has 1 and 2 positive and 3 negative; 4 .. 6 are not on it. */
    Solver *s = solver_new(6, NULL);
    uint32_t c[2] = {enc(-1), enc(2)};
    solver_add_clause(s, c, 2);
    CHECK(!solver_decide(s, enc(1)));
    CHECK(!solver_decide(s, enc(-3)));
    solver_record_best(s);

    static const int best[7] = {0, 1, 1, -1, -1, -1, -1};
    for (int round = 0; round < 4; round++) {
        int kind = solver_rephase(s);
        if (round % 2 == 0) {
            CHECK(kind == SOLVER_REPHASE_BEST);
            for (uint32_t v = 1; v <= 6; v++)
                CHECK(solver_phase(s, v) == best[v]);
        } else {
            /* The saved phases of the trail undone by the rephasing are
             * overwritten too. */
            CHECK(kind == SOLVER_REPHASE_ORIGINAL);
            for (uint32_t v = 1; v <= 6; v++)
                CHECK(solver_phase(s, v) == -1);
        }
    }
    CHECK(solver_stats(s)->rephases == 4);
    CHECK(solver_check(s));
    solver_free(s);
}

/* ---- reading a large instance ---- */

static void test_large_read(void) {
    enum { NVARS = 200000, NCLAUSES = 800000 };
    rng_state = 0x1a2b3c4d5e6f7081ull;
    FILE *f = checked(tmpfile());
    fprintf(f, "c generated by test_inprocess\np cnf %u %u\n", (unsigned)NVARS, (unsigned)NCLAUSES);
    uint32_t first[3], last[3], c[3];
    for (uint32_t i = 0; i < NCLAUSES; i++) {
        random_clause(NVARS, c);
        fprintf(f, "%d %d %d 0\n", dec(c[0]), dec(c[1]), dec(c[2]));
        if (i == 0)
            memcpy(first, c, sizeof c);
        memcpy(last, c, sizeof c);
    }
    fflush(f);
    rewind(f);

    Cnf cnf;
    CHECK(dimacs_read(f, &cnf, NULL) == 0);
    fclose(f);
    CHECK(cnf.nvars == NVARS);
    CHECK(cnf.header_clauses == NCLAUSES);
    CHECK(cnf.read_clauses == NCLAUSES);
    CHECK(cnf.nclauses == NCLAUSES);
    CHECK(cnf.tautologies == 0 && cnf.reduced == 0);
    CHECK(!cnf.has_empty && !cnf.missing_final_zero);
    if (cnf.nclauses == NCLAUSES) {
        CHECK(cnf.start[NCLAUSES] == 3 * (size_t)NCLAUSES);
        CHECK(memcmp(cnf_clause(&cnf, 0), first, sizeof first) == 0);
        CHECK(memcmp(cnf_clause(&cnf, NCLAUSES - 1), last, sizeof last) == 0);

        /* The solver loads it with its capacity hint. */
        Solver *s = solver_new(cnf.nvars, NULL);
        solver_reserve(s, cnf.nclauses, cnf.start[cnf.nclauses]);
        for (size_t i = 0; i < cnf.nclauses; i++)
            solver_add_clause(s, cnf_clause(&cnf, i), cnf_clause_size(&cnf, i));
        CHECK(solver_check(s));
        solver_free(s);
    }
    cnf_free(&cnf);
}

/* ---- random 3-SAT with and without inprocessing ---- */

static int satisfies(const int8_t *value, const uint32_t *lits, const size_t *start, size_t m) {
    for (size_t i = 0; i < m; i++) {
        int sat = 0;
        for (size_t k = start[i]; k < start[i + 1] && !sat; k++)
            sat = value[lits[k] >> 1] == ((lits[k] & 1u) ? -1 : 1);
        if (!sat)
            return 0;
    }
    return 1;
}

/* Solves the formula with the given schedule; after SOLVER_SAT
 * value[1..nvars] is the model. Adds the run's statistics to *sum. */
static int solve(uint32_t nvars, const uint32_t *lits, const size_t *start, size_t m, const SolverTuning *t,
                 Proof *p, int8_t *value, SolverStats *sum, int *structure_ok) {
    Solver *s = solver_new(nvars, p);
    solver_set_tuning(s, t);
    for (size_t i = 0; i < m; i++)
        solver_add_clause(s, lits + start[i], start[i + 1] - start[i]);
    int result = solver_solve(s);
    if (result == SOLVER_SAT) {
        value[0] = 0;
        for (uint32_t v = 1; v <= nvars; v++)
            value[v] = (int8_t)solver_value(s, v);
    }
    const SolverStats *st = solver_stats(s);
    sum->conflicts += st->conflicts;
    sum->reductions += st->reductions;
    sum->rephases += st->rephases;
    sum->vivify_rounds += st->vivify_rounds;
    sum->vivify_checked += st->vivify_checked;
    sum->vivified += st->vivified;
    *structure_ok = solver_check(s);
    solver_free(s);
    return result;
}

static void test_random_formulas(void) {
    enum { N = 60, FORMULAS = 200, MAX_M = 262, CHECKED_PROOFS = 50 };
    rng_state = 0x5eed0060c0ffee00ull;
    /* Short schedule so that 60-variable formulas reach the reductions, the
     * vivification rounds and the stable-mode rephasings; the same schedule
     * without inprocessing is the reference. */
    SolverTuning on = {.inprocess = 1, .mode_first = 8, .reduce_first = 10, .reduce_step = 5,
                       .rephase_unit = 3, .vivify_percent = 100};
    SolverTuning off = on;
    off.inprocess = 0;

    uint32_t lits[3 * MAX_M];
    size_t start[MAX_M + 1];
    int sat = 0, unsat = 0, agree = 0, models_ok = 0, proofs_ok = 0, structures_ok = 0;
    SolverStats sum_on, sum_off;
    memset(&sum_on, 0, sizeof sum_on);
    memset(&sum_off, 0, sizeof sum_off);
    for (int f = 0; f < FORMULAS; f++) {
        /* About 4.2 to 4.4 clauses per variable: both answers occur. */
        size_t m = 250 + (size_t)(f % 13);
        for (size_t i = 0; i < m; i++) {
            start[i] = 3 * i;
            random_clause(N, lits + 3 * i);
        }
        start[m] = 3 * m;

        int8_t off_value[N + 1], on_value[N + 1];
        int ok_off, ok_on;
        int before = solve(N, lits, start, m, &off, NULL, off_value, &sum_off, &ok_off);
        Capture cap;
        capture_open(&cap);
        int after = solve(N, lits, start, m, &on, &cap.proof, on_value, &sum_on, &ok_on);
        char *text = capture_close(&cap);
        structures_ok += ok_off && ok_on;

        int ok = before != SOLVER_UNKNOWN && before == after;
        agree += ok;
        if (ok && after == SOLVER_SAT) {
            sat++;
            models_ok += satisfies(off_value, lits, start, m) && satisfies(on_value, lits, start, m);
        } else if (ok && after == SOLVER_UNSAT) {
            unsat++;
            models_ok++;
        }
        if (f < CHECKED_PROOFS) {
            int ends;
            int bad = check_proof(text, N, lits, start, m, &ends);
            proofs_ok += bad == 0 && (after != SOLVER_UNSAT || ends);
        }
        free(text);
    }
    CHECK(agree == FORMULAS);
    CHECK(models_ok == FORMULAS);
    CHECK(structures_ok == FORMULAS);
    CHECK(proofs_ok == CHECKED_PROOFS);
    CHECK(sat > 0);
    CHECK(unsat > 0);
    /* The inprocessing ran, and only where it is switched on. */
    CHECK(sum_on.reductions > 0);
    CHECK(sum_on.vivify_rounds > 0);
    CHECK(sum_on.vivify_checked > 0);
    CHECK(sum_on.vivified > 0);
    CHECK(sum_on.rephases > 0);
    CHECK(sum_off.vivify_rounds == 0 && sum_off.rephases == 0);
}

int main(void) {
    test_vivification();
    test_rephase_order();
    test_large_read();
    test_random_formulas();
    if (failures) {
        fprintf(stderr, "test_inprocess: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("test_inprocess: %d checks passed\n", checks);
    return 0;
}
