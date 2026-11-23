/*
 * Fan gauges on the dashboards: each fan (급기 / 배기) has three zones,
 * 약 / 중 / 강. Zones below the current speed are full, zones above it
 * empty. The current speed's zone is filled by comparing the two fans' VSP:
 * the higher one fills it, the other in proportion (약, 급기 2.90 V /
 * 배기 2.50 V -> 급기 100 %, 배기 86 %).
 */
#pragma once

namespace ui_fan_fill {

// level 0-3 (0 off), mine / other: this fan's and the other fan's VSP in
// 0.05 V units (0 = this fan is not running). zone 0 약, 1 중, 2 강.
// Returns 0-100.
inline int zone(int level, int mine, int other, int z) {
  if (level < 1 || level > 3 || mine <= 0) return 0;
  if (z < level - 1) return 100;
  if (z > level - 1) return 0;
  const int top = mine > other ? mine : other;
  return mine * 100 / top;
}

} // namespace ui_fan_fill
