#include "WeeklySchedule.h"

namespace sched {

int weekday(int y, int m, int d) {
  // Sakamoto: 0 = Sunday; shifted so 0 = Monday.
  static const int t[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
  if (m < 3) y -= 1;
  const int sun0 = (y + y / 4 - y / 100 + y / 400 + t[(m - 1) % 12] + d) % 7;
  return (sun0 + 6) % 7;
}

bool due(const Entry &e, int wday, int hour, int minute) {
  if (!e.enabled || wday < 0 || wday > 6) return false;
  if (!(e.days & (1u << wday))) return false;
  return e.hour == hour && e.minute == minute;
}

uint8_t presetDays(int idx) {
  switch (idx) {
    case 0: return DAYS_ALL;
    case 1: return DAYS_WEEKDAYS;
    case 2: return DAYS_WEEKEND;
    default: return (idx >= 3 && idx < kDayPresets) ? (uint8_t)(1u << (idx - 3)) : DAYS_ALL;
  }
}

int presetIndex(uint8_t days) {
  for (int i = 0; i < kDayPresets; i++)
    if (presetDays(i) == days) return i;
  return -1;
}

}  // namespace sched
