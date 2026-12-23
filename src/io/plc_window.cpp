#include "plc_window.h"

#include <stdio.h>

#include "aim/AimConfig.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

namespace plc_window {

namespace {

portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
SemaphoreHandle_t s_sem = nullptr;  // given at every reply end
int64_t s_replyEndUs = 0;
int64_t s_burstUs = 0;
volatile bool s_blocked = false;

struct Stats {
  int req = 0, fit = 0, late = 0, none = 0, noWindow = 0;
  int minMs = 0, maxMs = 0;
  long sumMs = 0;
  int measured = 0;
};
Stats s_st;

int64_t replyEnd() {
  taskENTER_CRITICAL(&s_mux);
  const int64_t v = s_replyEndUs;
  taskEXIT_CRITICAL(&s_mux);
  return v;
}

}  // namespace

void init() {
  if (!s_sem) s_sem = xSemaphoreCreateBinary();
}

void slotAt(int64_t anchorUs) {
  taskENTER_CRITICAL(&s_mux);
  s_replyEndUs = anchorUs;
  taskEXIT_CRITICAL(&s_mux);
  if (s_sem) xSemaphoreGive(s_sem);
}

void replyEnded(int64_t txEndUs) { slotAt(txEndUs); }

void burstSeen(int64_t endUs) {
  taskENTER_CRITICAL(&s_mux);
  s_burstUs = endUs;
  taskEXIT_CRITICAL(&s_mux);
}

bool synced() {
  taskENTER_CRITICAL(&s_mux);
  const int64_t b = s_burstUs;
  taskEXIT_CRITICAL(&s_mux);
  return b != 0 && esp_timer_get_time() - b < (int64_t)AIM_PLC_SYNC_MS * 1000;
}

void setAimBlocked(bool on) { s_blocked = on; }
bool aimBlocked() { return s_blocked; }

bool wait(uint32_t maxWaitMs, int64_t *deadlineUs) {
  if (!s_sem || s_blocked) return false;
  xSemaphoreTake(s_sem, 0);  // a reply end from before this call is too old
  const int64_t until = esp_timer_get_time() + (int64_t)maxWaitMs * 1000;
  for (;;) {
    if (!synced()) return false;
    const int64_t left = until - esp_timer_get_time();
    if (left <= 0) return false;
    if (xSemaphoreTake(s_sem, pdMS_TO_TICKS((uint32_t)((left + 999) / 1000))) != pdTRUE) return false;
    if (s_blocked) return false;
    const int64_t end = replyEnd();
    // A burst-anchored slot is announced before it starts: wait for it.
    const int64_t ahead = end - esp_timer_get_time();
    if (ahead > 400 * 1000) continue;  // not plausible: next one
    if (ahead > 0) {
      vTaskDelay(pdMS_TO_TICKS((uint32_t)((ahead + 999) / 1000)));
      if (s_blocked || !synced()) return false;
    }
    if (esp_timer_get_time() - end <= (int64_t)AIM_WINDOW_START_MS * 1000) {
      *deadlineUs = end + (int64_t)AIM_WINDOW_MS * 1000;
      return true;
    }
    // Woke too late for this window (busy core): wait for the next one.
  }
}

void noteAim(int delayMs, bool fit) {
  taskENTER_CRITICAL(&s_mux);
  s_st.req++;
  if (fit) s_st.fit++;
  else if (delayMs >= 0) s_st.late++;
  else s_st.none++;
  if (delayMs >= 0) {
    if (!s_st.measured || delayMs < s_st.minMs) s_st.minMs = delayMs;
    if (!s_st.measured || delayMs > s_st.maxMs) s_st.maxMs = delayMs;
    s_st.sumMs += delayMs;
    s_st.measured++;
  }
  taskEXIT_CRITICAL(&s_mux);
}

void noteNoWindow() {
  taskENTER_CRITICAL(&s_mux);
  s_st.noWindow++;
  taskEXIT_CRITICAL(&s_mux);
}

void takeStats(char *out, size_t n) {
  taskENTER_CRITICAL(&s_mux);
  const Stats s = s_st;
  s_st = Stats();
  taskEXIT_CRITICAL(&s_mux);
  if (!s.req && !s.noWindow) {
    if (n) out[0] = 0;
    return;
  }
  if (s.measured)
    snprintf(out, n, " | AIM %d req: %d in window, %d late (dropped), %d no answer, %d no window; reply %d..%d ms avg %ld (limit %d)",
             s.req, s.fit, s.late, s.none, s.noWindow, s.minMs, s.maxMs, s.sumMs / s.measured, AIM_WINDOW_MS);
  else
    snprintf(out, n, " | AIM %d req: %d no answer, %d no window", s.req, s.none, s.noWindow);
}

}  // namespace plc_window
