#ifndef _MALLOC_H_
#define _MALLOC_H_
#include <stddef.h>
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);
size_t _msize(void *);
#endif
