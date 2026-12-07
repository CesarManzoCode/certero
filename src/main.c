/* Command line, answer and exit codes (vault/CONTRACT.md §2). */
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dimacs.h"
#include "model.h"
#include "proof.h"
#include "simplify.h"
#include "solver.h"
#include "util.h"

#ifndef CERTERO_VERSION
#define CERTERO_VERSION "unknown"
#endif

#define EXIT_ERROR 1

typedef struct Options {
    const char *input;
    const char *proof_path;
    int proof_binary;
    uint64_t proof_max_bytes; /* 0: no limit */
    double time_limit;        /* 0: no limit */
    int preprocess;           /* subsumption and variable elimination before the search */
} Options;

static Proof proof;

/* Out-of-memory path: the proof is closed before "s UNKNOWN" is printed. */
static void close_proof_on_oom(void) {
    set_oom_handler(NULL);
    proof_close(&proof);
}

static void usage(FILE *out) {
    fputs("usage: certero [options] INPUT [PROOF]\n"
          "  --proof-format=binary|text  DRAT proof format (default binary)\n"
          "  --proof-max-bytes=N         answer UNKNOWN before the proof passes N bytes\n"
          "  --time-limit=S              answer UNKNOWN after S wall-clock seconds\n"
          "  --no-preprocess             disable preprocessing\n"
          "  --version                   print the version\n",
          out);
}

static int usage_error(const char *msg, const char *arg) {
    fprintf(stderr, "certero: %s%s%s\n", msg, arg ? ": " : "", arg ? arg : "");
    usage(stderr);
    return EXIT_ERROR;
}

static int starts_with(const char *s, const char *prefix, const char **rest) {
    size_t n = strlen(prefix);
    if (strncmp(s, prefix, n) != 0)
        return 0;
    *rest = s + n;
    return 1;
}

/* Returns -1 to go on, otherwise the exit code. */
static int parse_args(int argc, char **argv, Options *o) {
    memset(o, 0, sizeof *o);
    o->proof_binary = 1;
    o->preprocess = 1;
    int positional = 0;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i], *val = NULL;
        if (strcmp(a, "--version") == 0) {
            printf("certero %s\n", CERTERO_VERSION);
            return 0;
        } else if (strcmp(a, "--help") == 0 || strcmp(a, "-h") == 0) {
            usage(stdout);
            return 0;
        } else if (strcmp(a, "--no-preprocess") == 0) {
            o->preprocess = 0;
        } else if (starts_with(a, "--proof-format=", &val)) {
            if (strcmp(val, "binary") == 0)
                o->proof_binary = 1;
            else if (strcmp(val, "text") == 0)
                o->proof_binary = 0;
            else
                return usage_error("unknown proof format", val);
        } else if (starts_with(a, "--proof-max-bytes=", &val)) {
            char *end;
            errno = 0;
            unsigned long long n = strtoull(val, &end, 10);
            if (*val < '0' || *val > '9' || *end != '\0' || errno != 0 || n == 0)
                return usage_error("--proof-max-bytes needs a positive integer", val);
            o->proof_max_bytes = (uint64_t)n;
        } else if (starts_with(a, "--time-limit=", &val)) {
            char *end;
            errno = 0;
            double t = strtod(val, &end);
            if (end == val || *end != '\0' || errno != 0 || !isfinite(t) || t <= 0)
                return usage_error("--time-limit needs a positive number of seconds", val);
            o->time_limit = t;
        } else if (a[0] == '-' && a[1] != '\0') {
            return usage_error("unknown option", a);
        } else if (positional == 0) {
            o->input = a;
            positional++;
        } else if (positional == 1) {
            o->proof_path = a;
            positional++;
        } else {
            return usage_error("too many arguments", a);
        }
    }
    if (!o->input)
        return usage_error("missing INPUT", NULL);
    return -1;
}

