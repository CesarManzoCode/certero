/* Model of the input formula: extension over the variables eliminated by
 * preprocessing (vault/CONTRACT.md §3.4) and its 'v' lines (§2). */
#ifndef CERTERO_MODEL_H
#define CERTERO_MODEL_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

/* Longest 'v' line, newline included. */
#define MODEL_LINE_MAX 4096u

/* Reconstruction stack: the clauses removed with each eliminated variable,
 * in elimination order. Each entry is the clause with the literal of its
 * eliminated variable first, followed by one word with the clause size. */
typedef struct Extension {
    uint32_t *data;
    size_t size, cap;
} Extension;

void extension_init(Extension *e);
void extension_free(Extension *e);

/* Pushes clause `lits` (n literals, `pivot` among them) of the variable of
 * `pivot`, which is stored first. */
void extension_push(Extension *e, uint32_t pivot, const uint32_t *lits, size_t n);

/* Completes a model of the simplified formula into one of the original:
 * walks the stack from the last clause to the first and, when a clause is
 * false under `value`, sets its eliminated variable so that it is true.
 * value[v] > 0 means true; anything else counts as false, as in model_print. */
void model_extend(const Extension *e, int8_t *value);

/* Prints one literal per variable 1..nvars (value[v] > 0 means true) on
 * lines "v ..." of at most MODEL_LINE_MAX characters; the last line ends
 * with " 0". */
void model_print(FILE *out, const int8_t *value, uint32_t nvars);

#endif
