/* Unit tests for the search heuristics of vault/CONTRACT.md §3.3: restart
 * policies, clause reduction, level-0 simplification, proof determinism and
 * the proof byte limit. Self-contained: no test framework, own CHECK macro. */
#define _POSIX_C_SOURCE 200809L

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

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

static uint32_t enc(int dimacs_lit) {
    return dimacs_lit > 0 ? 2u * (uint32_t)dimacs_lit : 2u * (uint32_t)(-dimacs_lit) + 1u;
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

static FILE *temp_file(void) {
    FILE *f = tmpfile();
    if (!f) {
        perror("tmpfile");
        exit(2);
    }
    return f;
}

/* Appends the text DRAT line of a clause ("d " prefix for a deletion). */
static void append_line(char *buf, size_t cap, int deletion, const uint32_t *lits, size_t n) {
    size_t len = strlen(buf);
    if (deletion)
        len += (size_t)snprintf(buf + len, cap - len, "d ");
    for (size_t i = 0; i < n; i++)
        len += (size_t)snprintf(buf + len, cap - len, "%s%u ", (lits[i] & 1u) ? "-" : "", lits[i] >> 1);
    snprintf(buf + len, cap - len, "0\n");
}

/* Pigeon i in hole j is variable holes*i + j + 1. */
static uint32_t php_var(uint32_t holes, uint32_t i, uint32_t j) { return holes * i + j + 1; }

static Solver *pigeonhole(uint32_t pigeons, uint32_t holes, Proof *p) {
    Solver *s = solver_new(pigeons * holes, p);
    uint32_t c[64];
    for (uint32_t i = 0; i < pigeons; i++) {
        for (uint32_t j = 0; j < holes; j++)
            c[j] = 2 * php_var(holes, i, j);
        solver_add_clause(s, c, holes);
    }
    for (uint32_t j = 0; j < holes; j++)
        for (uint32_t i = 0; i < pigeons; i++)
            for (uint32_t k = i + 1; k < pigeons; k++) {
                c[0] = 2 * php_var(holes, i, j) + 1;
                c[1] = 2 * php_var(holes, k, j) + 1;
                solver_add_clause(s, c, 2);
            }
    return s;
}

static void write_pigeonhole_cnf(FILE *f, uint32_t pigeons, uint32_t holes) {
    fprintf(f, "p cnf %u %u\n", pigeons * holes, pigeons + holes * pigeons * (pigeons - 1) / 2);
    for (uint32_t i = 0; i < pigeons; i++) {
        for (uint32_t j = 0; j < holes; j++)
            fprintf(f, "%u ", php_var(holes, i, j));
        fprintf(f, "0\n");
    }
    for (uint32_t j = 0; j < holes; j++)
        for (uint32_t i = 0; i < pigeons; i++)
            for (uint32_t k = i + 1; k < pigeons; k++)
                fprintf(f, "-%u -%u 0\n", php_var(holes, i, j), php_var(holes, k, j));
}

/* Solves pigeonhole(pigeons, holes) with a proof in memory; returns the
 * answer and the proof bytes. */
static int solve_pigeonhole(uint32_t pigeons, uint32_t holes, int binary, uint64_t max_bytes, char **bytes,
                            size_t *len) {
    FILE *pf = temp_file();
    Proof p;
    proof_open_stream(&p, pf, binary, max_bytes);
    Solver *s = pigeonhole(pigeons, holes, &p);
    int result = solver_solve(s);
    CHECK(proof_close(&p) == 0);
    solver_free(s);
    *bytes = read_all(pf, len);
    fclose(pf);
    return result;
}

/* ---- restart policies ---- */

static void test_luby(void) {
    static const uint64_t expect[15] = {1, 1, 2, 1, 1, 2, 4, 1, 1, 2, 1, 1, 2, 4, 8};
    for (uint64_t i = 1; i <= 15; i++)
        CHECK(solver_luby(i) == expect[i - 1]);
}

static void test_focused_restarts(void) {
    LbdAverages a;
    lbd_averages_init(&a);
    /* No restart before two conflicts, whatever the LBD. */
    CHECK(!lbd_averages_restart(&a));
    lbd_averages_update(&a, 50);
    CHECK(!lbd_averages_restart(&a));

    /* A constant LBD keeps both corrected averages equal: never a restart. */
    lbd_averages_init(&a);
    int restarted = 0;
    for (int i = 0; i < 1000; i++) {
        lbd_averages_update(&a, 3);
        restarted |= lbd_averages_restart(&a);
    }
    CHECK(!restarted);
    CHECK(a.since_restart == 1000);

    /* One jump to 100: corrected fast is about 6.03, corrected slow about
     * 3.11, and 6.03 > 1.25 * 3.11. */
    lbd_averages_update(&a, 100);
    CHECK(lbd_averages_restart(&a));

    /* Right after a restart, one conflict is not enough; the second is. */
    a.since_restart = 0;
    lbd_averages_update(&a, 100);
    CHECK(!lbd_averages_restart(&a));
    lbd_averages_update(&a, 100);
    CHECK(lbd_averages_restart(&a));

    /* A long run of LBD 1 brings fast (about 1.01) well below slow (about 2.8). */
    a.since_restart = 0;
    for (int i = 0; i < 200; i++)
        lbd_averages_update(&a, 1);
    CHECK(!lbd_averages_restart(&a));
}

/* ---- reduction ---- */

/* Fills `c` with the positive literals of variables first .. first+n-1. */
static void positive_range(uint32_t *c, uint32_t first, uint32_t n) {
    for (uint32_t i = 0; i < n; i++)
        c[i] = 2 * (first + i);
}

static void test_reduce(void) {
    /* Learned clauses over disjoint variables:
     *   K core (LBD 2), T mid (LBD 5),
     *   G (LBD 10, 10 lits), B (9, 11), A (9, 9), C (8, 12), E (7, 9), D (7, 7),
     *   F (12, 12) = (x -y1 .. -y11), made the reason of x below.
     * Unused local candidates without F, worst first: G B A C E D; the first
     * reduction deletes G, B and A, in that order. */
    uint32_t K[3], T[5], G[10], B[11], A[9], C[12], E[9], D[7], F[12];
    uint32_t v = 1;
    positive_range(K, v, 3);
    v += 3;
    positive_range(T, v, 5);
    v += 5;
    positive_range(G, v, 10);
    v += 10;
    positive_range(B, v, 11);
    v += 11;
    positive_range(A, v, 9);
    v += 9;
    positive_range(C, v, 12);
    v += 12;
    positive_range(E, v, 9);
    v += 9;
    positive_range(D, v, 7);
    v += 7;
    uint32_t x = v;
    F[0] = 2 * x;
    for (uint32_t i = 1; i < 12; i++)
        F[i] = 2 * (x + i) + 1;
    uint32_t nvars = x + 11;

    FILE *pf = temp_file();
    Proof p;
    proof_open_stream(&p, pf, 0, 0);
    Solver *s = solver_new(nvars, &p);
    solver_add_learnt(s, K, 3, 2);
    solver_add_learnt(s, T, 5, 5);
    solver_add_learnt(s, G, 10, 10);
    solver_add_learnt(s, B, 11, 9);
    solver_add_learnt(s, A, 9, 9);
    solver_add_learnt(s, C, 12, 8);
    solver_add_learnt(s, E, 9, 7);
    solver_add_learnt(s, D, 7, 7);
    solver_add_learnt(s, F, 12, 12);

    /* y1 .. y11 true, one decision each: F propagates x. */
    int conflict = 0;
    for (uint32_t i = 1; i < 12; i++)
        conflict |= solver_decide(s, 2 * (x + i));
    CHECK(!conflict);
    CHECK(solver_value(s, x) == 1);
    CHECK(solver_check(s));

    solver_reduce(s);
    CHECK(solver_has_clause(s, K, 3));
    CHECK(solver_has_clause(s, T, 5));
    CHECK(solver_has_clause(s, F, 12));
    CHECK(solver_has_clause(s, C, 12));
    CHECK(solver_has_clause(s, E, 9));
    CHECK(solver_has_clause(s, D, 7));
    CHECK(!solver_has_clause(s, G, 10));
    CHECK(!solver_has_clause(s, B, 11));
    CHECK(!solver_has_clause(s, A, 9));
    /* F moved down the arena and is still the reason of x. */
    CHECK(solver_value(s, x) == 1);
    CHECK(solver_check(s));
    CHECK(solver_stats(s)->reduced_clauses == 3);

    /* Second reduction: candidates C, E, D (F is still a reason); half of
     * three is one, the worst: C. */
    solver_reduce(s);
    CHECK(!solver_has_clause(s, C, 12));
    CHECK(solver_has_clause(s, E, 9));
    CHECK(solver_has_clause(s, D, 7));
    CHECK(solver_has_clause(s, F, 12));
    CHECK(solver_has_clause(s, K, 3));
    CHECK(solver_has_clause(s, T, 5));
    CHECK(solver_check(s));

    /* The proof holds exactly the four deletion lines, in order. */
    CHECK(proof_close(&p) == 0);
    solver_free(s);
    char expect[1024] = "";
    append_line(expect, sizeof expect, 1, G, 10);
    append_line(expect, sizeof expect, 1, B, 11);
    append_line(expect, sizeof expect, 1, A, 9);
    append_line(expect, sizeof expect, 1, C, 12);
    size_t len;
    char *text = read_all(pf, &len);
    CHECK(strcmp(text, expect) == 0);
    free(text);
    fclose(pf);
}

/* ---- level-0 simplification ---- */

static void test_level0_simplification(void) {
    /* (1) (-1 2 3) (1 4 5) (1 6): unit 1 satisfies (1 4 5) and (1 6) and
     * shortens (-1 2 3) to (2 3). Propagating 1 leaves (-1 2 3) stored as
     * (2 3 -1), so its deletion line has that order. */
    FILE *pf = temp_file();
    Proof p;
    proof_open_stream(&p, pf, 0, 0);
    Solver *s = solver_new(6, &p);
    uint32_t u = enc(1);
    uint32_t c1[3] = {enc(-1), enc(2), enc(3)};
    uint32_t c2[3] = {enc(1), enc(4), enc(5)};
    uint32_t c3[2] = {enc(1), enc(6)};
    solver_add_clause(s, &u, 1);
    solver_add_clause(s, c1, 3);
    solver_add_clause(s, c2, 3);
    solver_add_clause(s, c3, 2);
    CHECK(solver_solve(s) == SOLVER_SAT);
    CHECK(solver_value(s, 1) == 1);
    CHECK(solver_value(s, 2) == 1 || solver_value(s, 3) == 1);
    uint32_t short_clause[2] = {enc(2), enc(3)};
    CHECK(solver_has_clause(s, short_clause, 2));
    CHECK(!solver_has_clause(s, c1, 3));
    CHECK(!solver_has_clause(s, c2, 3));
    CHECK(!solver_has_clause(s, c3, 2));
    CHECK(solver_check(s));
    CHECK(solver_stats(s)->simplifications == 1);
    CHECK(proof_close(&p) == 0);
    solver_free(s);
    size_t len;
    char *text = read_all(pf, &len);
    CHECK(strcmp(text, "d 1 4 5 0\n2 3 0\nd 2 3 -1 0\nd 1 6 0\n") == 0);
    free(text);
    fclose(pf);
}

/* ---- proofs ---- */

static int count_deletions(const char *text) {
    int n = 0;
    for (const char *line = text; *line;) {
        if (line[0] == 'd' && line[1] == ' ')
            n++;
        const char *nl = strchr(line, '\n');
        if (!nl)
            break;
        line = nl + 1;
    }
    return n;
}

static void test_pigeonhole_5_4_proof(void) {
    char *text;
    size_t len;
    CHECK(solve_pigeonhole(5, 4, 0, 0, &text, &len) == SOLVER_UNSAT);
    CHECK(count_deletions(text) > 0);
    /* The last line is the empty clause "0". */
    CHECK(len >= 2 && strcmp(text + len - 2, "0\n") == 0);
    CHECK(len == 2 || text[len - 3] == '\n');
    free(text);
}

static void test_determinism(void) {
    /* Two runs on the same formula write the same proof bytes. */
    char *a, *b;
    size_t la, lb;
    CHECK(solve_pigeonhole(5, 4, 1, 0, &a, &la) == SOLVER_UNSAT);
    CHECK(solve_pigeonhole(5, 4, 1, 0, &b, &lb) == SOLVER_UNSAT);
    CHECK(la == lb && memcmp(a, b, la) == 0);
    CHECK(la >= 2 && a[la - 2] == 'a' && a[la - 1] == 0);
    free(a);
    free(b);

    /* A longer run that goes through mode switches and reductions. */
    CHECK(solve_pigeonhole(7, 6, 0, 0, &a, &la) == SOLVER_UNSAT);
    CHECK(solve_pigeonhole(7, 6, 0, 0, &b, &lb) == SOLVER_UNSAT);
    CHECK(la == lb && memcmp(a, b, la) == 0);
    CHECK(la >= 2 && strcmp(a + la - 2, "0\n") == 0);
    free(a);
    free(b);
}

static void test_proof_limit(void) {
    /* In the library: the search gives up as soon as the proof is full. */
    char *bytes;
    size_t len;
    CHECK(solve_pigeonhole(5, 4, 1, 24, &bytes, &len) == SOLVER_UNKNOWN);
    CHECK(len <= 24);
    free(bytes);

    /* From the command line: "s UNKNOWN" and exit code 0. */
    char cnf_path[] = "/tmp/certero-test-XXXXXX";
    char proof_path[] = "/tmp/certero-proof-XXXXXX";
    int fd = mkstemp(cnf_path);
    int pfd = mkstemp(proof_path);
    CHECK(fd >= 0 && pfd >= 0);
    if (fd < 0 || pfd < 0)
        return;
    close(pfd);
    FILE *f = fdopen(fd, "w");
    if (!f) {
        perror("fdopen");
        exit(2);
    }
    write_pigeonhole_cnf(f, 5, 4);
    fclose(f);
    char cmd[256];
    snprintf(cmd, sizeof cmd, "build/certero --proof-max-bytes=24 %s %s", cnf_path, proof_path);
    FILE *out = popen(cmd, "r");
    CHECK(out != NULL);
    if (out) {
        char line[4096];
        int unknown = 0, other = 0;
        while (fgets(line, sizeof line, out)) {
            if (strcmp(line, "s UNKNOWN\n") == 0)
                unknown++;
            else if (line[0] == 's')
                other++;
        }
        int status = pclose(out);
        CHECK(unknown == 1 && other == 0);
        CHECK(status != -1 && WIFEXITED(status) && WEXITSTATUS(status) == 0);
    }
    unlink(cnf_path);
    unlink(proof_path);
}

int main(void) {
    test_luby();
    test_focused_restarts();
    test_reduce();
    test_level0_simplification();
    test_pigeonhole_5_4_proof();
    test_determinism();
    test_proof_limit();
    if (failures) {
        fprintf(stderr, "test_search: %d of %d checks failed\n", failures, checks);
        return 1;
    }
    printf("test_search: %d checks passed\n", checks);
    return 0;
}
