#include "dev/dev_timing.h"

#if RC_DEV_TOOLS
#include <stdio.h>

#include "esp_timer.h"

namespace dev_timing {

namespace {
int64_t s_keyUs = 0;
int64_t s_changeUs = 0;  // 0 = no control change waiting
int s_repliesBefore = 0;
constexpr uint8_t kCtrlFlag = 0x20;  // B5 Data3 bit 5: RC-originated control
}  // namespace

void key() { s_keyUs = esp_timer_get_time(); }

void change() {
  if (s_changeUs) return;  // keep the first change of a burst of presses
  s_changeUs = esp_timer_get_time();
  s_repliesBefore = 0;
}

void sent(const uint8_t *b5) {
  if (!s_changeUs) return;
  if (b5[0] != 0xB5 || !(b5[3] & kCtrlFlag)) {
    s_repliesBefore++;
    return;
  }
  const int64_t now = esp_timer_get_time();
  printf("[DEV] ctrl B5 sent: key +%lld ms, change +%lld ms, replies before it %d\n",
         s_keyUs ? (long long)((now - s_keyUs) / 1000) : -1LL, (long long)((now - s_changeUs) / 1000),
         s_repliesBefore);
  s_changeUs = 0;
}

}  // namespace dev_timing
#endif
