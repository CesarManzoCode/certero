/* Unit tests for the DIMACS reader, the DRAT writer, the 'v' lines and the
 * CDCL search. Self-contained: no test framework, own CHECK macro. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dimacs.h"
#include "model.h"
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

/* ---- helpers ---- */

static FILE *file_with(const char *text) {
    FILE *f = tmpfile();
    if (!f) {
        perror("tmpfile");
        exit(2);
    }
    fputs(text, f);
    rewind(f);
    return f;
}

/* Whole content of `f` from the start, NUL-terminated. */
static char *read_all(FILE *f, size_t *len) {
    fflush(f);
    rewind(f);
    size_t cap = 1024, n = 0;
    char *buf = malloc(cap);
    if (!buf)
        exit(2);
    size_t got;
    while ((got = fread(buf + n, 1, cap - n - 1, f)) > 0) {
        n += got;
        if (cap - n - 1 == 0) {
            cap *= 2;
            buf = realloc(buf, cap);
            if (!buf)
                exit(2);
        }
    }
    buf[n] = '\0';
    *len = n;
    return buf;
}

static uint32_t enc(int dimacs_lit) {
    return dimacs_lit > 0 ? 2u * (uint32_t)dimacs_lit : 2u * (uint32_t)(-dimacs_lit) + 1u;
}

static int parse(const char *text, Cnf *cnf) {
    FILE *f = file_with(text);
    int rc = dimacs_read(f, cnf, NULL);
    fclose(f);
    return rc;
}

static int clause_is(const Cnf *cnf, size_t i, const int *lits, size_t n) {
    if (i >= cnf->nclauses || cnf_clause_size(cnf, i) != n)
        return 0;
    const uint32_t *c = cnf_clause(cnf, i);
    for (size_t k = 0; k < n; k++)
        if (c[k] != enc(lits[k]))
            return 0;
    return 1;
}

/* ---- DIMACS ---- */

static void test_dimacs_header_counts(void) {
    Cnf cnf;
    /* Header declares fewer clauses than the file has: everything is kept. */
    CHECK(parse("p cnf 3 1\n1 2 0\n-1 3 0\n", &cnf) == 0);
    CHECK(cnf.nvars == 3);
    CHECK(cnf.header_clauses == 1);
    CHECK(cnf.read_clauses == 2);
    CHECK(cnf.nclauses == 2);
    CHECK(clause_is(&cnf, 0, (int[]){1, 2}, 2));
    CHECK(clause_is(&cnf, 1, (int[]){-1, 3}, 2));
    cnf_free(&cnf);

    /* Header declares more clauses than the file has. */
    CHECK(parse("p cnf 3 5\n1 -2 0\n", &cnf) == 0);
    CHECK(cnf.header_clauses == 5);
    CHECK(cnf.read_clauses == 1);
    CHECK(cnf.nclauses == 1);
    CHECK(clause_is(&cnf, 0, (int[]){1, -2}, 2));
    cnf_free(&cnf);
}

static void test_dimacs_empty_clause(void) {
    Cnf cnf;
    CHECK(parse("p cnf 2 2\n1 2 0\n0\n", &cnf) == 0);
    CHECK(cnf.nclauses == 2);
    CHECK(cnf.has_empty);
    CHECK(cnf_clause_size(&cnf, 1) == 0);
    cnf_free(&cnf);

    CHECK(parse("p cnf 2 1\n1 2 0\n", &cnf) == 0);
    CHECK(!cnf.has_empty);
    cnf_free(&cnf);
}

static void test_dimacs_missing_final_zero(void) {
    Cnf cnf;
    CHECK(parse("p cnf 3 2\n1 2 0\n-3 1", &cnf) == 0);
    CHECK(cnf.missing_final_zero);
    CHECK(cnf.nclauses == 2);
    CHECK(clause_is(&cnf, 1, (int[]){-3, 1}, 2));
    cnf_free(&cnf);

    /* Same, with a trailing newline and a clause split across lines. */
    CHECK(parse("p cnf 3 2\n1 2 0\n-3\n2\n", &cnf) == 0);
    CHECK(cnf.missing_final_zero);
    CHECK(clause_is(&cnf, 1, (int[]){-3, 2}, 2));
    cnf_free(&cnf);

    CHECK(parse("p cnf 3 1\n1 2 0\n", &cnf) == 0);
    CHECK(!cnf.missing_final_zero);
    cnf_free(&cnf);
}

