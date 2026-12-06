/* Binary max-heap of variables keyed by activity; ties go to the smaller variable. */
#ifndef CERTERO_HEAP_H
#define CERTERO_HEAP_H

#include <stdint.h>

#define HEAP_ABSENT UINT32_MAX

typedef struct Heap {
    uint32_t *items;     /* items[0..size) */
    uint32_t *pos;       /* pos[v]: index in items, or HEAP_ABSENT */
    uint32_t size;
    const double *act;   /* activity by variable, owned by the caller */
} Heap;

/* Empty heap for variables 1..nvars. */
void heap_init(Heap *h, uint32_t nvars, const double *act);
void heap_free(Heap *h);

static inline int heap_contains(const Heap *h, uint32_t v) { return h->pos[v] != HEAP_ABSENT; }
static inline int heap_empty(const Heap *h) { return h->size == 0; }

void heap_insert(Heap *h, uint32_t v);
/* Restores the order after act[v] grew. */
void heap_increased(Heap *h, uint32_t v);
/* Removes and returns the variable with the highest activity. */
uint32_t heap_pop(Heap *h);
/* Restores the heap order after every activity changed (rescaling). */
void heap_rebuild(Heap *h);

#endif
