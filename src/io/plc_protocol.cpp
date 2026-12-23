#include "plc_protocol.h"

#include <stdio.h>
#include <stdarg.h>
#include <string.h>

#include <utility>

#include "PLCStruct.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "plc_link.h"
#include "plc_window.h"
#include "port/nvs_util.h"
#include "rc/PlcService.h"
#include "rc/RcController.h"
#include "dev/dev_timing.h"
#include "aim/AimConfig.h"

namespace plc_protocol {

namespace {

// Per-burst dumps starve the RGB bounce ISR (PSRAM fb). On for a capture; set back to false after.
constexpr bool kLogFrames = true;

// Reply timing (spec V3.2 1.3, every ERV, user 2026-12-22): MAIN TX window
// 50 ms -> 충전 100 ms -> RC RX window 50 ms (150..200 ms after MAIN starts)
// -> 충전 100 ms -> MAIN TX. A frame is complete at its 6th byte with a valid
// checksum (no wait for silence); the reply goes out 160..172 ms after the
// frame start: 10 ms clear of the window opening (our frame-start estimate and
// the ERV clock can be off by a few ms), and our ~23 ms B5 still ends before
// 200 ms. Later than 172 ms: skipped and logged with how late. Nothing is
// printed between frame and B5.
constexpr int64_t kReplyFromUs = 160 * 1000;
constexpr int64_t kReplyLatestUs = 172 * 1000;
// Burst end (burst log, health, polarity, AIM slot) = last byte + this quiet gap.
constexpr int64_t kBurstGapUs = 30 * 1000;
// Spec 2 field checks + "state change only when seen twice" (user 2026-12-22).
// E5 Data1 is 0xFE when nothing changed, so a value MAIN sends only once is
// held (logged "held until seen twice"); set false to apply on first sight.
constexpr bool kConfirmTwice = true;

// VSP table frame as this ERV sends it (user 2026-12-22): the spec V3.2 says
// A6, the unit sends A5 at boot. Same layout; read, stored, never answered.
// Which one is official: ask SL Tech.
constexpr uint8_t kHeaderA5 = 0xA5;
int s_lateSkipped = 0;  // replies skipped as too late (health line)

Snapshot s_snap;

// ---- Line polarity auto-detect (user 2026-12-22) ----
// Earlier units: RX idles LOW -> inverted (RXD_INV + XOR). A new unit idles
// HIGH -> normal. At boot, and again after 10 s of bursts with 0 % decode,
// each polarity gets kPolTrialUs; the first 6 bytes of a burst that add up to
// 0x00 (checksum only, any header: D5, A5, A6, ...; user 2026-12-22) lock it.
// Kept, saved in NVS ("plc"/"pol": 1 inverted, 2 normal), used for TX too
// (plc_link::setInverted). Noise passes that test about 1 burst in 256; a
// wrong lock is undone by the 10 s "decode 0%" check below.
constexpr int64_t kPolTrialUs = 3 * 1000 * 1000;
constexpr int64_t kPolWatchUs = 10 * 1000 * 1000;
constexpr int kPolFramesOk = 1;
struct Polarity {
  bool detecting = true;
  int64_t trialStartUs = 0;
  int trialFrames = 0, trialBursts = 0;
  int64_t watchStartUs = 0;
  int watchFrames = 0, watchBursts = 0;
} s_pol;

const char *polName(bool inv) { return inv ? "inverted" : "normal"; }

void polarityFrame() {
  s_pol.trialFrames++;
  s_pol.watchFrames++;
}

void polarityBurst() {
  s_pol.trialBursts++;
  s_pol.watchBursts++;
}

void polarityStartTrial(int64_t now, bool inv) {
  plc_link::setInverted(inv);
  s_pol.trialStartUs = now;
  s_pol.trialFrames = s_pol.trialBursts = 0;
}

void polarityTick() {
  const int64_t now = esp_timer_get_time();
  if (s_pol.detecting) {
    if (s_pol.trialFrames >= kPolFramesOk) {
      const bool inv = plc_link::inverted();
      s_pol.detecting = false;
      s_pol.watchStartUs = now;
      s_pol.watchFrames = s_pol.watchBursts = 0;
      uint16_t saved = 0;
      const uint16_t want = inv ? 1 : 2;
      if (!nvs_util::loadU16("plc", "pol", &saved) || saved != want) nvs_util::saveU16("plc", "pol", want);
      printf("[PLC] polarity: %s (auto)\n", polName(inv));
      return;
    }
    if (now - s_pol.trialStartUs >= kPolTrialUs) {
      const bool inv = plc_link::inverted();
      // Quiet line (main board off): keep switching, but say nothing.
      if (s_pol.trialBursts)
        printf("[PLC] polarity: %s gave %d bursts, no valid frame in 3 s -> trying %s\n", polName(inv),
               s_pol.trialBursts, polName(!inv));
      polarityStartTrial(now, !inv);
    }
    return;
  }
  if (now - s_pol.watchStartUs >= kPolWatchUs) {
    if (s_pol.watchBursts > 0 && s_pol.watchFrames == 0) {
      const bool inv = plc_link::inverted();
      printf("[PLC] decode 0%% for 10 s (%d bursts) with %s: checking polarity again\n", s_pol.watchBursts,
             polName(inv));
      s_pol.detecting = true;
      polarityStartTrial(now, !inv);
    }
    s_pol.watchStartUs = now;
    s_pol.watchFrames = s_pol.watchBursts = 0;
  }
}

// Boot: the saved polarity first; none saved -> the RX idle level decides
// (LOW = inverted, HIGH = normal).
void polarityInit() {
  uint16_t saved = 0;
  bool inv;
  const char *why;
  if (nvs_util::loadU16("plc", "pol", &saved) && (saved == 1 || saved == 2)) {
    inv = saved == 1;
    why = "saved";
  } else {
    inv = plc_link::rxPinLevel() == 0;
    why = "RX idle level";
  }
  printf("[PLC] polarity: trying %s first (%s), checking frames\n", polName(inv), why);
  polarityStartTrial(esp_timer_get_time(), inv);
}

// ---- PLC timing measurement ("plctime", startTimingLog) ----
// AIM blocked (plc_window), "PLC" log tag at WARN and the 10 s health line
// held back while kTimingCycles bursts are recorded; nothing is printed in
// the PLC path until the end. One clock: esp_timer us.
// Byte stamps are taken when the UART reports a byte, i.e. at its stop bit:
// a burst's line start is about one byte (10 bits x 416.7 us = 4.2 ms) before
// its first stamp. Our reply: UART write call -> TX done.
constexpr int kTimingCycles = 50;
constexpr int64_t kByteUs = 4167;
constexpr int64_t kSettleUs = 1000 * 1000;  // an AIM frame in flight finishes first
struct TimingCycle {
  int64_t bStart, bEnd;  // burst line start (corrected) / last byte stamp
  int64_t tStart, tEnd;  // our reply (0 = no reply to this burst)
};
TimingCycle s_tc[kTimingCycles + 1];  // +1: the burst after the last reply closes its gap
int s_tcCount = 0;
bool s_tcOn = false;
bool s_tcPrintDue = false;
int64_t s_tcArmUs = 0;  // recording starts at this time
int s_tcBursts = 0, s_tcDecoded = 0, s_tcLate = 0;

bool timingRecording() { return s_tcOn && esp_timer_get_time() >= s_tcArmUs; }

struct GapStat {
  int64_t min = 0, max = 0, sum = 0;
  int n = 0;
  void add(int64_t v) {
    if (!n || v < min) min = v;
    if (!n || v > max) max = v;
    sum += v;
    n++;
  }
  void print(const char *name) const {
    if (n) printf("[PLC-T] %-40s min %7.2f  avg %7.2f  max %7.2f ms  (n=%d)\n", name, min / 1000.0,
                  sum / 1000.0 / n, max / 1000.0, n);
    else printf("[PLC-T] %-40s none\n", name);
  }
};

void timingPrint() {
  GapStat burstLen, toReply, replyLen, quiet, quietNoReply, cycle;
  int replies = 0;
  for (int i = 0; i < kTimingCycles; i++) {
    const TimingCycle &c = s_tc[i];
    const TimingCycle &nx = s_tc[i + 1];
    burstLen.add(c.bEnd - c.bStart);
    cycle.add(nx.bStart - c.bStart);
    if (c.tEnd) {
      replies++;
      toReply.add(c.tStart - c.bEnd);
      replyLen.add(c.tEnd - c.tStart);
      quiet.add(nx.bStart - c.tEnd);
    } else {
      quietNoReply.add(nx.bStart - c.bEnd);
    }
  }
  printf("[PLC-T] ---- PLC timing, AIM off, %d cycles (%d with our reply), %.1f s ----\n", kTimingCycles, replies,
         (s_tc[kTimingCycles].bStart - s_tc[0].bStart) / 1e6);
  burstLen.print("burst length (main)");
  toReply.print("burst end -> reply start");
  replyLen.print("reply length (ours)");
  quiet.print("reply end -> next burst start (quiet)");
  quietNoReply.print("burst end -> next burst (no reply)");
  cycle.print("burst -> burst (cycle)");
  const double pct = s_tcBursts ? 100.0 * s_tcDecoded / s_tcBursts : 0.0;
  printf("[PLC-T] health same period: %d/%d bursts decoded (%.1f%%), late replies skipped %d\n", s_tcDecoded,
         s_tcBursts, pct, s_tcLate);
  printf("[PLC-T] burst start = first byte stamp - %lld us (one byte). AIM back on.\n", (long long)kByteUs);
}

// Called at every burst end (before the reply to it).
void timingBurst(int64_t startUs, int64_t endUs, bool decoded) {
  if (!timingRecording()) return;
  if (s_tcCount < kTimingCycles + 1) s_tc[s_tcCount++] = {startUs - kByteUs, endUs, 0, 0};
  if (s_tcCount <= kTimingCycles) {  // health over the 50 measured cycles
    s_tcBursts++;
    if (decoded) s_tcDecoded++;
  }
  if (s_tcCount == kTimingCycles + 1) {  // the extra burst closes the last gap
    s_tcOn = false;
    s_tcPrintDue = true;  // printed after this burst's reply (poll), so the reply is not delayed
  }
}

void timingReply() {
  if (!timingRecording() || !s_tcCount) return;
  plc_link::lastTx(&s_tc[s_tcCount - 1].tStart, &s_tc[s_tcCount - 1].tEnd);
}

bool s_burstHadPoll = false;   // a frame we reply to arrived in the burst being received
bool s_repliedInBurst = false; // one reply per burst

// Lines produced while a reply is due are kept here and printed after the B5
// (a console printf blocks for ms and would push the reply out of the window).
char s_defer[1600];
int s_deferLen = 0;
void deferLog(const char *fmt, ...) {
  if (s_deferLen >= (int)sizeof(s_defer) - 1) return;
  va_list ap;
  va_start(ap, fmt);
  const int r = vsnprintf(s_defer + s_deferLen, sizeof(s_defer) - s_deferLen, fmt, ap);
  va_end(ap);
  if (r > 0) s_deferLen += r;
  if (s_deferLen > (int)sizeof(s_defer) - 1) s_deferLen = sizeof(s_defer) - 1;
}
void flushDeferred() {
  if (!s_deferLen) return;
  fputs(s_defer, stdout);
  s_deferLen = 0;
  s_defer[0] = 0;
}
int64_t s_lastFrameUs = 0;
bool s_burstFrameOk = false;  // a valid frame (any header) in the burst being received
int s_fieldDropped = 0;       // frames with good checksum but impossible fields (health line)
bool s_burstLog = kLogFrames; // every burst as hex + gaps (dev command "plcraw")

// Spec V3.2 section 2 field ranges. nullptr = fine.
const char *fieldError(const uint8_t *f) {
  switch (f[0]) {
    case PLC::D5:
      if (f[1] > 80) return "outdoor temp outside -20..60 C";
      if (f[3] > 99) return "CO2 low part over 99";
      if (f[4] & (PLC::RESV_ALARM | PLC::RESV_ERR)) return "reserved error bits 3-4";
      return nullptr;
    case PLC::E5: {
      if (f[1] != PLC::NO_CHANGE && ((f[1] & PLC::MODE_MASK_E5) >> 4) > 5) return "mode above 5";
      const uint8_t tm = f[2];
      if (tm != PLC::NO_CHANGE && tm != 1 && tm != 2 && tm != 3 && tm != 4 && tm != 10) return "time mode not 1/2/3/4/10";
      if ((tm == 3 || tm == 4) && f[3] != PLC::NO_CHANGE && f[3] > 24) return "reservation over 24 h";
      if (f[4] != 0) return "Data4 not 0";
      return nullptr;
    }
    case PLC::D6:
      if (f[1] & ~PLC::HEATER_RUN_D6 & 0xFF) return "Data1 bits other than heater";
      return nullptr;
    case PLC::D7:
      if (f[1] || f[2] || f[3] || f[4]) return "data not 0";
      return nullptr;
    case PLC::E7:
      if (f[1] || f[2] || f[4]) return "Data1/2/4 not 0";
      if (f[3] & 0xA0) return "Data3 bit 7 or 5";
      return nullptr;
    case PLC::D8:
      if (f[2] > 100) return "humidity over 100";
      return nullptr;
    case PLC::D9:
      if (f[4] > 100) return "humidity over 100";
      return nullptr;
    case kHeaderA5:  // mode numbers not in the spec: 1..8 accepted (3 / 4 / 7 / 8 stored, not used)
      if (f[1] < 1 || f[1] > 8) return "VSP mode not 1..8";
      for (int i = 2; i <= 4; i++)
        if (f[i] < 10 || f[i] > 110) return "VSP outside 10..110";
      return nullptr;
    case PLC::A6:
      if (f[1] != 1 && f[1] != 2 && f[1] != 5 && f[1] != 6) return "VSP mode not 1/2/5/6";
      for (int i = 2; i <= 4; i++)
        if (f[i] < 10 || f[i] > 110) return "VSP outside 10..110";
      return nullptr;
    default:
      return "unknown header";
  }
}

// State changes from MAIN apply only when the same value comes in two frames
// in a row (per field). Unconfirmed E5 fields become "no change" (0xFE), an
// unconfirmed D6 heater bit keeps its confirmed value; false = drop the frame
// (unconfirmed E7). The reply still goes out.
bool confirmTwice(uint8_t *f) {
  auto held = [&](const char *what, uint8_t v) {
    deferLog("[PLC] %02X %s %02X held until seen twice\n", f[0], what, v);
  };
  if (f[0] == PLC::E5) {
    static int prevD1 = -1;
    static int prevD3[11] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
    const int d1 = f[1];
    if (d1 != PLC::NO_CHANGE && d1 != prevD1) {
      held("Data1", f[1]);
      f[1] = PLC::NO_CHANGE;
    }
    prevD1 = d1;
    const uint8_t tm = f[2];
    if (tm >= 2 && tm <= 10 && tm != PLC::NO_CHANGE) {
      if (prevD3[tm] != f[3]) {
        prevD3[tm] = f[3];
        held(tm == 10 ? "function bits" : "time value", f[3]);
        f[2] = PLC::NO_CHANGE;
      }
    }
    return true;
  }
  if (f[0] == PLC::E7) {
    static int prev = -1;
    if (prev != f[3]) {
      prev = f[3];
      held("Data3", f[3]);
      return false;
    }
    return true;
  }
  if (f[0] == PLC::D6) {
    static int prevHeat = -1;
    static uint8_t confirmed = 0;
    const uint8_t heat = f[1] & PLC::HEATER_RUN_D6;
    if (heat != prevHeat) {
      if (prevHeat >= 0 || heat) held("heater bit", heat);
      prevHeat = heat;
      f[1] = (uint8_t)((f[1] & ~PLC::HEATER_RUN_D6) | confirmed);
    } else {
      confirmed = heat;
    }
    return true;
  }
  return true;
}

bool isKnownHeader(uint8_t h) {
  return h == PLC::D5 || h == PLC::E5 || h == PLC::D6 || h == PLC::D7 || h == PLC::E7 ||
         h == PLC::D8 || h == PLC::D9 || h == PLC::A6 || h == kHeaderA5;
}


// All PLC frame structs (d5e5b5/d6b6/d7e7b7/d8/b8/d9/a6/c5) share the same
// header/data1/data2/data3/data4/checksum field layout - these convert
// between that typed form and the raw 6-byte wire form by field, not by
// reinterpreting memory, so there's no struct-layout/padding assumption.
template <typename T>
T frameFromBytes(const uint8_t *raw) {
  T f;
  f.header = raw[0];
  f.data1 = raw[1];
  f.data2 = raw[2];
  f.data3 = raw[3];
  f.data4 = raw[4];
  f.checksum = raw[5];
  return f;
}

template <typename T>
void frameToBytes(const T &f, uint8_t *out6) {
  out6[0] = f.header;
  out6[1] = f.data1;
  out6[2] = f.data2;
  out6[3] = f.data3;
  out6[4] = f.data4;
  out6[5] = f.checksum;
}

bool s_mappedA5 = false;  // the frame being dispatched came in as A5 (logFrame says so)

void logFrame(const char *dir, const uint8_t *f) {
  if (!kLogFrames) return;
  deferLog("[PLC] %s %02X %02X %02X %02X %02X %02X%s\n", dir, f[0], f[1], f[2], f[3], f[4], f[5],
           s_mappedA5 ? " (received as A5, mapped to A6)" : "");
}

// Sliding 6-byte window on already-XOR'd bytes. Accept only an exact known
// header plus two's-complement checksum (all 6 bytes sum to 0). No 7E
// split, no header remap — those were UART-misread artifacts.

// 0xD5: outdoor temp (Data1-20), CO2 (Data2*100+Data3), error flags (Data4)
void handleD5(const PLC::d5e5b5 &f) {
  s_snap.hasD5 = true;
  s_snap.outdoorTempC = (int)f.data1 - 20;
  s_snap.outdoorCo2Ppm = (int)f.data2 * 100 + (int)f.data3;
  s_snap.d5ErrorFlags = f.data4;
}

// 0xE5: Data1 mode/fan-speed/bypass/auto/lock bits (NO_CHANGE = leave
// cached values alone); Data2 time-mode cycle, Data3 time value or (when
// Data2==TM_FUNCTION) the function-code bits.
void handleE5(const PLC::d5e5b5 &f) {
  s_snap.hasE5 = true;
  uint8_t d1 = f.data1;
  if (d1 != PLC::NO_CHANGE) {
    s_snap.bypass = (d1 & PLC::BYPASS_E5) != 0;
    s_snap.mode = (uint8_t)((d1 & PLC::MODE_MASK_E5) >> 4);
    s_snap.autoMode = (d1 & PLC::AUTO_E5) != 0;
    s_snap.locked = (d1 & PLC::LOCK_E5) != 0;
    s_snap.fanSpeed = (uint8_t)(d1 & PLC::FAN_MASK_E5);
  }
  uint8_t d2 = f.data2;
  if (d2 != PLC::NO_CHANGE) {
    s_snap.timeMode = d2;
    uint8_t d3 = f.data3;
    if (d2 == PLC::TM_FUNCTION) {
      s_snap.fireAlarm = (d3 & PLC::FIRE_E5) != 0;
      s_snap.heatEnabled = (d3 & PLC::HEAT_E5) != 0;
      s_snap.dustRemoval = (d3 & PLC::DUST_REMOVE_E5) != 0;
      s_snap.cleanMode = (d3 & PLC::CLEAN_E5) != 0;
      s_snap.heaterRunning = (d3 & PLC::HEATER_RUN_E5) != 0;
      s_snap.sleepMode = (d3 & PLC::SLEEP_E5) != 0;
      s_snap.bathInterlock = (d3 & PLC::BATH_E5) != 0;
      s_snap.hoodInterlock = (d3 & PLC::HOOD_E5) != 0;
    } else if (d3 != PLC::NO_CHANGE) {
      s_snap.timeValue = d3;
    }
  }
}

// 0xD6: heater running bit + filter wear
void handleD6(const PLC::d6b6 &f) {
  s_snap.hasD6 = true;
  s_snap.heaterRunning = (f.data1 & PLC::HEATER_RUN_D6) != 0;
  s_snap.filterRemainingHoursX100 = f.data2;
  s_snap.filterUsagePercentHi = f.data3;
  s_snap.filterUsagePercentLo = f.data4;
}

// 0xD7 (status) / 0xE7 (control): same Data3 bit layout either way.
void handleD7E7(const PLC::d7e7b7 &f) {
  s_snap.hasD7 = true;
  uint8_t d3 = f.data3;
  s_snap.heaterEnabled = (d3 & PLC::HEATER_CTRL_D7) != 0;
  s_snap.cleanMode = (d3 & PLC::CLEAN_D7) != 0;
  s_snap.exhaustMode = (d3 & PLC::EXHAUST_D7) != 0;
  s_snap.supplyMode = (d3 & PLC::SUPPLY_D7) != 0;
  s_snap.sleepMode = (d3 & PLC::SLEEP_D7) != 0;
  s_snap.d7Auto = (d3 & PLC::AUTO_D7) != 0;
}

// 0xD8: indoor temp (sign-magnitude), humidity, PM2.5, PM10. No named bit
// constants for the sign-magnitude split in the provider's pattern - kept
// as literal masks here, same as they left it.
void handleD8(const PLC::d8 &f) {
  s_snap.hasD8 = true;
  uint8_t d1 = f.data1;
  int mag = d1 & 0x7F;
  s_snap.indoorTempC = (d1 & 0x80) ? -mag : mag;
  s_snap.indoorHumidityPct = f.data2;
  s_snap.pm25 = f.data3;
  s_snap.pm10 = f.data4;
}

// 0xD9: TVOC (16-bit), temp (Data3-20), humidity (Data4)
void handleD9(const PLC::d9 &f) {
  s_snap.hasD9 = true;
  s_snap.tvoc = ((int)f.data1 << 8) | f.data2;
  s_snap.d9TempC = (int)f.data3 - 20;
  s_snap.d9HumidityPct = f.data4;
}

// 0xA6: VSP control curve - informational, this board doesn't drive fan
// motors directly.
void handleA6(const PLC::a6 &f) {
  s_snap.hasA6 = true;
  s_snap.vspMode = f.data1;
  s_snap.vspLowX2 = f.data2;
  s_snap.vspMidX2 = f.data3;
  s_snap.vspHighX2 = f.data4;
}

// The reply content comes from RcController (onPlcReplyDue), built at the
// reply moment so it carries the latest state, including an E5 just applied.
// MAIN cycle (log / health line only): median of the last 8 start-to-start
// intervals of bursts that held a valid frame.
int64_t s_cycleSamples[8] = {};
int s_cycleN = 0, s_cycleIdx = 0;
int64_t s_lastFrameBurstUs = 0;
int64_t s_cycleUs = 0;

void cycleBurst(int64_t realStartUs) {
  if (s_lastFrameBurstUs) {
    const int64_t d = realStartUs - s_lastFrameBurstUs;
    if (d > 200 * 1000 && d < 3000 * 1000) {
      s_cycleSamples[s_cycleIdx] = d;
      s_cycleIdx = (s_cycleIdx + 1) % 8;
      if (s_cycleN < 8) s_cycleN++;
    }
  }
  s_lastFrameBurstUs = realStartUs;
  if (s_cycleN < 3) return;
  int64_t v[8];
  for (int i = 0; i < s_cycleN; i++) v[i] = s_cycleSamples[i];
  for (int i = 1; i < s_cycleN; i++)
    for (int k = i; k > 0 && v[k] < v[k - 1]; k--) std::swap(v[k], v[k - 1]);
  const int64_t med = v[s_cycleN / 2];
  if (s_cycleUs == 0) printf("[PLC] MAIN period ~%lld ms start to start (spec 300 ms)\n", (long long)(med / 1000));
  s_cycleUs = med;
}

// Reply to a complete frame: wait for frameStart + 160 ms, send unless it is
// past frameStart + 172 ms, then print everything held back.
void replyNow(const uint8_t *rx, int64_t frameStartUs) {
  const int64_t from = frameStartUs + kReplyFromUs;
  const int64_t latest = frameStartUs + kReplyLatestUs;
  int64_t now = esp_timer_get_time();
  if (now < from) {
    const TickType_t ticks = (TickType_t)((from - now) / 1000 / portTICK_PERIOD_MS);
    if (ticks > 0) vTaskDelay(ticks);  // wakes at most 1 tick early; the spin below finishes it
    while (esp_timer_get_time() < from) {
    }
  }
  uint8_t out[6];
  const bool have = onPlcReplyDue(rx[0], out);
  now = esp_timer_get_time();
  if (now > latest) {
    plc_window::slotAt(from + 6 * kByteUs);  // the AIM side skips this cycle too (start window)
    s_lateSkipped++;
    if (timingRecording()) s_tcLate++;
    flushDeferred();
    LOGI("%02X RX: %s", rx[0], PlcService::toHex(rx, 6).c_str());
    printf("[PLC] reply to %02X SKIPPED: %.1f ms after frame start, %.1f ms past the %lld ms limit\n", rx[0],
           (now - frameStartUs) / 1000.0, (now - latest) / 1000.0, (long long)(kReplyLatestUs / 1000));
    return;
  }
  if (!have) {
    plc_window::slotAt(from + 6 * kByteUs);  // nothing to send: the slot still comes
    flushDeferred();
    LOGI("%02X RX: %s", rx[0], PlcService::toHex(rx, 6).c_str());
    return;
  }
  const bool ok = plc_link::sendBytes(out, sizeof(out));
  timingReply();
#if RC_DEV_TOOLS
  if (ok) dev_timing::sent(out);  // "[DEV] ctrl B5 sent: key +.. ms" (dev/dev_timing.h)
#endif
  // ---- everything below is after the B5 is on the line ----
  int64_t txStart, txEnd;
  plc_link::lastTx(&txStart, &txEnd);
  flushDeferred();
  LOGI("%02X RX: %s", rx[0], PlcService::toHex(rx, 6).c_str());
  if (kLogFrames)
    printf("[PLC] reply to %02X at %.1f ms after frame start (window 160..172)\n", rx[0],
           (txStart - frameStartUs) / 1000.0);
  if (ok) {
    if (kLogFrames) LOGI("%02X TX: %s", out[0], PlcService::toHex(out, sizeof(out)).c_str());
  } else {
    LOGW("%02X TX FAIL: %s", out[0], PlcService::toHex(out, sizeof(out)).c_str());
  }
}

void dispatchFrame(const uint8_t *f) {
  logFrame("RX ->", f);
  switch (f[0]) {
    case PLC::D5:
      handleD5(frameFromBytes<PLC::d5e5b5>(f));
      break;
    case PLC::E5:
      handleE5(frameFromBytes<PLC::d5e5b5>(f));
      break;
    case PLC::D6:
      handleD6(frameFromBytes<PLC::d6b6>(f));
      break;
    case PLC::D7:
    case PLC::E7:
      handleD7E7(frameFromBytes<PLC::d7e7b7>(f));
      break;
    case PLC::D8:
      handleD8(frameFromBytes<PLC::d8>(f));
      break;
    case PLC::D9:
      handleD9(frameFromBytes<PLC::d9>(f));
      break;
    case PLC::A6:
      handleA6(frameFromBytes<PLC::a6>(f));
      break;
    default:
      break;
  }
  onPlcFrame(f);
}

bool isPollHeader(uint8_t h) {
  return h == PLC::D5 || h == PLC::E5 || h == PLC::D6 || h == PLC::D7 || h == PLC::E7;
}

// ts = stop-bit timestamp of b. A frame is complete at its 6th byte with a
// valid checksum and fields; the reply is sent from here (replyNow).
void onPlcByte(uint8_t b, int64_t ts, size_t burstIdx) {
  static uint8_t win[6];
  static int64_t tsWin[6];
  static int have = 0;
  memmove(win, win + 1, 5);
  memmove(tsWin, tsWin + 1, 5 * sizeof(tsWin[0]));
  win[5] = b;
  tsWin[5] = ts;
  if (have < 6) {
    have++;
    if (have < 6) return;
  }

  uint8_t sum = 0;
  for (int i = 0; i < 6; i++) sum = (uint8_t)(sum + win[i]);
  if (sum != 0) return;
  // Polarity: the first 6 bytes of a burst with a good checksum, any header.
  const bool burstHead = burstIdx == 5;
  if (burstHead) polarityFrame();
  if (!isKnownHeader(win[0])) {
    if (burstHead) {
      s_lastFrameUs = esp_timer_get_time();  // the ERV is talking, only in a frame we don't know
      deferLog("[PLC] unknown frame %02X %02X %02X %02X %02X %02X (checksum OK, not used)\n", win[0], win[1],
               win[2], win[3], win[4], win[5]);
      flushDeferred();
    }
    return;
  }
  if (const char *why = fieldError(win)) {
    s_fieldDropped++;  // keep sliding: a real frame may start inside this window
    if (s_burstLog) deferLog("[PLC] %02X dropped (%s): %02X %02X %02X %02X %02X %02X\n", win[0], why, win[0], win[1],
                             win[2], win[3], win[4], win[5]);
    return;
  }

  const int64_t frameStartUs = tsWin[0] - kByteUs;
  if (kLogFrames) {
    deferLog("[PLC] FRAME OK: %02X %02X %02X %02X %02X %02X\n", win[0], win[1], win[2], win[3], win[4], win[5]);
    if (win[0] == PLC::D5)
      deferLog("[PLC] MAIN D5 outdoor=%dC co2=%d\n", (int)win[1] - 20, (int)win[2] * 100 + (int)win[3]);
    else if (win[0] == PLC::E5)
      deferLog("[PLC] MAIN E5 d1=%02X (control poll)\n", win[1]);
  }
  s_lastFrameUs = esp_timer_get_time();
  s_burstFrameOk = true;
  if (!burstHead) polarityFrame();
  uint8_t rx[6], f[6];
  memcpy(rx, win, sizeof(rx));
  memcpy(f, win, sizeof(f));
  have = 0;
  if (f[0] == kHeaderA5) {  // handed on as A6 (same layout, spec header)
    const bool used = f[1] == 1 || f[1] == 2 || f[1] == 5 || f[1] == 6;
    f[0] = PLC::A6;
    f[5] = (uint8_t)(0x100 - (uint8_t)(f[0] + f[1] + f[2] + f[3] + f[4]));
    deferLog("[PLC] A5 VSP mode %u: %.2f / %.2f / %.2f V. ERV sent A5; mapped to A6 internally (checksum %02X -> "
             "%02X)%s\n", f[1], f[2] / 20.0, f[3] / 20.0, f[4] / 20.0, rx[5], f[5],
             used ? "" : "; mode not in the A6 list (1, 2, 5, 6): stored, not used");
    s_mappedA5 = true;
  }
  const bool apply = !kConfirmTwice || confirmTwice(f);
  const bool reply = isPollHeader(rx[0]) && !s_repliedInBurst;
  // Control frames change what the reply reports (B5 / B7 carry the new
  // state), so they are applied first; status / sensor frames after the reply.
  const bool control = rx[0] == PLC::E5 || rx[0] == PLC::E7;
  if (apply && control) dispatchFrame(f);
  if (isPollHeader(rx[0])) s_burstHadPoll = true;
  if (reply) {
    s_repliedInBurst = true;
    replyNow(rx, frameStartUs);
  }
  if (apply && !control) dispatchFrame(f);
  s_mappedA5 = false;
  if (!reply) flushDeferred();
}

// Prints each byte with the gap (us) since the previous byte in this burst,
// so a scope capture of the same window can be lined up against it. At
// 2400 baud one byte (start+8+stop) is ~4167us - gaps that aren't roughly a
// multiple of that point at missed/spurious edges rather than real framing.
// gapUs = quiet line before this burst (previous last byte end -> this first
// byte start); periodUs = start to start, the spec's cycle (300 ms in 1.3).
void logBurstTiming(const uint8_t *burst, const int64_t *gaps, size_t n, int64_t gapUs, int64_t periodUs,
                    int64_t durUs) {
  if (!s_burstLog) return;
  static char line[2200];
  const bool inv = plc_link::inverted();
  const uint8_t x = inv ? 0xFF : 0x00;  // burst[] is after this XOR; received byte is before it
  int pos = snprintf(line, sizeof(line), "[PLC] burst %s len=%u period=%lldms gap=%lldms frame=%lldms %s received:",
                     s_burstFrameOk ? "OK" : "FAIL", (unsigned)n, (long long)(periodUs / 1000),
                     (long long)(gapUs / 1000), (long long)(durUs / 1000), inv ? "inverted" : "normal");
  for (size_t i = 0; i < n && pos < (int)sizeof(line) - 24; i++)
    pos += snprintf(line + pos, sizeof(line) - pos, " %02X(+%lldus)", (uint8_t)(burst[i] ^ x), (long long)gaps[i]);
  if (inv) {  // protocol bytes, after XOR 0xFF
    pos += snprintf(line + pos, sizeof(line) - pos, " | inverted:");
    for (size_t i = 0; i < n && pos < (int)sizeof(line) - 24; i++)
      pos += snprintf(line + pos, sizeof(line) - pos, " %02X(+%lldus)", burst[i], (long long)gaps[i]);
  }
  printf("%s\n", line);
}

// Diagnostic only, protocol-provider-requested: cumulative count of bytes
// that made it into a burst[] array in poll() below, printed alongside
// plc_link::uartBytesReadCount() at every burst dump. If the two cumulative
// totals track together, our own ring/burst pipeline isn't the one losing
// bytes - whatever's missing never reached the UART peripheral in the first
// place (a real line/hardware issue). If plc_link's count runs meaningfully
// ahead of this one, bytes are reaching the driver but getting lost or
// misplaced somewhere in our own ring buffer or burst grouping - our bug.
uint32_t s_burstBytesLogged = 0;

// Objective before/after metric for hardware changes (e.g. R46 150K->82K):
// what fraction of bursts actually decode to a known frame, over a rolling
// window - printed periodically so two test runs can be compared by a
// number instead of eyeballing scrollback.
void recordBurstHealth(bool decoded) {
  static int total = 0;
  static int ok = 0;
  static int64_t windowStartUs = 0;
  constexpr int64_t kWindowUs = 10 * 1000 * 1000; // 10s

  int64_t now = esp_timer_get_time();
  if (windowStartUs == 0) windowStartUs = now;

  total++;
  if (decoded) ok++;

  if (now - windowStartUs >= kWindowUs && !s_tcOn) {  // held back during "plctime"
    double pct = total > 0 ? (100.0 * ok / total) : 0.0;
    char aim[200];
    plc_window::takeStats(aim, sizeof(aim));  // AIM timing in the same line (before / after compare)
    printf("[PLC] health: %d/%d bursts decoded (%.1f%%) last %llds, late replies skipped %d, fields dropped %d, "
           "period %lld ms (start to start)%s\n", ok, total, pct, (long long)((now - windowStartUs) / 1000000), s_lateSkipped,
           s_fieldDropped, (long long)(s_cycleUs / 1000), aim);
    s_lateSkipped = 0;
    s_fieldDropped = 0;
    total = 0;
    ok = 0;
    windowStartUs = now;
  }
}

} // namespace

void init() {
  plc_window::init();
  polarityInit();
  printf("[PLC] replies from RcController state; reply 160..172 ms after MAIN frame start, at its 6th byte (spec 1.3); "
         "TX polarity = RX polarity\n");
}

uint32_t plcMsSinceLastFrame() {
  return (uint32_t)((esp_timer_get_time() - s_lastFrameUs) / 1000);
}

void poll() {
  static uint8_t burst[128];
  static int64_t gaps[128];
  static size_t n = 0;
  static int64_t lastRealUs = 0;
  static int64_t burstStartUs = 0;
  static int64_t prevEndUs = 0;
  constexpr int64_t kGapUs = kBurstGapUs;

  auto dumpRaw = [&]() {
    if (n == 0) return;
    int64_t durUs = lastRealUs - burstStartUs;
    int64_t sinceUs = (prevEndUs == 0) ? 0 : (burstStartUs - prevEndUs);
    flushDeferred();
    static int64_t prevStartUs = 0;
    const int64_t gapUs = (prevEndUs == 0) ? 0 : (burstStartUs - kByteUs - prevEndUs);
    const int64_t periodUs = (prevStartUs == 0) ? 0 : (burstStartUs - prevStartUs);
    prevStartUs = burstStartUs;
    (void)sinceUs;
    logBurstTiming(burst, gaps, n, gapUs, periodUs, durUs);
    if (s_burstFrameOk) cycleBurst(burstStartUs - kByteUs);
    const bool gotPoll = s_burstHadPoll;
    timingBurst(burstStartUs, lastRealUs, gotPoll);
    recordBurstHealth(s_burstFrameOk);
    s_burstFrameOk = false;
    s_burstHadPoll = false;
    s_repliedInBurst = false;
    if (s_tcPrintDue) {
      s_tcPrintDue = false;
      timingPrint();
      esp_log_level_set("PLC", ESP_LOG_INFO);
      plc_window::setAimBlocked(false);
    }
    if (kLogFrames) {
      printf("[DIAG] uart_fifo_bytes=%u burst_logged=%u (cumulative, diff=%d)\n",
             (unsigned)plc_link::uartBytesReadCount(), (unsigned)s_burstBytesLogged,
             (int)(plc_link::uartBytesReadCount() - s_burstBytesLogged));
    }
    plc_window::burstSeen(lastRealUs);  // PLC sync for the AIM side
    // Any burst, also one that failed to decode, anchors an AIM slot where our
    // reply would end (user 2026-12-22); a real reply announces its own end.
    if (!gotPoll) plc_window::slotAt(burstStartUs - kByteUs + kReplyFromUs + 6 * kByteUs);
    polarityBurst();
    prevEndUs = lastRealUs;
    n = 0;
  };

  uint8_t b;
  int64_t ts;
  while (plc_link::readTimedByte(&b, &ts)) {
    if (n > 0 && ts - lastRealUs > kGapUs) dumpRaw();
    if (n == 0) burstStartUs = ts;
    gaps[n] = (n == 0) ? 0 : (ts - lastRealUs);
    lastRealUs = ts;
    if (n >= sizeof(burst)) dumpRaw();
    burst[n++] = b;
    s_burstBytesLogged++;
    onPlcByte(b, ts, n - 1);
  }

  if (n > 0 && esp_timer_get_time() - lastRealUs > kGapUs) dumpRaw();
  polarityTick();
}

const Snapshot &snapshot() { return s_snap; }

void setBurstLog(bool on) {
  s_burstLog = on;
  printf("[PLC] burst log %s\n", on ? "on" : "off");
}

bool burstLog() { return s_burstLog; }

void startTimingLog() {
  if (s_tcOn) return;
  printf("[PLC-T] plctime: AIM off, PLC logs off, %d cycles from now + 1 s (results at the end)\n", kTimingCycles);
  plc_window::setAimBlocked(true);
  esp_log_level_set("PLC", ESP_LOG_WARN);  // no per-burst "PLC: D5 RX" lines meanwhile
  s_tcCount = s_tcBursts = s_tcDecoded = s_tcLate = 0;
  s_tcArmUs = esp_timer_get_time() + kSettleUs;
  s_tcOn = true;
}

} // namespace plc_protocol
