/* Checked allocation, growth helpers and wall clock. */
#ifndef CERTERO_UTIL_H
#define CERTERO_UTIL_H

#include <stddef.h>

/* Called once when an allocation fails; must not return. */
typedef void (*oom_handler_fn)(void);

void set_oom_handler(oom_handler_fn handler);
_Noreturn void out_of_memory(void);

void *xmalloc(size_t bytes);
void *xcalloc(size_t count, size_t elem);
void *xrealloc(void *ptr, size_t bytes);

/* Grows *cap (in elements) so that it holds at least `need` elements,
 * reallocating `ptr`. Overflow is treated as running out of memory. */
void *xgrow(void *ptr, size_t *cap, size_t need, size_t elem);

/* Wall-clock seconds from an arbitrary origin. */
double wall_seconds(void);

#endif