static void test_dimacs_errors(void) {
    Cnf cnf;
    /* Variable above the header. */
    CHECK(parse("p cnf 2 1\n1 3 0\n", &cnf) != 0);
    CHECK(strstr(cnf.error, "exceeds") != NULL);
    cnf_free(&cnf);
    CHECK(parse("p cnf 2 1\n-3 0\n", &cnf) != 0);
    cnf_free(&cnf);
    CHECK(parse("p cnf 2 1\n1 99999999999 0\n", &cnf) != 0);
    cnf_free(&cnf);
    /* Clause before the header, missing header, junk. */
    CHECK(parse("1 2 0\np cnf 2 1\n", &cnf) != 0);
    cnf_free(&cnf);
    CHECK(parse("c only a comment\n", &cnf) != 0);
    cnf_free(&cnf);
    CHECK(parse("p cnf 2 1\n1 x 0\n", &cnf) != 0);
    cnf_free(&cnf);
    CHECK(parse("p cnf 2 1\n1 2- 0\n", &cnf) != 0);
    cnf_free(&cnf);
}

static void test_dimacs_comments(void) {
    Cnf cnf;
    CHECK(parse("c first\nc second line\np cnf 3 2\nc between\n1 -2 0\n  c indented\n2 3 0\nc last", &cnf) == 0);
    CHECK(cnf.nclauses == 2);
    CHECK(clause_is(&cnf, 0, (int[]){1, -2}, 2));
    CHECK(clause_is(&cnf, 1, (int[]){2, 3}, 2));
    CHECK(!cnf.missing_final_zero);
    cnf_free(&cnf);

    /* Tokens split by any whitespace, several clauses on one line, CRLF. */
    CHECK(parse("p cnf 4 3\r\n1\t2 0 -3\r\n 4 0 0\r\n", &cnf) == 0);
    CHECK(cnf.nclauses == 3);
    CHECK(clause_is(&cnf, 0, (int[]){1, 2}, 2));
    CHECK(clause_is(&cnf, 1, (int[]){-3, 4}, 2));
    CHECK(cnf_clause_size(&cnf, 2) == 0);
    cnf_free(&cnf);
}

static void test_dimacs_duplicates_in_proof(void) {
    FILE *pf = tmpfile();
    Proof p;
    proof_open_stream(&p, pf, 0, 0);
    FILE *in = file_with("p cnf 2 3\n1 1 2 0\n1 -1 0\n-2 0\n");
    Cnf cnf;
    CHECK(dimacs_read(in, &cnf, &p) == 0);
    fclose(in);
    CHECK(cnf.read_clauses == 3);
    CHECK(cnf.nclauses == 2);
    CHECK(cnf.tautologies == 1);
    CHECK(cnf.reduced == 1);
    CHECK(clause_is(&cnf, 0, (int[]){1, 2}, 2));
    CHECK(clause_is(&cnf, 1, (int[]){-2}, 1));
    cnf_free(&cnf);
    CHECK(proof_close(&p) == 0);
    size_t len;
    char *text = read_all(pf, &len);
    CHECK(strcmp(text, "1 2 0\nd 1 1 2 0\nd 1 -1 0\n") == 0);
    free(text);
    fclose(pf);
}

/* ---- DRAT ---- */

