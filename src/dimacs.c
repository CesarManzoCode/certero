#include "dimacs.h"

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#include "util.h"

/* Input is read in blocks of 1 MiB. */
#define READ_CHUNK (1u << 20)

/* The header reserves room for at most this many clauses (and three
 * literals per clause) up front; a wrong or huge header costs no more than
 * that, and the arrays still grow geometrically past it. */
#define RESERVE_MAX_CLAUSES ((uint64_t)1 << 24)
#define RESERVE_LITS_PER_CLAUSE 3u

typedef struct Reader {
    FILE *file;
    unsigned char *buf;
    size_t pos, len;
    int eof;
    uint64_t line; /* 1-based line of the next unread byte */
} Reader;

static int reader_fill(Reader *r) {
    if (r->eof)
        return 0;
    r->len = fread(r->buf, 1, READ_CHUNK, r->file);
    r->pos = 0;
    if (r->len == 0) {
        r->eof = 1;
        return 0;
    }
    return 1;
}

static inline int peek(Reader *r) {
    if (r->pos == r->len && !reader_fill(r))
        return EOF;
    return r->buf[r->pos];
}

static inline void advance(Reader *r) {
    if (r->buf[r->pos] == '\n')
        r->line++;
    r->pos++;
}

static inline int is_blank(int c) { return c == ' ' || c == '\t' || c == '\r' || c == '\v' || c == '\f'; }
static inline int is_digit(int c) { return c >= '0' && c <= '9'; }
static inline int ends_token(int c) { return c == EOF || c == '\n' || is_blank(c); }

typedef struct Parser {
    Reader rd;
    Cnf *cnf;
    Proof *proof;
    size_t start_cap, lits_cap, nlits;
    uint32_t *raw; /* literals of the clause being read, as written */
    size_t raw_size, raw_cap;
    unsigned char *mark; /* by literal */
} Parser;

static int fail(Parser *ps, const char *fmt, ...) {
    int n = snprintf(ps->cnf->error, sizeof ps->cnf->error, "line %llu: ", (unsigned long long)ps->rd.line);
    if (n < 0 || (size_t)n >= sizeof ps->cnf->error)
        return -1;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(ps->cnf->error + n, sizeof ps->cnf->error - (size_t)n, fmt, ap);
    va_end(ap);
    return -1;
}

static void finish_clause(Parser *ps) {
    Cnf *cnf = ps->cnf;
    size_t n = ps->raw_size;
    cnf->lits = xgrow(cnf->lits, &ps->lits_cap, ps->nlits + n, sizeof *cnf->lits);
    uint32_t *out = cnf->lits + ps->nlits;
    size_t k = 0;
    int tautology = 0, repeated = 0;
    for (size_t i = 0; i < n; i++) {
        uint32_t l = ps->raw[i];
        if (ps->mark[l]) {
            repeated = 1;
            continue;
        }
        if (ps->mark[l ^ 1u]) {
            tautology = 1;
            break;
        }
        ps->mark[l] = 1;
        out[k++] = l;
    }
    for (size_t i = 0; i < n; i++)
        ps->mark[ps->raw[i]] = 0;
    cnf->read_clauses++;
    ps->raw_size = 0;
    if (tautology) {
        cnf->tautologies++;
        proof_delete(ps->proof, ps->raw, n);
        return;
    }
    if (repeated) {
        cnf->reduced++;
        proof_add(ps->proof, out, k);
        proof_delete(ps->proof, ps->raw, n);
    }
    ps->nlits += k;
    if (k == 0)
        cnf->has_empty = 1;
    cnf->nclauses++;
    cnf->start = xgrow(cnf->start, &ps->start_cap, cnf->nclauses + 1, sizeof *cnf->start);
    cnf->start[cnf->nclauses] = ps->nlits;
}

static void skip_line_blanks(Reader *r) {
    int c;
    while ((c = peek(r)) == ' ' || c == '\t')
        advance(r);
}

/* Unsigned decimal on the header line; saturates at UINT64_MAX. */
static int read_header_number(Parser *ps, uint64_t *out) {
    Reader *r = &ps->rd;
    skip_line_blanks(r);
    if (!is_digit(peek(r)))
        return fail(ps, "malformed 'p cnf' header");
    uint64_t x = 0;
    int c;
    while (is_digit(c = peek(r))) {
        uint64_t d = (uint64_t)(c - '0');
        x = x > (UINT64_MAX - d) / 10 ? UINT64_MAX : x * 10 + d;
        advance(r);
    }
    if (!ends_token(c))
        return fail(ps, "malformed 'p cnf' header");
    *out = x;
    return 0;
}

