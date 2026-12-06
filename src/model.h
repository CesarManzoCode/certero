/* Model of the input formula and its 'v' lines (vault/CONTRACT.md §2). */
#ifndef CERTERO_MODEL_H
#define CERTERO_MODEL_H

#include <stdint.h>
#include <stdio.h>

/* Longest 'v' line, newline included. */
#define MODEL_LINE_MAX 4096u

/* Prints one literal per variable 1..nvars (value[v] > 0 means true) on
 * lines "v ..." of at most MODEL_LINE_MAX characters; the last line ends
 * with " 0". */
void model_print(FILE *out, const int8_t *value, uint32_t nvars);

#endif