static void test_binary_encoding(void) {
    unsigned char b[8];
    CHECK(proof_encode_lit(enc(1), b) == 1 && b[0] == 0x02);
    CHECK(proof_encode_lit(enc(-1), b) == 1 && b[0] == 0x03);
    CHECK(proof_encode_lit(enc(64), b) == 2 && b[0] == 0x80 && b[1] == 0x01);
    CHECK(proof_encode_lit(enc(-63), b) == 1 && b[0] == 0x7f);
    CHECK(proof_encode_lit(enc(8192), b) == 3 && b[0] == 0x80 && b[1] == 0x80 && b[2] == 0x01);

    /* Whole lines: 'a'/'d', literals, terminating 0 byte. */
    FILE *pf = tmpfile();
    Proof p;
    proof_open_stream(&p, pf, 1, 0);
    uint32_t c[2] = {enc(1), enc(-64)};
    proof_add(&p, c, 2);
    proof_delete(&p, c, 1);
    proof_add(&p, NULL, 0);
    CHECK(p.bytes == 5 + 3 + 2);
    CHECK(proof_close(&p) == 0);
    size_t len;
    char *bytes = read_all(pf, &len);
    static const unsigned char expect[] = {'a', 0x02, 0x81, 0x01, 0x00, 'd', 0x02, 0x00, 'a', 0x00};
    CHECK(len == sizeof expect && memcmp(bytes, expect, sizeof expect) == 0);
    free(bytes);
    fclose(pf);
}

static void test_text_proof_and_limit(void) {
    FILE *pf = tmpfile();
    Proof p;
    proof_open_stream(&p, pf, 0, 12);
    uint32_t c[2] = {enc(-12), enc(3)};
    proof_add(&p, c, 2);    /* "-12 3 0\n": 8 bytes */
    CHECK(!proof_failed(&p));
    proof_delete(&p, c, 1); /* "d -12 0\n": 8 more bytes, over the limit */
    CHECK(proof_failed(&p));
    CHECK(p.bytes == 8);
    CHECK(proof_close(&p) == 0);
    size_t len;
    char *text = read_all(pf, &len);
    CHECK(strcmp(text, "-12 3 0\n") == 0);
    free(text);
    fclose(pf);
}

/* ---- 'v' lines ---- */

static void check_model_lines(uint32_t nvars) {
    int8_t *value = malloc((size_t)nvars + 1);
    if (!value)
        exit(2);
    for (uint32_t v = 1; v <= nvars; v++)
        value[v] = (v % 3 == 0) ? 1 : -1;
    FILE *f = tmpfile();
    model_print(f, value, nvars);
    size_t len;
    char *text = read_all(f, &len);
    fclose(f);

    CHECK(len > 0 && text[len - 1] == '\n');
    /* Checked before the scan below, which overwrites each '\n' with '\0'. */
    CHECK(len >= 3 && memcmp(text + len - 3, " 0\n", 3) == 0);
    uint32_t next = 1;
    int saw_zero = 0, lines = 0, bad_line = 0, bad_token = 0, after_zero = 0;
    char *line = text;
    while (*line) {
        char *nl = strchr(line, '\n');
        if (!nl)
            break;
        lines++;
        size_t n = (size_t)(nl - line) + 1;
        if (n > MODEL_LINE_MAX || n < 3 || line[0] != 'v' || line[1] != ' ')
            bad_line = 1;
        *nl = '\0';
        char *tok = line + 1, *end;
        for (;;) {
            while (*tok == ' ')
                tok++;
            if (!*tok)
                break;
            long x = strtol(tok, &end, 10);
            if (end == tok) {
                bad_token = 1;
                break;
            }
            tok = end;
            if (saw_zero) {
                after_zero = 1;
            } else if (x == 0) {
                saw_zero = 1;
            } else {
                long expect = value[next] > 0 ? (long)next : -(long)next;
                if (x != expect)
                    bad_token = 1;
                next++;
            }
        }
        line = nl + 1;
    }
    CHECK(lines >= 1);
    CHECK(!bad_line);
    CHECK(!bad_token);
    CHECK(saw_zero);
    CHECK(!after_zero);
    CHECK(next == nvars + 1);
    free(text);
    free(value);
}

static void test_model_lines(void) {
    check_model_lines(0);
    check_model_lines(1);
    check_model_lines(1000);
    check_model_lines(20000);
    check_model_lines(123457);
}

