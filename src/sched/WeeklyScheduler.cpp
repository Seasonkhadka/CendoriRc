#include "WeeklyScheduler.h"

#include <stdio.h>
#include <string.h>

#include "aim/AcController.h"
#include "esp_timer.h"
#include "io/sensors.h"
#include "nvs.h"
#include "rc/RcController.h"

namespace weekly_scheduler {

namespace {

constexpr uint8_t kVer = 1;
constexpr uint32_t kRetryMs = 10 * 60 * 1000;  // guarded AC command: keep trying this long

struct Blob {
  uint8_t ver;
  sched::Entry e[sched::kEntries];
};

sched::Entry s_e[sched::kEntries];
int s_lastKey = -1;          // day*1440 + minute already handled
bool s_acPending = false;    // AC command refused by the compressor guard
bool s_acPendingOn = false;
uint32_t s_acPendingSince = 0;
uint32_t s_lastTry = 0;

uint32_t nowMs() { return (uint32_t)(esp_timer_get_time() / 1000); }

void save() {
  nvs_handle_t h;
  if (nvs_open("sched", NVS_READWRITE, &h) != ESP_OK) return;
  Blob b;
  b.ver = kVer;
  memcpy(b.e, s_e, sizeof(s_e));
  nvs_set_blob(h, "week", &b, sizeof(b));
  nvs_commit(h);
  nvs_close(h);
}

void acPower(bool on, int idx) {
  AcController &c = AcController::instance();
  if (!c.enabled()) {
    printf("[SCHED] #%d AC skipped (Samsung link not active)\n", idx + 1);
    return;
  }
  const aim::Result r = c.setPower(on, aim::Source::Schedule);
  printf("[SCHED] #%d AC %s -> %s\n", idx + 1, on ? "ON" : "OFF", aim::resultName(r));
  if (r == aim::Result::Guarded) {
    s_acPending = true;
    s_acPendingOn = on;
    s_acPendingSince = s_lastTry = nowMs();
  } else {
    s_acPending = false;
  }
}

void run(int idx) {
  const sched::Entry &e = s_e[idx];
  if (e.target == sched::TARGET_VENT || e.target == sched::TARGET_BOTH) {
    const bool ok = RcController::instance().setPowerState(e.turnOn);
    printf("[SCHED] #%d ventilation %s -> %s\n", idx + 1, e.turnOn ? "ON" : "OFF", ok ? "ok" : "refused");
  }
  if (e.target == sched::TARGET_AC || e.target == sched::TARGET_BOTH) acPower(e.turnOn, idx);
}

}  // namespace

void init() {
  nvs_handle_t h;
  if (nvs_open("sched", NVS_READONLY, &h) != ESP_OK) return;
  Blob b;
  size_t len = sizeof(b);
  if (nvs_get_blob(h, "week", &b, &len) == ESP_OK && len == sizeof(b) && b.ver == kVer) {
    for (int i = 0; i < sched::kEntries; i++) {
      sched::Entry e = b.e[i];
      if (e.hour > 23 || e.minute > 59 || e.target > sched::TARGET_BOTH || !(e.days & sched::DAYS_ALL))
        e = sched::Entry();
      e.days &= sched::DAYS_ALL;
      s_e[i] = e;
    }
  }
  nvs_close(h);
  int n = 0;
  for (auto &e : s_e) n += e.enabled;
  printf("[SCHED] weekly schedule: %d of %d entries on\n", n, sched::kEntries);
}

void tick() {
  if (s_acPending) {
    const uint32_t now = nowMs();
    if (now - s_acPendingSince > kRetryMs) {
      printf("[SCHED] AC %s given up (compressor guard)\n", s_acPendingOn ? "ON" : "OFF");
      s_acPending = false;
    } else if (now - s_lastTry >= 5000) {
      s_lastTry = now;
      const aim::Result r = AcController::instance().setPower(s_acPendingOn, aim::Source::Schedule);
      if (r != aim::Result::Guarded) {
        printf("[SCHED] AC %s (after guard) -> %s\n", s_acPendingOn ? "ON" : "OFF", aim::resultName(r));
        s_acPending = false;
      }
    }
  }

  if (!sensors::hasRtc()) return;
  const int y = sensors::getYear(), mo = sensors::getMonth(), d = sensors::getDay();
  const int hh = sensors::getHour24(), mi = sensors::getMinute();
  if (y < 2020 || mo < 1 || mo > 12 || d < 1 || d > 31) return;
  const int wd = sched::weekday(y, mo, d);
  const int key = wd * 1440 + hh * 60 + mi;
  if (key == s_lastKey) return;
  const bool first = s_lastKey < 0;  // boot: don't replay the current minute
  s_lastKey = key;
  if (first) return;
  for (int i = 0; i < sched::kEntries; i++)
    if (sched::due(s_e[i], wd, hh, mi)) run(i);
}

const sched::Entry &entry(int i) { return s_e[i < 0 || i >= sched::kEntries ? 0 : i]; }

void setEntry(int i, const sched::Entry &e) {
  if (i < 0 || i >= sched::kEntries) return;
  s_e[i] = e;
  save();
  printf("[SCHED] #%d %s %02u:%02u days 0x%02X %s target %u\n", i + 1, e.enabled ? "on" : "off", e.hour, e.minute,
         e.days, e.turnOn ? "ON" : "OFF", e.target);
}

}  // namespace weekly_scheduler
