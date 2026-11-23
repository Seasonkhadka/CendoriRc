/*
 * 24 h AQI history for the dashboard B trend graph: one average per half
 * hour (48 slots) plus the half hour in progress. Pure logic (native tests);
 * main.cpp feeds it and saves store() to NVS when a slot completes.
 */
#pragma once

#include <stdint.h>

namespace aqi_trend {

constexpr int kSlots = 48;           // completed half hours, oldest first
constexpr int kPoints = kSlots + 1;  // + the half hour in progress
constexpr uint32_t kSlotMin = 30;
constexpr uint16_t kNone = 0xFFFF;   // no reading in that half hour

struct Store {
  uint32_t version;
  uint32_t slot;          // half-hour number of the slot in progress
  uint16_t v[kSlots];     // v[kSlots - 1] = the newest completed half hour
};

class Trend {
public:
  Trend() { reset(); }
  void reset();

  // nowMin: minutes on a steady time base. aqi < 0 = no reading now.
  // Returns true when a half hour completed (time to save store()).
  bool add(uint32_t nowMin, int aqi);

  // kPoints values, oldest first, the last one the half hour in progress;
  // -1 where there is no reading.
  void values(int out[kPoints]) const;

  const Store &store() const { return m_s; }
  // Restores a saved history; slots that passed while off become empty.
  // False (and nothing changed) if the store is not usable.
  bool load(const Store &s, uint32_t nowMin);

private:
  void advanceTo(uint32_t slot);

  Store m_s;
  bool m_started;
  uint32_t m_sum;
  uint16_t m_n;
};

} // namespace aqi_trend