/* ---- solver ---- */

static uint64_t rng_state = 0x2545f4914f6cdd1dull;

static uint32_t rng(uint32_t bound) {
    rng_state = rng_state * 6364136223846793005ull + 1442695040888963407ull;
    return (uint32_t)((rng_state >> 33) % bound);
}

static int model_satisfies(const Solver *s, const uint32_t *clauses, const size_t *start, size_t m) {
    for (size_t i = 0; i < m; i++) {
        int sat = 0;
        for (size_t k = start[i]; k < start[i + 1]; k++) {
            uint32_t l = clauses[k];
            int val = solver_value(s, l >> 1);
            if ((val > 0) == !(l & 1u))
                sat = 1;
        }
        if (!sat)
            return 0;
    }
    return 1;
}

static void test_solver_small_sat(void) {
    /* (1 2) (-1 2) (-2 3) (-3 -1 4) (-4 -2 5) (-5 -3 1) */
    static const int cls[][4] = {{1, 2, 0, 0}, {-1, 2, 0, 0}, {-2, 3, 0, 0}, {-3, -1, 4, 0}, {-4, -2, 5, 0}, {-5, -3, 1, 0}};
    uint32_t lits[32];
    size_t start[8], n = 0, m = 0;
    Solver *s = solver_new(5, NULL);
    for (size_t i = 0; i < sizeof cls / sizeof cls[0]; i++) {
        start[m++] = n;
        size_t k0 = n;
        for (size_t k = 0; k < 4 && cls[i][k] != 0; k++)
            lits[n++] = enc(cls[i][k]);
        solver_add_clause(s, lits + k0, n - k0);
    }
    start[m] = n;
    CHECK(solver_solve(s) == SOLVER_SAT);
    CHECK(model_satisfies(s, lits, start, m));
    solver_free(s);
}

static void test_solver_random_sat(void) {
    /* Planted 3-SAT near the threshold: satisfiable by construction. */
    enum { N = 120, M = 500 };
    int8_t planted[N + 1];
    for (uint32_t v = 1; v <= N; v++)
        planted[v] = rng(2) ? 1 : -1;
    uint32_t *lits = malloc(3 * M * sizeof *lits);
    size_t *start = malloc((M + 1) * sizeof *start);
    if (!lits || !start)
        exit(2);
    FILE *pf = tmpfile();
    Proof p;
    proof_open_stream(&p, pf, 1, 0);
    Solver *s = solver_new(N, &p);
    for (size_t i = 0; i < M; i++) {
        uint32_t *c = lits + 3 * i;
        start[i] = 3 * i;
        uint32_t a = 1 + rng(N), b, d;
        do
            b = 1 + rng(N);
        while (b == a);
        do
            d = 1 + rng(N);
        while (d == a || d == b);
        c[0] = 2 * a + rng(2);
        c[1] = 2 * b + rng(2);
        c[2] = 2 * d + rng(2);
        int sat = 0;
        for (int k = 0; k < 3; k++)
            if ((planted[c[k] >> 1] > 0) == !(c[k] & 1u))
                sat = 1;
        if (!sat)
            c[rng(3)] ^= 1u;
        solver_add_clause(s, c, 3);
    }
    start[M] = 3 * M;
    CHECK(solver_solve(s) == SOLVER_SAT);
    CHECK(model_satisfies(s, lits, start, M));
    CHECK(proof_close(&p) == 0);
    solver_free(s);
    fclose(pf);
    free(lits);
    free(start);
}

/* Pigeon i in hole j is variable 3*i + j + 1 (i < 4, j < 3). */
static Solver *pigeonhole_4_3(Proof *p) {
    Solver *s = solver_new(12, p);
    for (uint32_t i = 0; i < 4; i++) {
        uint32_t c[3];
        for (uint32_t j = 0; j < 3; j++)
            c[j] = 2 * (3 * i + j + 1);
        solver_add_clause(s, c, 3);
    }
    for (uint32_t j = 0; j < 3; j++)
        for (uint32_t i = 0; i < 4; i++)
            for (uint32_t k = i + 1; k < 4; k++) {
                uint32_t c[2] = {2 * (3 * i + j + 1) + 1, 2 * (3 * k + j + 1) + 1};
                solver_add_clause(s, c, 2);
            }
    return s;
}

