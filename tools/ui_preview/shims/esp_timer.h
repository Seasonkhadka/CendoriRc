#pragma once
#include <stdint.h>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
static inline int64_t esp_timer_get_time(void) {
  return (int64_t)GetTickCount64() * 1000LL;
}
#else
#include <chrono>
static inline int64_t esp_timer_get_time(void) {
  using namespace std::chrono;
  return (int64_t)duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
}
#endif
