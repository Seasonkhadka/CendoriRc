#pragma once
#ifdef _WIN32
#include <time.h>
static inline struct tm *sim_localtime_r(const time_t *t, struct tm *out) {
  struct tm *res = localtime(t);
  if (res && out) *out = *res;
  return res ? out : nullptr;
}
#define localtime_r sim_localtime_r
#endif
