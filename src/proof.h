/* DRAT proof writer, text or binary, with a 1 MiB output buffer. */
#ifndef CERTERO_PROOF_H
#define CERTERO_PROOF_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define PROOF_BUFFER_BYTES (1u << 20)

typedef struct Proof {
    FILE *file;          /* NULL: proof disabled, every call is a no-op */
    int binary;          /* 1 binary DRAT, 0 text DRAT */
    int owns_file;       /* close `file` in proof_close */
    unsigned char *buf;
    size_t pos;
    uint64_t bytes;      /* bytes accepted so far (written or buffered) */
    uint64_t max_bytes;  /* 0: no limit */
    int full;            /* a line would have passed max_bytes; nothing more is written */
    int io_error;        /* a write to `file` failed */
} Proof;

/* Disabled proof. */
void proof_init_none(Proof *p);

/* Opens `path` for writing. Returns 0 on success, -1 if the file cannot be opened. */
int proof_open(Proof *p, const char *path, int binary, uint64_t max_bytes);

/* Writes to an already open stream that the caller keeps owning. */
void proof_open_stream(Proof *p, FILE *stream, int binary, uint64_t max_bytes);

/* Lines take literals encoded as 2*v + sign (sign 1 = negated). */
void proof_add(Proof *p, const uint32_t *lits, size_t n);
void proof_delete(Proof *p, const uint32_t *lits, size_t n);

/* True once the proof can no longer be completed (limit reached or write error). */
int proof_failed(const Proof *p);

void proof_flush(Proof *p);

/* Flushes and closes. Returns 0 if every byte reached the file, -1 otherwise. */
int proof_close(Proof *p);

/* Binary DRAT encoding of one literal: 2*v + sign in base 128, low group
 * first, high bit set on every byte except the last. Returns the byte count. */
size_t proof_encode_lit(uint32_t lit, unsigned char *out);

#endif
