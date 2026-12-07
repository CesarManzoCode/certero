#include "model.h"

#include <stdlib.h>
#include <string.h>

#include "util.h"

void extension_init(Extension *e) {
    e->data = NULL;
    e->size = 0;
    e->cap = 0;
}

void extension_free(Extension *e) {
    free(e->data);
    extension_init(e);
}

void extension_push(Extension *e, uint32_t pivot, const uint32_t *lits, size_t n) {
    if (n > UINT32_MAX)
        out_of_memory();
    e->data = xgrow(e->data, &e->cap, e->size + n + 1, sizeof *e->data);
    e->data[e->size++] = pivot;
    for (size_t k = 0; k < n; k++)
        if (lits[k] != pivot)
            e->data[e->size++] = lits[k];
    e->data[e->size++] = (uint32_t)n;
}

static inline int lit_true(const int8_t *value, uint32_t lit) { return (value[lit >> 1] > 0) == !(lit & 1u); }

void model_extend(const Extension *e, int8_t *value) {
    size_t top = e->size;
    while (top > 0) {
        uint32_t n = e->data[top - 1];
        const uint32_t *c = e->data + top - 1 - n;
        int sat = 0;
        for (uint32_t k = 0; k < n && !sat; k++)
            sat = lit_true(value, c[k]);
        if (!sat)
            value[c[0] >> 1] = (c[0] & 1u) ? -1 : 1;
        top -= (size_t)n + 1;
    }
}

typedef struct Line {
    FILE *out;
    char buf[MODEL_LINE_MAX + 1];
    size_t len;
} Line;

static void line_flush(Line *ln) {
    ln->buf[ln->len++] = '\n';
    fwrite(ln->buf, 1, ln->len, ln->out);
    ln->buf[0] = 'v';
    ln->len = 1;
}

/* Appends " token", starting a new line when the newline would not fit. */
static void line_token(Line *ln, const char *tok, size_t n) {
    if (ln->len + 1 + n + 1 > MODEL_LINE_MAX)
        line_flush(ln);
    ln->buf[ln->len++] = ' ';
    memcpy(ln->buf + ln->len, tok, n);
    ln->len += n;
}

void model_print(FILE *out, const int8_t *value, uint32_t nvars) {
    Line ln;
    ln.out = out;
    ln.buf[0] = 'v';
    ln.len = 1;
    for (uint32_t v = 1; v <= nvars; v++) {
        char digits[12], tok[12];
        size_t n = 0, k = 0;
        uint32_t x = v;
        do {
            digits[n++] = (char)('0' + x % 10);
            x /= 10;
        } while (x);
        if (value[v] <= 0)
            tok[k++] = '-';
        while (n)
            tok[k++] = digits[--n];
        line_token(&ln, tok, k);
    }
    line_token(&ln, "0", 1);
    line_flush(&ln);
}
