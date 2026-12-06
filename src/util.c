#include "util.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static oom_handler_fn oom_handler = NULL;

void set_oom_handler(oom_handler_fn handler) { oom_handler = handler; }

_Noreturn void out_of_memory(void) {
    if (oom_handler)
        oom_handler();
    fputs("c out of memory\ns UNKNOWN\n", stdout);
    fflush(stdout);
    exit(0);
}

void *xmalloc(size_t bytes) {
    void *p = malloc(bytes ? bytes : 1);
    if (!p)
        out_of_memory();
    return p;
}

void *xcalloc(size_t count, size_t elem) {
    void *p = calloc(count ? count : 1, elem ? elem : 1);
    if (!p)
        out_of_memory();
    return p;
}

void *xrealloc(void *ptr, size_t bytes) {
    void *p = realloc(ptr, bytes ? bytes : 1);
    if (!p)
        out_of_memory();
    return p;
}

void *xgrow(void *ptr, size_t *cap, size_t need, size_t elem) {
    if (need <= *cap)
        return ptr;
    size_t c = *cap ? *cap : 4;
    while (c < need) {
        if (c > SIZE_MAX / 2)
            out_of_memory();
        c *= 2;
    }
    if (c > SIZE_MAX / elem)
        out_of_memory();
    ptr = xrealloc(ptr, c * elem);
    *cap = c;
    return ptr;
}

double wall_seconds(void) {
    struct timespec ts;
    if (timespec_get(&ts, TIME_UTC) != TIME_UTC)
        return 0.0;
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}
