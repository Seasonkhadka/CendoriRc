#pragma once
#include <stdlib.h>

static inline void *lv_mem_psram_pool(size_t size) {
  return malloc(size);
}
