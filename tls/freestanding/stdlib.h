#ifndef RTOS_TLS_STDLIB_H
#define RTOS_TLS_STDLIB_H
#include <stddef.h>
void *malloc(size_t);
void free(void *);
int posix_memalign(void **, size_t, size_t);
#endif
