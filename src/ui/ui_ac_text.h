/*
 * Samsung AC wording shared by the AC dashboard and the settings pages:
 * mode / fan names (index = aim::Mode / reg 4 value) and the x10 °C
 * temperature text.
 */
#pragma once

#include <stddef.h>
#include <stdio.h>

#include "aim/AimConfig.h"

namespace ui_ac_text {

inline const char *const kModeKo[5] = {"자동", "냉방", "제습", "송풍", "난방"};
inline const char *const kModeEn[5] = {"Auto", "Cool", "Dry", "Fan", "Heat"};
// reg 4: 0 auto (자동모드 전용), 1..3 약 / 중 / 강 (나머지 모드 3단계)
inline const char *const kFanKo[AIM_FAN_STEPS] = {"자동", "약", "중", "강"};
inline const char *const kFanEn[AIM_FAN_STEPS] = {"Auto", "Low", "Mid", "High"};

// Tenths of °C -> "24.0" / "-3.5" (no unit).
inline void formatX10(char *buf, size_t n, int x10) {
  const int a = x10 < 0 ? -x10 : x10;
  snprintf(buf, n, "%s%d.%d", x10 < 0 ? "-" : "", a / 10, a % 10);
}

}  // namespace ui_ac_text
