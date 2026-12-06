#include "proof.h"

#include <stdlib.h>

#include "util.h"

/* Worst case for one literal: text "-1073741823 " is 12 bytes, binary 5. */
#define LIT_MAX_BYTES 16

void proof_init_none(Proof *p) {
    p->file = NULL;
    p->binary = 1;
    p->owns_file = 0;
    p->buf = NULL;
    p->pos = 0;
    p->bytes = 0;
    p->max_bytes = 0;
    p->full = 0;
    p->io_error = 0;
}

void proof_open_stream(Proof *p, FILE *stream, int binary, uint64_t max_bytes) {
    proof_init_none(p);
    p->file = stream;
    p->binary = binary;
    p->max_bytes = max_bytes;
    p->buf = xmalloc(PROOF_BUFFER_BYTES);
}

int proof_open(Proof *p, const char *path, int binary, uint64_t max_bytes) {
    proof_init_none(p);
    FILE *f = fopen(path, "wb");
    if (!f)
        return -1;
    /* Our own buffer replaces the stdio one. */
    setvbuf(f, NULL, _IONBF, 0);
    proof_open_stream(p, f, binary, max_bytes);
    p->owns_file = 1;
    return 0;
}

size_t proof_encode_lit(uint32_t lit, unsigned char *out) {
    size_t n = 0;
    while (lit >= 0x80u) {
        out[n++] = (unsigned char)((lit & 0x7fu) | 0x80u);
        lit >>= 7;
    }
    out[n++] = (unsigned char)lit;
    return n;
}

static size_t decimal_digits(uint32_t x) {
    size_t d = 1;
    while (x >= 10) {
        x /= 10;
        d++;
    }
    return d;
}

static uint64_t line_bytes(const Proof *p, int deletion, const uint32_t *lits, size_t n) {
    uint64_t total;
    if (p->binary) {
        unsigned char tmp[LIT_MAX_BYTES];
        total = 2; /* 'a' or 'd', and the closing 0 byte */
        for (size_t i = 0; i < n; i++)
            total += proof_encode_lit(lits[i], tmp);
    } else {
        total = (deletion ? 2 : 0) + 2; /* "d ", and "0\n" */
        for (size_t i = 0; i < n; i++)
            total += decimal_digits(lits[i] >> 1) + (lits[i] & 1u) + 1;
    }
    return total;
}

void proof_flush(Proof *p) {
    if (!p->file || p->pos == 0)
        return;
    if (!p->io_error && fwrite(p->buf, 1, p->pos, p->file) != p->pos)
        p->io_error = 1;
    p->pos = 0;
}

static void put_byte(Proof *p, unsigned char b) { p->buf[p->pos++] = b; }

static void put_text_lit(Proof *p, uint32_t lit) {
    char digits[12];
    size_t n = 0;
    uint32_t v = lit >> 1;
    do {
        digits[n++] = (char)('0' + v % 10);
        v /= 10;
    } while (v);
    if (lit & 1u)
        put_byte(p, '-');
    while (n)
        put_byte(p, (unsigned char)digits[--n]);
    put_byte(p, ' ');
}

static void write_line(Proof *p, int deletion, const uint32_t *lits, size_t n) {
    if (!p || !p->file || p->full)
        return;
    uint64_t size = line_bytes(p, deletion, lits, n);
    if (p->max_bytes && p->bytes + size > p->max_bytes) {
        p->full = 1;
        return;
    }
    p->bytes += size;
    if (p->pos + LIT_MAX_BYTES > PROOF_BUFFER_BYTES)
        proof_flush(p);
    if (p->binary) {
        put_byte(p, deletion ? 'd' : 'a');
        for (size_t i = 0; i < n; i++) {
            if (p->pos + LIT_MAX_BYTES > PROOF_BUFFER_BYTES)
                proof_flush(p);
            p->pos += proof_encode_lit(lits[i], p->buf + p->pos);
        }
        put_byte(p, 0);
    } else {
        if (deletion) {
            put_byte(p, 'd');
            put_byte(p, ' ');
        }
        for (size_t i = 0; i < n; i++) {
            if (p->pos + LIT_MAX_BYTES > PROOF_BUFFER_BYTES)
                proof_flush(p);
            put_text_lit(p, lits[i]);
        }
        put_byte(p, '0');
        put_byte(p, '\n');
    }
}

void proof_add(Proof *p, const uint32_t *lits, size_t n) { write_line(p, 0, lits, n); }

void proof_delete(Proof *p, const uint32_t *lits, size_t n) { write_line(p, 1, lits, n); }

int proof_failed(const Proof *p) { return p && p->file && (p->full || p->io_error); }

int proof_close(Proof *p) {
    if (!p->file)
        return 0;
    proof_flush(p);
    if (fflush(p->file) != 0)
        p->io_error = 1;
    if (p->owns_file && fclose(p->file) != 0)
        p->io_error = 1;
    free(p->buf);
    int ok = !p->io_error;
    p->file = NULL;
    p->buf = NULL;
    return ok ? 0 : -1;
}
