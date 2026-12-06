#include "model.h"

#include <string.h>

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