static int read_header(Parser *ps) {
    Reader *r = &ps->rd;
    advance(r); /* 'p' */
    int c = peek(r);
    if (c != ' ' && c != '\t')
        return fail(ps, "malformed 'p cnf' header");
    skip_line_blanks(r);
    static const char word[] = "cnf";
    for (const char *w = word; *w; w++) {
        if (peek(r) != *w)
            return fail(ps, "malformed 'p cnf' header");
        advance(r);
    }
    uint64_t v, cl;
    if (read_header_number(ps, &v) || read_header_number(ps, &cl))
        return -1;
    while (is_blank(c = peek(r)))
        advance(r);
    if (c != '\n' && c != EOF)
        return fail(ps, "malformed 'p cnf' header");
    if (v > DIMACS_MAX_VARS)
        return fail(ps, "too many variables in header (at most %u)", DIMACS_MAX_VARS);
    ps->cnf->nvars = (uint32_t)v;
    ps->cnf->header_clauses = cl;
    ps->mark = xcalloc(2 * (size_t)v + 2, 1);
    size_t hint = (size_t)(cl < RESERVE_MAX_CLAUSES ? cl : RESERVE_MAX_CLAUSES);
    ps->cnf->start = xgrow(ps->cnf->start, &ps->start_cap, hint + 1, sizeof *ps->cnf->start);
    ps->cnf->lits = xgrow(ps->cnf->lits, &ps->lits_cap, RESERVE_LITS_PER_CLAUSE * hint, sizeof *ps->cnf->lits);
    return 0;
}

static int read_literal(Parser *ps) {
    Reader *r = &ps->rd;
    int negative = 0;
    if (peek(r) == '-') {
        negative = 1;
        advance(r);
        if (!is_digit(peek(r)))
            return fail(ps, "expected a digit after '-'");
    }
    uint64_t v = 0;
    int c;
    while (is_digit(c = peek(r))) {
        if (v <= UINT32_MAX)
            v = v * 10 + (uint64_t)(c - '0');
        advance(r);
    }
    if (!ends_token(c))
        return fail(ps, "unexpected character after a number");
    if (v == 0) {
        finish_clause(ps);
        return 0;
    }
    if (v > ps->cnf->nvars)
        return fail(ps, "variable %s%llu exceeds the %u declared in the header", v > UINT32_MAX ? ">" : "",
                    (unsigned long long)(v > UINT32_MAX ? UINT32_MAX : v), ps->cnf->nvars);
    ps->raw = xgrow(ps->raw, &ps->raw_cap, ps->raw_size + 1, sizeof *ps->raw);
    ps->raw[ps->raw_size++] = 2u * (uint32_t)v + (uint32_t)negative;
    return 0;
}

int dimacs_read(FILE *in, Cnf *cnf, Proof *proof) {
    memset(cnf, 0, sizeof *cnf);
    Parser ps;
    memset(&ps, 0, sizeof ps);
    ps.cnf = cnf;
    ps.proof = proof;
    ps.rd.file = in;
    ps.rd.buf = xmalloc(READ_CHUNK);
    ps.rd.line = 1;
    cnf->start = xgrow(NULL, &ps.start_cap, 1, sizeof *cnf->start);
    cnf->start[0] = 0;

    int header = 0, rc = 0;
    for (;;) {
        int c = peek(&ps.rd);
        if (c == EOF)
            break;
        if (c == '\n' || is_blank(c)) {
            advance(&ps.rd);
        } else if (c == 'c') {
            while ((c = peek(&ps.rd)) != EOF && c != '\n')
                advance(&ps.rd);
        } else if (c == 'p') {
            if (header) {
                rc = fail(&ps, "second 'p' line");
                break;
            }
            if ((rc = read_header(&ps)) != 0)
                break;
            header = 1;
        } else if (c == '-' || is_digit(c)) {
            if (!header) {
                rc = fail(&ps, "clause before the 'p cnf' header");
                break;
            }
            if ((rc = read_literal(&ps)) != 0)
                break;
        } else {
            rc = fail(&ps, "unexpected character '%c'", (c >= 32 && c < 127) ? c : '?');
            break;
        }
    }
    if (rc == 0 && ferror(in))
        rc = fail(&ps, "read error");
    if (rc == 0 && !header)
        rc = fail(&ps, "missing 'p cnf' header");
    if (rc == 0 && ps.raw_size > 0) {
        cnf->missing_final_zero = 1;
        finish_clause(&ps);
    }
    free(ps.rd.buf);
    free(ps.raw);
    free(ps.mark);
    return rc;
}

void cnf_free(Cnf *cnf) {
    free(cnf->start);
    free(cnf->lits);
    cnf->start = NULL;
    cnf->lits = NULL;
    cnf->nclauses = 0;
}
