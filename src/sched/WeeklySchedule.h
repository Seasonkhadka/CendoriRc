/*
 * 주간 예약 (weekly schedule): 4 clock-based entries, each "on these days
 * at hh:mm turn the ventilation / the AC / both ON or OFF".
 * Next to the old relative 예약 (now the 타이머 tab), PPTX 261109.
 *
 * Pure logic here (native tests): weekday(), due(). The runner
 * (WeeklyScheduler) lives in WeeklyScheduler.h - RTC, NVS, controllers.
 */
#pragma once

#include <stdint.h>

namespace sched {

constexpr int kEntries = 4;

// Days: bit 0 = Monday ... bit 6 = Sunday.
constexpr uint8_t DAYS_ALL = 0x7F;
constexpr uint8_t DAYS_WEEKDAYS = 0x1F;
constexpr uint8_t DAYS_WEEKEND = 0x60;

enum Target : uint8_t { TARGET_VENT = 0, TARGET_AC = 1, TARGET_BOTH = 2 };

struct Entry {
  uint8_t enabled = 0;
  uint8_t days = DAYS_WEEKDAYS;
  uint8_t hour = 8;
  uint8_t minute = 0;
  uint8_t turnOn = 1;   // 1 = ON, 0 = OFF
  uint8_t target = TARGET_VENT;
};

// 0 = Monday ... 6 = Sunday (Gregorian, any year 2000..2099).
int weekday(int year, int month, int day);

// Entry fires at this minute of this weekday.
bool due(const Entry &e, int wday, int hour, int minute);

// Day-preset choices for the UI: 매일, 평일, 주말, 월 .. 일.
constexpr int kDayPresets = 10;
uint8_t presetDays(int idx);
int presetIndex(uint8_t days);  // -1 = custom mask

}  // namespace sched