static void test_solver_pigeonhole(void) {
    /* Text proof: the last line is the empty clause "0". */
    FILE *pf = tmpfile();
    Proof p;
    proof_open_stream(&p, pf, 0, 0);
    Solver *s = pigeonhole_4_3(&p);
    CHECK(solver_solve(s) == SOLVER_UNSAT);
    CHECK(solver_stats(s)->conflicts > 0);
    CHECK(proof_close(&p) == 0);
    solver_free(s);
    size_t len;
    char *text = read_all(pf, &len);
    CHECK(len >= 2 && strcmp(text + len - 2, "0\n") == 0);
    CHECK(len == 2 || (len >= 3 && text[len - 3] == '\n'));
    /* Every line is an addition or a deletion ending in " 0", or the empty
     * clause. Deletions come from the level-0 simplification. */
    int bad = 0;
    for (char *line = text; *line;) {
        char *nl = strchr(line, '\n');
        if (!nl) {
            bad = 1;
            break;
        }
        size_t n = (size_t)(nl - line);
        if (line[0] == 'd' && (n < 5 || line[1] != ' '))
            bad = 1;
        if (!(n == 1 || (n >= 3 && line[n - 2] == ' ' && line[n - 1] == '0')))
            bad = 1;
        line = nl + 1;
    }
    CHECK(!bad);
    free(text);
    fclose(pf);

    /* Binary proof: ends with 'a' and the 0 byte. */
    pf = tmpfile();
    proof_open_stream(&p, pf, 1, 0);
    s = pigeonhole_4_3(&p);
    CHECK(solver_solve(s) == SOLVER_UNSAT);
    CHECK(proof_close(&p) == 0);
    solver_free(s);
    char *bytes = read_all(pf, &len);
    CHECK(len >= 2 && bytes[len - 2] == 'a' && bytes[len - 1] == 0);
    free(bytes);
    fclose(pf);
}

static void test_solver_trivial(void) {
    /* Empty input clause. */
    FILE *pf = tmpfile();
    Proof p;
    proof_open_stream(&p, pf, 0, 0);
    Solver *s = solver_new(1, &p);
    solver_add_clause(s, NULL, 0);
    CHECK(solver_solve(s) == SOLVER_UNSAT);
    CHECK(proof_close(&p) == 0);
    solver_free(s);
    size_t len;
    char *text = read_all(pf, &len);
    CHECK(strcmp(text, "0\n") == 0);
    free(text);
    fclose(pf);

    /* Contradictory units. */
    uint32_t a = enc(1), b = enc(-1);
    s = solver_new(1, NULL);
    solver_add_clause(s, &a, 1);
    solver_add_clause(s, &b, 1);
    CHECK(solver_solve(s) == SOLVER_UNSAT);
    solver_free(s);

    /* No clauses: SAT, every variable false (initial phase negative). */
    s = solver_new(3, NULL);
    CHECK(solver_solve(s) == SOLVER_SAT);
    CHECK(solver_value(s, 1) == -1 && solver_value(s, 2) == -1 && solver_value(s, 3) == -1);
    solver_free(s);
}

int main(void) {
    test_dimacs_header_counts();
    test_dimacs_empty_clause();
    test_dimacs_missing_final_zero();
    test_dimacs_errors();
    test_dimacs_comments();
    test_dimacs_duplicates_in_proof();
    test_binary_encoding();
    test_text_proof_and_limit();
    test_model_lines();
    test_solver_small_sat();
    test_solver_random_sat();
    test_solver_pigeonhole();
    test_solver_trivial();
    if (failures) {
        fprintf(stderr, "test_core: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("test_core: %d checks passed\n", checks);
    return 0;
}
