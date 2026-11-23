#include "AqiTrend.h"

namespace aqi_trend {

namespace {
constexpr uint32_t kVersion = 1;
}

void Trend::reset() {
  m_s.version = kVersion;
  m_s.slot = 0;
  for (int i = 0; i < kSlots; i++) m_s.v[i] = kNone;
  m_started = false;
  m_sum = 0;
  m_n = 0;
}

// Closes the slot in progress (its average, or none) and leaves empty slots
// for any half hours skipped on the way to `slot`.
void Trend::advanceTo(uint32_t slot) {
  const uint32_t steps = slot - m_s.slot;
  const uint16_t done = m_n ? (uint16_t)((m_sum + m_n / 2) / m_n) : kNone;
  if (steps >= (uint32_t)kSlots) {
    for (int i = 0; i < kSlots; i++) m_s.v[i] = kNone;
  } else {
    const int k = (int)steps;
    for (int i = 0; i < kSlots - k; i++) m_s.v[i] = m_s.v[i + k];
    for (int i = kSlots - k; i < kSlots; i++) m_s.v[i] = kNone;
    m_s.v[kSlots - k] = done;
  }
  m_s.slot = slot;
  m_sum = 0;
  m_n = 0;
}

bool Trend::add(uint32_t nowMin, int aqi) {
  const uint32_t slot = nowMin / kSlotMin;
  bool completed = false;
  if (!m_started) {
    m_started = true;
    m_s.slot = slot;
  } else if (slot < m_s.slot) {
    reset();  // clock went back: history no longer lines up
    m_started = true;
    m_s.slot = slot;
  } else if (slot > m_s.slot) {
    advanceTo(slot);
    completed = true;
  }
  if (aqi >= 0) {
    m_sum += (uint32_t)aqi;
    m_n++;
  }
  return completed;
}

void Trend::values(int out[kPoints]) const {
  for (int i = 0; i < kSlots; i++) out[i] = m_s.v[i] == kNone ? -1 : m_s.v[i];
  out[kSlots] = m_n ? (int)((m_sum + m_n / 2) / m_n) : -1;
}

bool Trend::load(const Store &s, uint32_t nowMin) {
  const uint32_t slot = nowMin / kSlotMin;
  if (s.version != kVersion || s.slot > slot) return false;
  m_s = s;
  m_started = true;
  m_sum = 0;
  m_n = 0;
  if (slot > m_s.slot) advanceTo(slot);  // the saved slot in progress had no average kept
  return true;
}

} // namespace aqi_trend