int main(int argc, char **argv) {
    double start = wall_seconds();
    Options opt;
    int rc = parse_args(argc, argv, &opt);
    if (rc >= 0)
        return rc;

    printf("c certero %s\n", CERTERO_VERSION);
    proof_init_none(&proof);
    set_oom_handler(close_proof_on_oom);

    FILE *in = fopen(opt.input, "rb");
    if (!in) {
        printf("c error: cannot open input '%s': %s\n", opt.input, strerror(errno));
        return EXIT_ERROR;
    }
    if (opt.proof_path && proof_open(&proof, opt.proof_path, opt.proof_binary, opt.proof_max_bytes) != 0) {
        printf("c error: cannot open proof '%s': %s\n", opt.proof_path, strerror(errno));
        fclose(in);
        return EXIT_ERROR;
    }

    Cnf cnf;
    if (dimacs_read(in, &cnf, &proof) != 0) {
        printf("c error: %s: %s\ns UNKNOWN\n", opt.input, cnf.error);
        fclose(in);
        cnf_free(&cnf);
        proof_close(&proof);
        return EXIT_ERROR;
    }
    fclose(in);
    if (cnf.read_clauses != cnf.header_clauses)
        printf("c warning: header declares %llu clauses, read %llu\n", (unsigned long long)cnf.header_clauses,
               (unsigned long long)cnf.read_clauses);
    if (cnf.missing_final_zero)
        printf("c warning: last clause has no terminating 0\n");
    printf("c variables %u, clauses %zu (dropped %llu tautologies, reduced %llu)\n", cnf.nvars, cnf.nclauses,
           (unsigned long long)cnf.tautologies, (unsigned long long)cnf.reduced);

    /* An empty clause read from the input makes the answer UNSAT, but it is
     * kept out of the search: some files (SATLIB's pret*.cnf) carry it beyond
     * the clause count of their header, where drat-trim, which reads exactly
     * that many clauses, does not see it. The rest of the formula is solved
     * and its refutation is the proof; only if the rest is satisfiable does
     * the proof end with the input's empty clause itself. */
    int input_has_empty = cnf.has_empty;
    if (input_has_empty)
        printf("c input contains the empty clause\n");

    /* With preprocessing the search gets the simplified formula and the
     * variables it eliminated; the reconstruction stack completes the model. */
    uint32_t nvars = cnf.nvars;
    Extension ext;
    extension_init(&ext);
    Solver *s = NULL;
    int result = SOLVER_UNKNOWN;
    if (opt.preprocess) {
        Simplifier *sp = simplify_new(nvars, &proof);
        simplify_reserve(sp, cnf.nclauses, cnf.start[cnf.nclauses]);
        for (size_t i = 0; i < cnf.nclauses; i++)
            if (cnf_clause_size(&cnf, i) > 0)
                simplify_add_clause(sp, cnf_clause(&cnf, i), cnf_clause_size(&cnf, i));
        cnf_free(&cnf);
        simplify_set_time_limit(sp, start, opt.time_limit);
        int status = simplify_run(sp);
        const SimplifyStats *ps = simplify_stats(sp);
        printf("c preprocessing: %llu subsumed, %llu strengthened, %llu variables eliminated "
               "(%llu clauses replaced by %llu resolvents), %llu phases cut by their budget%s\n",
               (unsigned long long)ps->subsumed, (unsigned long long)ps->strengthened,
               (unsigned long long)ps->eliminated_vars, (unsigned long long)ps->eliminated_clauses,
               (unsigned long long)ps->resolvents, (unsigned long long)ps->phase_limits,
               ps->step_limit ? ", step limit reached" : "");
        if (status == SIMPLIFY_DONE) {
            s = solver_new(nvars, &proof);
            size_t live = 0, live_lits = 0;
            for (size_t i = 0; i < simplify_slots(sp); i++) {
                size_t n;
                if (simplify_clause(sp, i, &n)) {
                    live++;
                    live_lits += n;
                }
            }
            solver_reserve(s, live, live_lits);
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
        s = solver_new(nvars, &proof);
        solver_reserve(s, cnf.nclauses, cnf.start[cnf.nclauses]);
        for (size_t i = 0; i < cnf.nclauses; i++)
            if (cnf_clause_size(&cnf, i) > 0)
                solver_add_clause(s, cnf_clause(&cnf, i), cnf_clause_size(&cnf, i));
        cnf_free(&cnf);
    }

    if (s) {
        solver_set_time_limit(s, start, opt.time_limit);
        result = solver_solve(s);
    }
    if (input_has_empty && result == SOLVER_SAT) {
        proof_add(&proof, NULL, 0);
        result = proof_failed(&proof) ? SOLVER_UNKNOWN : SOLVER_UNSAT;
    }
    int proof_full = proof.full;
    if (proof_close(&proof) != 0) {
        printf("c error: writing the proof failed\n");
        if (result == SOLVER_UNSAT)
            result = SOLVER_UNKNOWN;
    }
    if (proof_full)
        printf("c proof would pass %llu bytes\n", (unsigned long long)opt.proof_max_bytes);

    if (s) {
        const SolverStats *st = solver_stats(s);
        printf("c conflicts %llu, decisions %llu, propagations %llu, restarts %llu\n",
               (unsigned long long)st->conflicts, (unsigned long long)st->decisions,
               (unsigned long long)st->propagations, (unsigned long long)st->restarts);
        printf("c learned %llu clauses, %llu literals, %llu removed by minimization\n",
               (unsigned long long)st->learned, (unsigned long long)st->learned_literals,
               (unsigned long long)st->minimized_literals);
        printf("c mode switches %llu, reductions %llu deleting %llu clauses\n",
               (unsigned long long)st->mode_switches, (unsigned long long)st->reductions,
               (unsigned long long)st->reduced_clauses);
        printf("c level-0 simplifications %llu: %llu satisfied clauses deleted, %llu shortened\n",
               (unsigned long long)st->simplifications, (unsigned long long)st->satisfied_clauses,
               (unsigned long long)st->shortened_clauses);
        printf("c vivification %llu rounds: %llu clauses tried, %llu strengthened, %llu literals removed, "
               "%llu propagations\n",
               (unsigned long long)st->vivify_rounds, (unsigned long long)st->vivify_checked,
               (unsigned long long)st->vivified, (unsigned long long)st->vivified_literals,
               (unsigned long long)st->vivify_propagations);
        printf("c rephasings %llu\n", (unsigned long long)st->rephases);
    }
    printf("c time %.3f s\n", wall_seconds() - start);

    if (result == SOLVER_SAT) {
        int8_t *value = xmalloc(((size_t)nvars + 1) * sizeof *value);
        value[0] = 0;
        for (uint32_t v = 1; v <= nvars; v++)
            value[v] = (int8_t)solver_value(s, v);
        model_extend(&ext, value);
        fputs("s SATISFIABLE\n", stdout);
        model_print(stdout, value, nvars);
        free(value);
    } else if (result == SOLVER_UNSAT) {
        fputs("s UNSATISFIABLE\n", stdout);
    } else {
        fputs("s UNKNOWN\n", stdout);
    }
    solver_free(s);
    extension_free(&ext);
    fflush(stdout);
    return result;
}
