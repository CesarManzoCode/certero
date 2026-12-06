#include "heap.h"

#include <stdlib.h>

#include "util.h"

void heap_init(Heap *h, uint32_t nvars, const double *act) {
    h->items = xmalloc(((size_t)nvars + 1) * sizeof *h->items);
    h->pos = xmalloc(((size_t)nvars + 1) * sizeof *h->pos);
    for (size_t v = 0; v <= nvars; v++)
        h->pos[v] = HEAP_ABSENT;
    h->size = 0;
    h->act = act;
}

void heap_free(Heap *h) {
    free(h->items);
    free(h->pos);
    h->items = NULL;
    h->pos = NULL;
    h->size = 0;
}

/* True when variable a must sit above variable b. */
static inline int above(const Heap *h, uint32_t a, uint32_t b) {
    double x = h->act[a], y = h->act[b];
    return x > y || (x == y && a < b);
}

static void sift_up(Heap *h, uint32_t i) {
    uint32_t v = h->items[i];
    while (i > 0) {
        uint32_t parent = (i - 1) / 2;
        uint32_t u = h->items[parent];
        if (!above(h, v, u))
            break;
        h->items[i] = u;
        h->pos[u] = i;
        i = parent;
    }
    h->items[i] = v;
    h->pos[v] = i;
}

static void sift_down(Heap *h, uint32_t i) {
    uint32_t v = h->items[i];
    for (;;) {
        uint32_t child = 2 * i + 1;
        if (child >= h->size)
            break;
        if (child + 1 < h->size && above(h, h->items[child + 1], h->items[child]))
            child++;
        uint32_t u = h->items[child];
        if (!above(h, u, v))
            break;
        h->items[i] = u;
        h->pos[u] = i;
        i = child;
    }
    h->items[i] = v;
    h->pos[v] = i;
}

void heap_insert(Heap *h, uint32_t v) {
    if (heap_contains(h, v))
        return;
    uint32_t i = h->size++;
    h->items[i] = v;
    h->pos[v] = i;
    sift_up(h, i);
}

void heap_increased(Heap *h, uint32_t v) {
    if (heap_contains(h, v))
        sift_up(h, h->pos[v]);
}

uint32_t heap_pop(Heap *h) {
    uint32_t top = h->items[0];
    h->pos[top] = HEAP_ABSENT;
    h->size--;
    if (h->size > 0) {
        uint32_t last = h->items[h->size];
        h->items[0] = last;
        h->pos[last] = 0;
        sift_down(h, 0);
    }
    return top;
}

void heap_rebuild(Heap *h) {
    if (h->size < 2)
        return;
    for (uint32_t i = h->size / 2; i-- > 0;)
        sift_down(h, i);
}
