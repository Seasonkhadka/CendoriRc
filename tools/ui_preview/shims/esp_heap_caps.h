#pragma once
#include <stddef.h>
#include <stdlib.h>

#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define MALLOC_CAP_INTERNAL 4

static inline void *heap_caps_malloc(size_t size, uint32_t) { return malloc(size); }
static inline void *heap_caps_calloc(size_t n, size_t size, uint32_t) { return calloc(n, size); }
static inline void heap_caps_free(void *ptr) { free(ptr); }
