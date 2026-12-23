/*
 * Interactive PC firmware UI simulator for CendoriRC.
 * Runs the real LVGL dashboards (A/B/C/Samsung) + Settings screen with the
 * exact physical 8-button dispatch from src/main.cpp.
 *
 * Protocol (stdin lines -> stdout "FRAME <json>\n" + 768000 raw RGB565 bytes):
 *   INIT
 *   TAP  <Power|Setting|Left|Up|Down|Right|Ok|Back>
 *   OPEN_TIMER          (settings > 예약 설정 타이머, RC 상태는 유지)
 *   SLEEP_END           (8시간 취침 만료와 같은 종료 + 안내 토스트)
 *   DOWN <Power|Setting|Left|Up|Down|Right|Ok|Back>
 *   UP   <Power|Setting|Left|Up|Down|Right|Ok|Back>
 *   TICK
 *   AC_LINK <0|1>
 *   QUIT
 */
#include <fcntl.h>
#include <io.h>
#include <math.h>
#include <stdint.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <chrono>
#include <map>
#include <string>

#include "rc/RcConfig.h"

#include <lvgl.h>

#include "aim/AcController.h"
#include "io/sensors.h"
#include "io/touch_buttons.h"
#include "net/WifiController.h"
#include "port/nvs_util.h"
#include "rc/RcCaps.h"
#include "rc/RcController.h"
#include "rc/RcDto.h"
#include "sched/WeeklyScheduler.h"
#include "ui/fonts/ui_fonts.h"
#include "ui/ui_alarm.h"
#include "ui/ui_dashboard_chrome.h"
#include "ui/ui_format.h"
#include "ui/ui_lang.h"
#include "ui/ui_main_screen.h"
#include "ui/ui_main_screen_samsung.h"
#include "ui/ui_main_screen_v2.h"
#include "ui/ui_main_screen_v3.h"
#include "ui/ui_settings_screen.h"
#include "ui/ui_theme.h"
#include "drafts/ui_draft_clean.h"
#include "drafts/ui_draft_clock.h"

extern "C" {
LV_IMG_DECLARE(sleep_bed_clock);
}

using ui_lang::tr;

static uint32_t millis() {
  using namespace std::chrono;
  static const auto t0 = steady_clock::now();
  return (uint32_t)duration_cast<milliseconds>(steady_clock::now() - t0).count();
}

// ============================================================================
// 1. Mutable hardware / controller stubs (realistic in-memory state)
// ============================================================================

namespace ui_lang {
static Lang s_lang = Lang::Ko;
void load() {}
Lang get() { return s_lang; }
bool set(Lang l) {
  if (l == s_lang) return false;
  s_lang = l;
  return true;
}
}  // namespace ui_lang

namespace touch {
static bool s_pressed[(int)Button::Count] = {};
bool isPressed(Button b) {
  const int i = (int)b;
  return i >= 0 && i < (int)Button::Count ? s_pressed[i] : false;
}
void discard(Button) {}
}  // namespace touch

namespace rc_caps {
static bool s_bypass = true;
static bool s_clean = true;
void load() {}
bool bypass() { return s_bypass; }
bool clean() { return s_clean; }
void set(bool b, bool c) {
  s_bypass = b;
  s_clean = c;
}
bool modeAllowed(RC::UiMode m) {
  if (m == RC::UI_BYPASS || m == RC::UI_BP_POSITIVE || m == RC::UI_BP_NEGATIVE) return s_bypass;
  if (m == RC::UI_CLEAN) return s_clean;
  return true;
}
}  // namespace rc_caps

namespace nvs_util {
static std::map<std::string, uint16_t> s_u16;
static std::map<std::string, uint32_t> s_u32;
static std::string keyOf(const char *ns, const char *k) { return std::string(ns) + "/" + k; }
bool loadBlob(const char *, const char *, void *, size_t) { return false; }
bool saveBlob(const char *, const char *, const void *, size_t) { return true; }
bool loadU16(const char *ns, const char *key, uint16_t *out) {
  auto it = s_u16.find(keyOf(ns, key));
  if (it == s_u16.end()) return false;
  *out = it->second;
  return true;
}
bool saveU16(const char *ns, const char *key, uint16_t v) {
  s_u16[keyOf(ns, key)] = v;
  return true;
}
bool loadU32(const char *ns, const char *key, uint32_t *out) {
  auto it = s_u32.find(keyOf(ns, key));
  if (it == s_u32.end()) return false;
  *out = it->second;
  return true;
}
bool saveU32(const char *ns, const char *key, uint32_t v) {
  s_u32[keyOf(ns, key)] = v;
  return true;
}
}  // namespace nvs_util

namespace sensors {
static int s_y = 2026, s_mo = 12, s_d = 16, s_h = 15, s_mi = 30;
bool hasRtc() { return true; }
bool setRtcTime(int y, int mo, int d, int h, int mi, int) {
  s_y = y;
  s_mo = mo;
  s_d = d;
  s_h = h;
  s_mi = mi;
  return true;
}
int getYear() { return s_y; }
int getMonth() { return s_mo; }
int getDay() { return s_d; }
int getHour24() { return s_h; }
int getMinute() { return s_mi; }
bool hasTemp() { return true; }
float getTempC() { return 23.5f; }
float getHumidityPct() { return 44.0f; }
bool hasCo2() { return true; }
int getCo2Ppm() { return 620; }
bool hasVocRaw() { return true; }
int getVocIndex() { return 110; }
int getTvocUg() { return 210; }
int getTvocPpb() { return 95; }
bool hasCo() { return true; }
int getCoMilliVolts() { return 30; }
float getCoPpm() { return 2.0f; }
bool hasPm() { return true; }
int getPm1Ug() { return 9; }
int getPm25Ug() { return 14; }
int getPm10Ug() { return 18; }
}  // namespace sensors

namespace weekly_scheduler {
static sched::Entry s_entries[sched::kEntries] = {};
void init() {}
void tick() {}
const sched::Entry &entry(int i) {
  if (i < 0 || i >= sched::kEntries) i = 0;
  return s_entries[i];
}
void setEntry(int i, const sched::Entry &e) {
  if (i >= 0 && i < sched::kEntries) s_entries[i] = e;
}
}  // namespace weekly_scheduler

// ---- Mock AcController ------------------------------------------------------

static aim::AcState s_ac;
static bool s_acDirty = true;

static void init_mock_ac() {
  s_ac = {};
  s_ac.link = aim::Link::Ok;
  s_ac.everValid = true;
  s_ac.validMask = 0x1FFFFu;
  s_ac.reg[aim::R_COMM] = 0;
  s_ac.reg[aim::R_POWER] = 1;
  s_ac.reg[aim::R_MODE] = (uint16_t)aim::Mode::Auto;
  s_ac.reg[aim::R_FAN] = 0;
  s_ac.reg[aim::R_SET] = 240;
  s_ac.reg[aim::R_ROOM] = 232;
  s_ac.reg[aim::R_SWING] = 0;
  s_ac.reg[aim::R_PURIFY] = 0;
  s_ac.reg[aim::R_REMOTE] = 1;
  s_ac.reg[aim::R_FILTER] = 0;
  s_ac.reg[aim::R_ERROR] = 0;
  s_acDirty = true;
}

AcController &AcController::instance() {
  static AcController s;
  return s;
}
void AcController::init() { m_active = true; }
void AcController::setLinkMode(LinkMode m) {
  m_cfg.mode = (uint8_t)m;
  m_active = (m != LinkMode::Off);
  s_ac.link = m_active ? aim::Link::Ok : aim::Link::Off;
  s_acDirty = true;
}
const char *AcController::linkModeName(LinkMode m) {
  switch (m) {
    case LinkMode::Auto: return "AUTO";
    case LinkMode::On: return "ON";
    default: return "OFF";
  }
}
bool AcController::setAddress(uint8_t addr) {
  if (addr < 1 || addr > 15) return false;
  m_cfg.addr = addr;
  return true;
}
void AcController::setFeatures(bool swing, bool purify) {
  m_cfg.swing = swing ? 1 : 0;
  m_cfg.purify = purify ? 1 : 0;
}
aim::AcState AcController::snapshot() { return s_ac; }
uint32_t AcController::takeEvents() {
  if (!s_acDirty) return 0;
  s_acDirty = false;
  return 1;
}
aim::Stats AcController::stats() {
  aim::Stats st = {};
  st.requests = 128;
  st.ok = 128;
  return st;
}
// ---- Command trace (scenario tests: tools/ui_preview/scenarios.py) -----------
// Every control command the UI sends to the ERV / AC is recorded; the next FRAME
// line carries them ("cmds") and clears the list.
#include <string>
#include <vector>
static std::vector<std::string> s_cmds;
static void simCmd(const char *fmt, ...) {
  char buf[96];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof(buf), fmt, ap);
  va_end(ap);
  s_cmds.push_back(buf);  // no stderr print: the server never reads that pipe
}

aim::Result AcController::setPower(bool on, aim::Source) {
  simCmd("AC power %d", on ? 1 : 0);
  s_ac.reg[aim::R_POWER] = on ? 1 : 0;
  s_acDirty = true;
  return aim::Result::Ok;
}
aim::Result AcController::setMode(aim::Mode m, aim::Source) {
  simCmd("AC mode %d", (int)m);
  s_ac.reg[aim::R_MODE] = (uint16_t)m;
  if (m == aim::Mode::Auto) s_ac.reg[aim::R_FAN] = 0;
  else if (s_ac.reg[aim::R_FAN] == 0) s_ac.reg[aim::R_FAN] = 1;
  s_acDirty = true;
  return aim::Result::Ok;
}
aim::Result AcController::setTempX10(int t, aim::Source) {
  simCmd("AC set %d", t);
  s_ac.reg[aim::R_SET] = (uint16_t)t;
  s_acDirty = true;
  return aim::Result::Ok;
}
aim::Result AcController::setFan(uint8_t fan, aim::Source) {
  simCmd("AC fan %d", fan);
  s_ac.reg[aim::R_FAN] = fan;
  s_acDirty = true;
  return aim::Result::Ok;
}
aim::Result AcController::setSwing(bool on) {
  simCmd("AC swing %d", on ? 1 : 0);
  s_ac.reg[aim::R_SWING] = on ? 1 : 0;
  s_acDirty = true;
  return aim::Result::Ok;
}
aim::Result AcController::setPurify(bool on) {
  simCmd("AC purify %d", on ? 1 : 0);
  s_ac.reg[aim::R_PURIFY] = on ? 1 : 0;
  s_acDirty = true;
  return aim::Result::Ok;
}
aim::Result AcController::clearFilterAlarm() {
  s_ac.reg[aim::R_FILTER] = 0;
  s_acDirty = true;
  return aim::Result::Ok;
}
aim::Result AcController::setRemoteAllowed(bool allowed) {
  s_ac.reg[aim::R_REMOTE] = allowed ? 1 : 0;
  s_acDirty = true;
  return aim::Result::Ok;
}
aim::Result AcController::setBuzzer(bool) { return aim::Result::Ok; }
uint32_t AcController::powerGuardLeftMs(bool) { return 0; }
bool AcController::requestTest() { return true; }
bool AcController::testBusy() { return false; }
void AcController::testRows(aim::TestRow out[aim::REG_COUNT]) {
  for (int i = 0; i < aim::REG_COUNT; i++) {
    out[i].fc = 3;
    out[i].status = modbus::Status::Ok;
    out[i].exc = 0;
    out[i].value = s_ac.reg[i];
  }
}
int AcController::errorHistory(AcErrorRecord *, int) { return 0; }
void AcController::clearErrorHistory() {}

// ---- Mock RcController ------------------------------------------------------

static RcDto s_rc;
static bool s_rcDirty = true;
static bool s_dashStale = false;
static bool s_resvActive = false;
static bool s_resvStart = false;
static uint32_t s_resvDueMs = 0;
static int s_resvFired = 0;
static bool s_backlightDim = false;

static bool simLockedOut(bool unlocking) { return s_rc.ahuLock && !unlocking; }

static bool parseVspStr(const std::string &s, uint8_t &out) {
  if (s.empty()) return false;
  char *end = nullptr;
  const float v = strtof(s.c_str(), &end);
  if (end == s.c_str() || *end != '\0') return false;
  const long u = (long)(v * 20.0f + (v >= 0 ? 0.5f : -0.5f));
  if (u <= RC::VSP_MIN || u >= RC::VSP_MAX) return false;
  out = (uint8_t)u;
  return true;
}

static bool setVspTable(bool bypass, const std::string *volts) {
  uint8_t u[6];
  for (int i = 0; i < 6; i++) {
    const int level = 2 - i % 3;
    if (!parseVspStr(volts[i], u[i]) || !RC::vspInLevel(level, u[i])) return false;
  }
  if (simLockedOut(false)) return false;
  uint8_t *eL = bypass ? &s_rc.vspBpExhaustL : &s_rc.vspExhaustL;
  uint8_t *eM = bypass ? &s_rc.vspBpExhaustM : &s_rc.vspExhaustM;
  uint8_t *eH = bypass ? &s_rc.vspBpExhaustH : &s_rc.vspExhaustH;
  uint8_t *sL = bypass ? &s_rc.vspBpSupplyL : &s_rc.vspSupplyL;
  uint8_t *sM = bypass ? &s_rc.vspBpSupplyM : &s_rc.vspSupplyM;
  uint8_t *sH = bypass ? &s_rc.vspBpSupplyH : &s_rc.vspSupplyH;
  *eH = u[0];
  *eM = u[1];
  *eL = u[2];
  *sH = u[3];
  *sM = u[4];
  *sL = u[5];
  s_rcDirty = true;
  return true;
}

static void simArmReserve(uint16_t minutes) {
  s_resvActive = true;
  s_resvStart = s_rc.mode == RC::START_RESERVE;
  s_resvDueMs = millis() + (uint32_t)minutes * 60000u;
}

static void simTickReserve() {
  const bool reserved = s_rc.mode == (s_resvStart ? RC::START_RESERVE : RC::STOP_RESERVE);
  if (!s_resvActive || !reserved) {
    s_resvActive = false;
    return;
  }
  if ((int32_t)(s_resvDueMs - millis()) > 0) {
    s_rcDirty = true;
    return;
  }
  s_resvActive = false;
  if (s_resvStart) {
    s_rc.mode = RC::RUN;
    if (s_rc.volume == 0) s_rc.volume = 1;
    s_resvFired = 1;
  } else {
    s_rc.mode = RC::STOP;
    s_resvFired = 2;
  }
  s_rcDirty = true;
}

static void init_mock_rc() {
  s_rc = {};
  s_rc.deviceId = 1;
  s_rc.mode = RC::RUN;
  s_rc.volume = 1;
  s_rc.autoVolume = 1;
  s_rc.aiVolume = 1;
  s_rc.filterInit = 20;
  s_rc.filterRemain = 19;
  s_rc.filterUsage = 1;
  s_rc.outdoorTemp = 22;
  s_rc.rxMask = RC::RX_D5 | RC::RX_D6;
  s_rc.vspExhaustL = 50;
  s_rc.vspExhaustM = 75;
  s_rc.vspExhaustH = 95;
  s_rc.vspSupplyL = 50;
  s_rc.vspSupplyM = 75;
  s_rc.vspSupplyH = 95;
  s_rc.vspBpExhaustL = 50;
  s_rc.vspBpExhaustM = 75;
  s_rc.vspBpExhaustH = 95;
  s_rc.vspBpSupplyL = 50;
  s_rc.vspBpSupplyM = 75;
  s_rc.vspBpSupplyH = 95;
  s_resvActive = false;
  s_resvFired = 0;
  s_rcDirty = true;
}

RcController::RcController() {}
RcController &RcController::instance() {
  static RcController s;
  return s;
}
void RcController::init() {}
RcDto RcController::getState() { return s_rc; }
int RcController::reserveLeftMin() {
  if (!s_resvActive) return -1;
  const int32_t left = (int32_t)(s_resvDueMs - millis());
  return left <= 0 ? 0 : (int)((left + 59999) / 60000);
}
// 취침모드 8시간 카운트 (펌웨어 RcController::tickSleep 와 같은 규칙)
static bool s_sleepActive = false;
static bool s_sleepEnded = false;
bool RcController::takeSleepEnded() {
  const bool e = s_sleepEnded;
  s_sleepEnded = false;
  return e;
}
static uint32_t s_sleepDueMs = 0;
int RcController::sleepLeftMin() {
  if (!s_sleepActive) return -1;
  const int32_t left = (int32_t)(s_sleepDueMs - millis());
  return left <= 0 ? 0 : (int)((left + 59999) / 60000);
}
static void simTickSleep() {
  static int s_shown = -1;
  if (!s_rc.night) {
    if (s_sleepActive) s_rcDirty = true;
    s_sleepActive = false;
    s_shown = -1;
    return;
  }
  if (!s_sleepActive) {
    s_sleepActive = true;
    s_sleepDueMs = millis() + (uint32_t)RC_SLEEP_MIN * 60000u;
    s_shown = RC_SLEEP_MIN;
    s_rcDirty = true;
    return;
  }
  const int32_t left = (int32_t)(s_sleepDueMs - millis());
  if (left <= 0) {
    s_rc.night = false;
    s_sleepEnded = true;
    s_sleepActive = false;
    s_shown = -1;
    s_rcDirty = true;
    return;
  }
  const int m = (int)((left + 59999) / 60000);
  if (m != s_shown) {
    s_shown = m;
    s_rcDirty = true;
  }
}
int RcController::takeScreenRequest() {
  const int f = s_resvFired;
  s_resvFired = 0;
  return f;
}
bool RcController::setPowerState(bool on) {
  simCmd("ERV power %d", on ? 1 : 0);
  if (simLockedOut(false)) return false;
  s_rc.mode = on ? RC::RUN : RC::STOP;
  if (on && s_rc.volume == 0) s_rc.volume = 1;
  s_resvActive = false;
  s_rcDirty = true;
  return true;
}
bool RcController::setModeState(const std::string &mode) {
  simCmd("ERV mode %s", mode.c_str());
  RC::UiMode m;
  if (mode == "ventilation") m = RC::UI_VENTILATION;
  else if (mode == "bypass") m = RC::UI_BYPASS;
  else if (mode == "clean") m = RC::UI_CLEAN;
  else if (mode == "auto") m = RC::UI_AUTO;
  else if (mode == "ai") m = RC::UI_AI;
  else if (mode == "positive") m = RC::UI_POSITIVE;
  else if (mode == "negative") m = RC::UI_NEGATIVE;
  else if (mode == "bypass_positive") m = RC::UI_BP_POSITIVE;
  else if (mode == "bypass_negative") m = RC::UI_BP_NEGATIVE;
  else return false;
  if (simLockedOut(false)) return false;
  if (!s_rc.isRunning()) return false;
  if (!rc_caps::modeAllowed(m)) return false;
  if (m == RC::UI_POSITIVE || m == RC::UI_NEGATIVE || m == RC::UI_BP_POSITIVE || m == RC::UI_BP_NEGATIVE) {
    const bool pos = (m == RC::UI_POSITIVE || m == RC::UI_BP_POSITIVE);
    const RC::PressureSetup *p = s_rc.pressureSetup(pos ? RC::PRESS_POSITIVE : RC::PRESS_NEGATIVE);
    if (!p || !p->valid) return false;
  }
  s_rc.applyUiMode(m);
  if (s_rc.night && (m == RC::UI_CLEAN || m == RC::UI_AUTO || m == RC::UI_AI)) {  // as the firmware
    s_rc.night = false;
    s_sleepEnded = true;
  }
  if (m == RC::UI_AI) {
    // Firmware first sends fan 0 (badge "AI 정지") until AiProtocol picks a
    // volume. The sim has no protocol, so show heat-exchange low as a decided run.
    s_rc.aiVolume = 1;
    s_rc.aiBypass = false;
    s_rc.aiClean = false;
    s_rc.aiDecided = true;
  }
  s_rcDirty = true;
  return true;
}
bool RcController::applyPressureSetup(uint8_t kind, uint8_t room, uint8_t count, bool bypassPath,
                                      RC::PressureSetup *out) {
  RC::PressureSetup ps = RC::pressureCompute(kind, room, count);
  if (out) *out = ps;
  if (!ps.valid) return false;
  if (kind == RC::PRESS_POSITIVE) s_rc.pressPos = ps;
  else s_rc.pressNeg = ps;
  if (!simLockedOut(false) && s_rc.isRunning()) {
    const bool pos = kind == RC::PRESS_POSITIVE;
    s_rc.applyUiMode(bypassPath ? (pos ? RC::UI_BP_POSITIVE : RC::UI_BP_NEGATIVE)
                                : (pos ? RC::UI_POSITIVE : RC::UI_NEGATIVE));
  }
  s_rcDirty = true;
  return true;
}
void RcController::markGasWarned() { s_rc.gasWarned = true; }
bool RcController::setVolumeState(const std::string &vol) {
  simCmd("ERV fan %s", vol.c_str());
  const int v = atoi(vol.c_str());
  if (v < 0 || v > 3) return false;
  if (simLockedOut(false)) return false;
  if (s_rc.autoActive() || s_rc.aiActive() || s_rc.night || s_rc.pressureActive()) return false;
  s_rc.setVolume((uint8_t)v);
  s_rcDirty = true;
  return true;
}
bool RcController::setDeviceId(int id) {
  if (id < 1 || id > 99) return false;
  s_rc.deviceId = (uint8_t)id;
  s_rcDirty = true;
  return true;
}
bool RcController::setReservationState(const std::string &r) {
  simCmd("ERV timer %s", r.c_str());
  if (simLockedOut(false)) return false;
  if (r == "cancel") {
    if (s_rc.mode == RC::START_RESERVE) s_rc.mode = RC::STOP;
    else if (s_rc.mode == RC::STOP_RESERVE) s_rc.mode = RC::RUN;
    s_rc.night = false;
    s_resvActive = false;
  } else if (r == "sleep") {
    s_rc.night = true;
    const RC::UiMode um = s_rc.uiMode();  // as the firmware: 청정 / 자동 / AI -> 전열
    if (um == RC::UI_CLEAN || um == RC::UI_AUTO || um == RC::UI_AI) s_rc.applyUiMode(RC::UI_VENTILATION);
  } else if (r.rfind("start_reserve_", 0) == 0) {
    const int m = atoi(r.c_str() + 14);
    if (m < RC_RESERVE_STEP_MIN || m > RC_RESERVE_MAX_MIN || (m % RC_RESERVE_STEP_MIN) != 0) return false;
    s_rc.startMin = (uint16_t)m;
    s_rc.mode = RC::START_RESERVE;
    simArmReserve((uint16_t)m);
    s_resvFired = 3;
  } else if (r.rfind("stop_reserve_", 0) == 0) {
    const int m = atoi(r.c_str() + 13);
    if (m < RC_RESERVE_STEP_MIN || m > RC_RESERVE_MAX_MIN || (m % RC_RESERVE_STEP_MIN) != 0) return false;
    s_rc.stopMin = (uint16_t)m;
    s_rc.mode = RC::STOP_RESERVE;
    simArmReserve((uint16_t)m);
  } else {
    return false;
  }
  s_rcDirty = true;
  return true;
}
bool RcController::setVspSetting(const std::string &exhstH, const std::string &exhstM, const std::string &exhstL,
                                 const std::string &airSplH, const std::string &airSplM, const std::string &airSplL) {
  const std::string v[6] = {exhstH, exhstM, exhstL, airSplH, airSplM, airSplL};
  return setVspTable(false, v);
}
bool RcController::setVspBypassSetting(const std::string &exhstH, const std::string &exhstM, const std::string &exhstL,
                                       const std::string &airSplH, const std::string &airSplM,
                                       const std::string &airSplL) {
  const std::string v[6] = {exhstH, exhstM, exhstL, airSplH, airSplM, airSplL};
  return setVspTable(true, v);
}
bool RcController::setFilterReset() {
  if (simLockedOut(false)) return false;
  s_rc.filterRemain = s_rc.filterInit;
  s_rc.filterUsage = 0;
  s_rc.filterUsedMin = 0;
  s_rcDirty = true;
  return true;
}
bool RcController::setFilterInitial(int x100) {
  if (x100 < 1 || x100 > 99) return false;
  if (simLockedOut(false)) return false;
  s_rc.filterInit = (uint8_t)x100;
  s_rc.filterRemain = (uint8_t)x100;
  s_rc.filterUsedMin = 0;
  s_rcDirty = true;
  return true;
}
bool RcController::setFunctionState(const std::string &func, bool on) {
  simCmd("ERV %s %d", func.c_str(), on ? 1 : 0);
  const bool unlocking = (func == "lock" && !on);
  if (simLockedOut(unlocking)) return false;
  if (func == "heater") s_rc.heater = s_rc.heaterRunning = on;  // fake main board: runs as soon as it is set
  else if (func == "lock") s_rc.ahuLock = on;
  else if (func == "sleep" || func == "night") s_rc.night = on;
  else if (func == "exhaust") s_rc.exhaust = on;
  else if (func == "supply") s_rc.supply = on;
  else if (func == "dust") s_rc.dust = on;
  else if (func == "clean") {
    if (on) {
      s_rc.applyUiMode(RC::UI_CLEAN);
      if (s_rc.night) {
        s_rc.night = false;
        s_sleepEnded = true;
      }
    } else if (s_rc.clean) s_rc.applyUiMode(RC::UI_VENTILATION);
  } else {
    return false;
  }
  s_rc.dropRcModesIfOverridden();
  s_rcDirty = true;
  return true;
}

// ---- Mock WifiController ----------------------------------------------------

static WifiDto s_wifi;
WifiController::WifiController() {}
WifiController &WifiController::instance() {
  static WifiController s;
  return s;
}
WifiDto WifiController::getState() { return s_wifi; }
bool WifiController::startSetup() { return true; }
void WifiController::stopSetup() {}
bool WifiController::startScan() { return true; }
bool WifiController::connect(const std::string &ssid, const std::string &) {
  snprintf(s_wifi.ssid, sizeof(s_wifi.ssid), "%s", ssid.c_str());
  s_wifi.state = WIFI::CONNECTED;
  return true;
}
void WifiController::forget() {
  s_wifi.ssid[0] = '\0';
  s_wifi.state = WIFI::OFF;
}

// ============================================================================
// 2. Software 800x480 RGB565 Display + Firmware UI State Machine
// ============================================================================

static constexpr int kW = 800;
static constexpr int kH = 480;
static uint16_t s_fb[kW * kH];
static uint16_t s_blackFb[kW * kH] = {};
static uint16_t s_dimFb[kW * kH];
static lv_color_t s_drawBufMem[kW * 40];
static lv_disp_draw_buf_t s_drawBuf;
static lv_disp_drv_t s_dispDrv;

static void flush_cb(lv_disp_drv_t *drv, const lv_area_t *area, lv_color_t *color_p) {
  for (int y = area->y1; y <= area->y2; y++) {
    uint16_t *dst = s_fb + y * kW + area->x1;
    for (int x = area->x1; x <= area->x2; x++) {
      *dst++ = color_p->full;
      color_p++;
    }
  }
  lv_disp_flush_ready(drv);
}

static lv_obj_t *s_dashA = nullptr;
static lv_obj_t *s_dashB = nullptr;
static lv_obj_t *s_dashC = nullptr;
static lv_obj_t *s_dashS = nullptr;
static lv_obj_t *s_draftClean = nullptr;  // separate simulator-only draft screen (not in kDashCount)
static lv_obj_t *s_draftClock = nullptr;
static lv_obj_t *s_settingsScreen = nullptr;
static int s_dashIndex = 0;
static bool s_okWait = false;
static bool s_okWaitLong = false;
static uint32_t s_okWaitAt = 0;
static constexpr uint32_t kOkMainMs = 2000;
static constexpr int kDashCount = 4;
static bool s_backlightOn = true;
static bool s_settingPending = false;
static int s_homeDash = -1;

static bool settingsIsOpen() { return lv_scr_act() == s_settingsScreen; }

static bool samsungActive() {
  const auto v = ui_main_screen_samsung::link_view();
  return v == ui_main_screen_samsung::LINK_CONNECTED || v == ui_main_screen_samsung::LINK_LOST_POPUP;
}

static const char *modeBadge(const RcDto &rc) {
  if (!rc.isRunning()) return tr("정지", "OFF");
  if (rc.autoActive() && rc.effectiveClean()) return tr("자동 청정", "AUTO CLEAN");
  if (rc.aiActive()) {
    if (!rc.effectiveVolume()) return tr("AI 정지", "AI STANDBY");
    if (rc.effectiveBypass()) return tr("AI 바이패스", "AI BYPASS");
    if (rc.effectiveClean()) return tr("AI 청정", "AI CLEAN");
    return tr("AI 전열", "AI VENTILATION");
  }
  return tr(ui_format::mode_ko(rc.uiMode()), ui_format::mode_en(rc.uiMode()));
}

static void pushSensorsAndChrome() {
  ui_dashboard_chrome::set_wifi_connected(s_wifi.connected());
  ui_main_screen_v3::set_wifi_connected(s_wifi.connected());
  ui_draft_clean::set_wifi_connected(s_wifi.connected());
  ui_dashboard_chrome::set_weather(tr("외기", "Outdoor"), (float)s_rc.outdoorTemp);
  ui_main_screen_v3::set_weather(tr("외기", "Outdoor"), (float)s_rc.outdoorTemp);
  ui_draft_clean::set_weather(tr("외기", "Outdoor"), (float)s_rc.outdoorTemp);
  ui_dashboard_chrome::set_time(sensors::getYear(), sensors::getMonth(), sensors::getDay(),
                                sensors::getHour24(), sensors::getMinute());
  ui_main_screen_v3::set_time(sensors::getYear(), sensors::getMonth(), sensors::getDay(),
                              sensors::getHour24(), sensors::getMinute());
  ui_draft_clean::set_time(sensors::getYear(), sensors::getMonth(), sensors::getDay(),
                           sensors::getHour24(), sensors::getMinute());
  ui_settings_screen::set_time(sensors::getYear(), sensors::getMonth(), sensors::getDay(),
                               sensors::getHour24(), sensors::getMinute());
  ui_dashboard_chrome::set_filter_status(tr("필터 정상", "Filter OK"), true);
  ui_main_screen_v3::set_filter_status(tr("필터 정상", "Filter OK"), true);
  ui_draft_clean::set_filter_status(tr("AI 정확도 86%", "AI accuracy 86%"), true);

  ui_dashboard_chrome::set_pm25(14.0f);
  ui_dashboard_chrome::set_pm10(18.0f);
  ui_dashboard_chrome::set_co2(620);
  ui_dashboard_chrome::set_tvoc(95);
  ui_dashboard_chrome::set_co(2);
  ui_main_screen_v3::set_sensors(14, 18, 620, 95, 2);
  ui_draft_clean::set_sensors(14, 18, 620, 95, 2);

  ui_main_screen::set_indoor(23.5f, 44);
  ui_main_screen_samsung::set_indoor(23.5f, 44);
  ui_main_screen_v2::set_indoor(23.5f, 44);
  ui_main_screen_v3::set_indoor(23.5f, 44);
  ui_draft_clean::set_indoor(23.5f, 44);

  ui_main_screen::set_aqi(72, tr("보통", "Moderate"), ui_theme::AQI_NORMAL);
  ui_main_screen_samsung::set_aqi(72, tr("보통", "Moderate"), ui_theme::AQI_NORMAL);
  ui_main_screen_v2::set_aqi(72, tr("보통", "Moderate"), ui_theme::AQI_NORMAL);
  ui_main_screen_v3::set_aqi(72, 2);
  ui_draft_clean::set_aqi(72, 2, tr("보통", "Moderate"));

  int trend[48];
  for (int i = 0; i < 48; i++) trend[i] = 48 + (int)(26.0 * sin(i * 0.25)) + (i % 5);
  ui_main_screen_v2::set_trend(trend, 48, 15 * 60 + 30);
}

static void applyAiForecast() {
  // Firmware: sleep and AI do not share the slot. Sleep on → 전열, table off.
  const bool show = s_rc.uiMode() == RC::UI_AI && !s_rc.night;
  const bool valid[6] = {true, true, true, true, true, true};
  const float value[6] = {640.f, 14.f, 18.f, 95.f, 23.4f, 45.f};
  ui_main_screen::set_ai_forecast(show, valid, value, 86, true);
  ui_main_screen_v2::set_ai_forecast(show, valid, value, 86, true);
  ui_main_screen_v3::set_ai_forecast(show, valid, value, 86, true);
}

static void syncAllUi() {
  const RcDto &rc = s_rc;
  const char *badge = modeBadge(rc);
  ui_main_screen::set_mode_badge(badge);
  ui_dashboard_chrome::set_heater(rc.heater, rc.heaterRunning);
  ui_main_screen::set_lock(rc.ahuLock);
  ui_main_screen_v2::set_lock(rc.ahuLock);
  ui_main_screen_v3::set_lock(rc.ahuLock);
  ui_main_screen_v3::set_heater(rc.heater, rc.heaterRunning);
  ui_draft_clean::set_heater(rc.heater, rc.heaterRunning);

  ui_alarm::set_fire(rc.fireAlarm);

  const uint8_t vol = rc.effectiveVolume();
  const int fanLevel = rc.isRunning() ? vol : 0;
  ui_main_screen::set_fan_level(vol);
  ui_main_screen_v2::set_mode_badge(badge);
  ui_main_screen_v2::set_fan_level(vol);
  ui_main_screen_samsung::set_erv(rc, badge);
  ui_draft_clean::set_erv(rc, badge);

  static const char *modeBtn[RC::UI_MODE_COUNT] = {"전열 모드", "바이패스", "청정모드", "자동모드", "AI 모드",
                                                   "양압 모드", "음압 모드", "바이패스 양압", "바이패스 음압"};
  static const char *modeBtnEn[RC::UI_MODE_COUNT] = {"Ventilation", "Bypass", "Clean", "Auto", "AI Mode",
                                                     "Positive mode", "Negative mode", "Bypass positive",
                                                     "Bypass negative"};
  const RC::UiMode uiMode = rc.uiMode();
  uint16_t supM3h = 0, exhM3h = 0;
  if (rc.pressureAirflow(supM3h, exhM3h)) {
    const RC::PressureSetup *ps = rc.pressureSetup(rc.pressure);
    const bool pos = rc.pressure == RC::PRESS_POSITIVE;
    char title[40], detail[64];
    snprintf(title, sizeof(title), "%s %c%u%%", tr(modeBtn[uiMode], modeBtnEn[uiMode]), pos ? '+' : '-',
             (unsigned)ps->offsetPct);
    if (rc.pressBoost)
      snprintf(detail, sizeof(detail), "%s %u / %u m³/h", tr("CO₂ 부스트", "CO₂ boost"), (unsigned)supM3h,
               (unsigned)exhM3h);
    else
      snprintf(detail, sizeof(detail), "%s %u · %s %u m³/h", tr("급기", "Supply"), (unsigned)supM3h,
               tr("배기", "Exhaust"), (unsigned)exhM3h);
    ui_main_screen_v3::set_mode(title, rc.isRunning(), detail);
  } else if (rc.aiActive() && rc.isRunning()) {
    static const char *fanKo[4] = {"정지", "약", "중", "강"};
    static const char *fanEn[4] = {"Off", "Low", "Mid", "High"};
    char detail[40];
    if (vol == 0)
      snprintf(detail, sizeof(detail), "%s", tr("정지", "Standby"));
    else
      snprintf(detail, sizeof(detail), "%s · %s",
               rc.effectiveBypass() ? tr("바이패스", "Bypass") : rc.effectiveClean() ? tr("청정", "Clean")
                                                                : tr("전열", "Ventilation"),
               tr(fanKo[vol & 3], fanEn[vol & 3]));
    ui_main_screen_v3::set_mode(tr(modeBtn[uiMode], modeBtnEn[uiMode]), true, detail);
  } else {
    ui_main_screen_v3::set_mode(tr(modeBtn[uiMode], modeBtnEn[uiMode]), rc.isRunning(), "");
  }
  ui_main_screen_v3::set_fan(fanLevel, rc.errCode & (PLC::SUPPLY_FAN_ERR | PLC::EXHAUST_FAN_ERR));

  const int rtype = rc.mode == RC::START_RESERVE ? 1 : rc.mode == RC::STOP_RESERVE ? 2 : rc.night ? 3 : 0;
  const int left = rtype == 3 ? RcController::instance().sleepLeftMin() : RcController::instance().reserveLeftMin();
  const int rmin = rtype == 0 ? 0 : left >= 0 ? left : rtype == 1 ? rc.startMin : rtype == 2 ? rc.stopMin : RC_SLEEP_MIN;
  ui_main_screen::set_reservation(rtype, rmin);
  ui_main_screen_v2::set_reservation(rtype, rmin);
  ui_main_screen_v3::set_reservation(rtype, rmin);

  applyAiForecast();

  uint8_t supplyVsp = 0, exhaustVsp = 0;
  rc.currentVsp(supplyVsp, exhaustVsp);
  {
    const int sup = (fanLevel && !rc.exhaust) ? supplyVsp : 0;
    const int exh = (fanLevel && !rc.supply) ? exhaustVsp : 0;
    ui_main_screen::set_fan_vsp(sup, exh);
    ui_main_screen_v2::set_fan_vsp(sup, exh);
    ui_main_screen_v3::set_fan_vsp(sup, exh);
  }

  const bool supErr = rc.errCode & PLC::SUPPLY_FAN_ERR;
  const bool exhErr = rc.errCode & PLC::EXHAUST_FAN_ERR;
  const char *status = tr("필터 정상", "Filter OK");
  bool statusOk = false;
  if (supErr && exhErr) status = "E3";
  else if (supErr) status = "E1";
  else if (exhErr) status = "E2";
  else if (rc.errCode & PLC::OA_FAN_ERR) status = "FAN ERR";
  else if (rc.filterReplaceDue()) status = tr("필터 교체", "Replace filter");
  else if (rc.errCode & PLC::FILTER_CLEAN_ALARM) status = tr("필터 청소", "Clean filter");
  else if (rc.bathLink && rc.hoodLink) status = tr("화장실·후드 연동", "Bath + hood link"), statusOk = true;
  else if (rc.bathLink) status = tr("화장실 연동", "Bath link"), statusOk = true;
  else if (rc.hoodLink) status = tr("후드 연동", "Hood link"), statusOk = true;
  else statusOk = true;
  ui_dashboard_chrome::set_filter_status(status, statusOk);
  ui_main_screen_v3::set_filter_status(status, statusOk);

  if (rc.rxMask & RC::RX_D5) {
    ui_dashboard_chrome::set_weather(tr("외기", "Outdoor"), (float)rc.outdoorTemp);
    ui_main_screen_v3::set_weather(tr("외기", "Outdoor"), (float)rc.outdoorTemp);
  }

  ui_settings_screen::set_state(rc);
  ui_main_screen_samsung::set_ac(s_ac);
  ui_draft_clean::set_ac(s_ac);
  ui_settings_screen::ac_changed();
  s_rcDirty = false;
  s_acDirty = false;
}

static void buildDashboards() {
  ui_main_screen_v2::dock_trend_card(nullptr);
  if (s_dashA) lv_obj_del(s_dashA);
  if (s_dashB) lv_obj_del(s_dashB);
  if (s_dashC) lv_obj_del(s_dashC);
  if (s_dashS) lv_obj_del(s_dashS);
  if (s_draftClean) lv_obj_del(s_draftClean);
  if (s_draftClock) lv_obj_del(s_draftClock);
  ui_dashboard_chrome::reset();
  s_dashA = lv_obj_create(nullptr);
  ui_main_screen::create(s_dashA);
  s_dashB = lv_obj_create(nullptr);
  ui_main_screen_v2::create(s_dashB);
  s_dashC = lv_obj_create(nullptr);
  ui_main_screen_v3::create(s_dashC);
  s_dashS = lv_obj_create(nullptr);
  ui_main_screen_samsung::create(s_dashS);
  s_draftClean = lv_obj_create(nullptr);
  ui_draft_clean::create(s_draftClean);
  s_draftClock = ui_draft_clock::create(nullptr);
  s_dashStale = false;
  lv_timer_handler();  // first layout while the AI table is still hidden
  pushSensorsAndChrome();
  syncAllUi();
  lv_obj_update_layout(lv_scr_act());
}

static void buildSettings() {
  lv_obj_t *placeholder = nullptr;
  if (s_settingsScreen) {
    placeholder = lv_obj_create(nullptr);
    lv_scr_load(placeholder);
    lv_obj_del(s_settingsScreen);
  }
  s_settingsScreen = ui_settings_screen::create();
  ui_settings_screen::set_wifi_state(s_wifi);
  if (placeholder) {
    lv_scr_load(s_settingsScreen);
    lv_obj_del(placeholder);
  }
}

static void showToast(const char *text, uint32_t ms = 1500) {
  static lv_obj_t *s_toast = nullptr;
  if (s_toast) lv_obj_del(s_toast);
  s_toast = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(s_toast);
  lv_obj_set_size(s_toast, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_style_bg_color(s_toast, lv_color_hex(0x1F2937), 0);
  lv_obj_set_style_bg_opa(s_toast, LV_OPA_80, 0);
  lv_obj_set_style_radius(s_toast, 16, 0);
  lv_obj_set_style_pad_hor(s_toast, 24, 0);
  lv_obj_set_style_pad_ver(s_toast, 12, 0);
  lv_obj_clear_flag(s_toast, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_t *lbl = lv_label_create(s_toast);
  lv_label_set_text(lbl, text);
  lv_obj_set_style_text_font(lbl, &ui_font_sm, 0);
  lv_obj_set_style_text_color(lbl, lv_color_hex(0xFFFFFF), 0);
  lv_obj_align(s_toast, LV_ALIGN_BOTTOM_MID, 0, -110);
  lv_timer_t *t = lv_timer_create(
      [](lv_timer_t *) {
        if (s_toast) lv_obj_del(s_toast);
        s_toast = nullptr;
      },
      ms, nullptr);
  lv_timer_set_repeat_count(t, 1);
}

static int homeDashboard() {
  if (s_homeDash < 0) {
    uint16_t v = 0;
    s_homeDash = nvs_util::loadU16("ui", "home", &v) && v < kDashCount ? (int)v : 0;
  }
  return s_homeDash;
}

static void setHomeDashboard(int idx) {
  if (idx != homeDashboard()) {
    s_homeDash = idx;
    nvs_util::saveU16("ui", "home", (uint16_t)idx);
  }
  showToast(tr("메인 화면으로 설정", "Set as main screen"));
}

static void enterDashboard() {
  if ((s_dashIndex <= 1 && samsungActive()) || s_dashIndex == 3)
    ui_main_screen_samsung::enter_default();
  else if (s_dashIndex == 0)
    ui_main_screen::enter_default();
  else if (s_dashIndex == 2)
    ui_main_screen_v3::enter_default();
}

static void okWaitTick() {
  if (!s_okWait) return;
  if (settingsIsOpen() || !s_backlightOn) {
    s_okWait = false;
    s_okWaitLong = false;
    return;
  }
  if (touch::isPressed(touch::Button::Ok)) {
    if (!s_okWaitLong && millis() - s_okWaitAt >= kOkMainMs) {
      s_okWaitLong = true;
      setHomeDashboard(s_dashIndex);
    }
    return;
  }
  if (!s_okWaitLong) enterDashboard();
  s_okWait = false;
  s_okWaitLong = false;
}

static void showDashboard() {
  if (s_dashStale) buildDashboards();
  const bool ac = samsungActive();
  const bool bOnAc = ac && s_dashIndex == 1;
  ui_main_screen_samsung::show_own_aqi(!bOnAc);
  ui_main_screen_v2::dock_trend_card(bOnAc ? ui_main_screen_samsung::mid_row() : nullptr,
                                     ui_main_screen_samsung::left_card_width());
  lv_obj_t *const dash[kDashCount] = {ac ? s_dashS : s_dashA, ac ? s_dashS : s_dashB, s_dashC, s_dashS};
  lv_obj_t *const next = dash[s_dashIndex];
  if (lv_scr_act() != next) lv_scr_load(next);
}

static void samsungNav() {
  using namespace ui_main_screen_samsung;
  static int s_last = -1;
  if (settingsIsOpen()) return;
  const int v = link_view();
  if (error_popup_due() && s_dashIndex > 1 && samsungActive()) {
    s_dashIndex = 0;
    showDashboard();
  }
  if (v == s_last) return;
  s_last = v;
  if (v == LINK_LOST_POPUP && s_dashIndex > 1) s_dashIndex = 0;
  showDashboard();
}

static void onLanguageChanged() {
  buildSettings();
  s_dashStale = true;
  pushSensorsAndChrome();
  syncAllUi();
}

static void onButtonPress(touch::Button b) {
  if (s_okWait && b != touch::Button::Ok) {
    s_okWait = false;
    s_okWaitLong = false;
  }

  // Power (same as main.cpp, user 2026-12-22): a framed card / row -> that device
  // ON / OFF, the screen stays on; nothing framed -> the screen light DIM / FULL only.
  if (b == touch::Button::Power) {
    if (!s_backlightOn || s_backlightDim) {
      const bool wasOff = !s_backlightOn;
      s_backlightOn = true;
      s_backlightDim = false;
      if (wasOff) {
        s_dashIndex = homeDashboard();
        showDashboard();
      }
      return;
    }
    if (!settingsIsOpen()) {
      if ((s_dashIndex <= 1 && samsungActive()) || s_dashIndex == 3) {
        if (ui_main_screen_samsung::power_key()) return;
      } else if ((s_dashIndex == 0 && ui_main_screen::has_pick()) ||
                 (s_dashIndex == 2 && ui_main_screen_v3::has_pick())) {
        RcController::instance().setPowerState(!s_rc.isRunning());
        return;
      }
    }
    s_backlightDim = true;  // dim, not off (user 2026-12-22)
    return;
  }

  if (!s_backlightOn) return;

  if (settingsIsOpen()) {
    switch (b) {
      case touch::Button::Back:
        if (!ui_settings_screen::handle_back()) showDashboard();
        break;
      case touch::Button::Up: ui_settings_screen::handle_up(); break;
      case touch::Button::Down: ui_settings_screen::handle_down(); break;
      case touch::Button::Left: ui_settings_screen::handle_left(); break;
      case touch::Button::Right: ui_settings_screen::handle_right(); break;
      case touch::Button::Ok:
        ui_settings_screen::handle_ok();
        if (ui_settings_screen::take_language_changed()) onLanguageChanged();
        if (ui_settings_screen::take_go_home()) {  // 취침 set: back to the main screen
          s_dashIndex = homeDashboard();
          showDashboard();
        }
        break;
      default: break;
    }
    return;
  }

  if (b == touch::Button::Up && touch::isPressed(touch::Button::Setting)) return;
  // Back + ▼ 3 s (panel re-sync on a real board): neither key acts on its own.
  if (!settingsIsOpen()) {
    if (b == touch::Button::Down && touch::isPressed(touch::Button::Back)) return;
    if (b == touch::Button::Back && touch::isPressed(touch::Button::Down)) return;
  }
  if (lv_scr_act() == s_draftClean) {
    if (ui_draft_clean::handle_key(b)) return;
    if (b == touch::Button::Left || b == touch::Button::Right) {
      showDashboard();
      return;
    }
  }
  if (((s_dashIndex <= 1 && samsungActive()) || s_dashIndex == 3) && ui_main_screen_samsung::handle_key(b)) return;
  // Dashboard A (no AC): ▲ / ▼ frame 모드 / 풍량, ◀ ▶ change them (same as main.cpp).
  if (s_dashIndex == 0 && !samsungActive() && ui_main_screen::handle_key(b)) return;
  // Dashboard C: ▲ / ▼ pick 모드 / 풍량 / 예약; ◀ ▶ change 모드 / 풍량, OK on 예약
  // opens 예약 설정 (same as main.cpp).
  if (s_dashIndex == 2) {
    const auto k = ui_main_screen_v3::handle_key(b);
    if (k == ui_main_screen_v3::KEY_USED) return;
    if (k == ui_main_screen_v3::KEY_OPEN_TIMER) {
      lv_scr_load(s_settingsScreen);
      ui_settings_screen::on_show();
      ui_settings_screen::open_timer();
      return;
    }
  }
  switch (b) {
    case touch::Button::Setting:
      s_settingPending = true;
      break;
    case touch::Button::Left:
      s_dashIndex = (s_dashIndex + kDashCount - 1) % kDashCount;
      showDashboard();
      break;
    case touch::Button::Right:
      s_dashIndex = (s_dashIndex + 1) % kDashCount;
      showDashboard();
      break;
    case touch::Button::Ok:
      s_okWait = true;
      s_okWaitLong = false;
      s_okWaitAt = millis();
      break;
    default:
      break;
  }
}

static void pumpPostKey() {
  okWaitTick();
  if (s_settingPending) {
    if (settingsIsOpen()) {
      s_settingPending = false;
    } else if (touch::isPressed(touch::Button::Setting) && touch::isPressed(touch::Button::Up)) {
      s_settingPending = false;
      RcController::instance().setVolumeState("0");
    } else if (!touch::isPressed(touch::Button::Setting)) {
      s_settingPending = false;
      lv_scr_load(s_settingsScreen);
      ui_settings_screen::on_show();
    }
  }

  if (settingsIsOpen()) {
    static const touch::Button kArrows[4] = {touch::Button::Up, touch::Button::Down, touch::Button::Left,
                                             touch::Button::Right};
    static int s_heldDir = -1;
    static uint32_t s_heldSince = 0, s_nextRepeat = 0;
    int dir = -1, count = 0;
    for (int i = 0; i < 4; i++) {
      if (touch::isPressed(kArrows[i])) {
        dir = i;
        count++;
      }
    }
    if (count != 1) dir = -1;
    const uint32_t now = millis();
    if (dir != s_heldDir) {
      s_heldDir = dir;
      s_heldSince = now;
      s_nextRepeat = now + 500;
    } else if (dir >= 0 && (int32_t)(now - s_nextRepeat) >= 0) {
      s_nextRepeat = now + (now - s_heldSince >= 2000 ? 60 : 150);
      if (ui_settings_screen::key_repeats(dir)) onButtonPress(kArrows[dir]);
    }
  }

  {
    struct Combo {
      touch::Button a, b;
      uint32_t startMs;
      bool fired;
    };
    static Combo s_combo[3] = {{touch::Button::Up, touch::Button::Down, 0, false},
                               {touch::Button::Left, touch::Button::Right, 0, false},
                               {touch::Button::Down, touch::Button::Back, 0, false}};
    for (int i = 0; i < 3; i++) {
      Combo &k = s_combo[i];
      const bool held = !settingsIsOpen() && touch::isPressed(k.a) && touch::isPressed(k.b);
      if (!held) {
        k.startMs = 0;
        k.fired = false;
      } else if (k.startMs == 0) {
        k.startMs = millis();
      } else if (!k.fired && millis() - k.startMs >= 3000) {
        k.fired = true;
        RcController &rc = RcController::instance();
        const RcDto st = rc.getState();
        if (i == 0) rc.setFunctionState("heater", !st.heater);
        else if (i == 1) rc.setFunctionState("lock", !st.ahuLock);
        else showToast(tr("화면 다시 시작", "Panel re-sync"));
      }
    }
  }

  simTickReserve();
  simTickSleep();
  if (RcController::instance().takeSleepEnded()) showToast(tr("취침 모드가 종료되었습니다", "Sleep mode ended"), 1000);
  if (const int req = RcController::instance().takeScreenRequest()) {
    if (req == 3) {
      s_backlightOn = true;
      s_backlightDim = true;
    } else {
      s_backlightOn = (req == 1);
      s_backlightDim = false;
      if (req == 1) {
        s_dashIndex = homeDashboard();
        showDashboard();
      }
    }
  }
  if (s_rcDirty || s_acDirty) syncAllUi();
  samsungNav();
  ui_draft_clock::tick();
  lv_timer_handler();
  if (s_rcDirty || s_acDirty) {
    syncAllUi();
    lv_timer_handler();
  }
  applyAiForecast();
  lv_obj_update_layout(lv_scr_act());
}

static const char *currentScreenLabel() {
  if (!s_backlightOn) return "화면 꺼짐 (전원 OFF)";
  if (settingsIsOpen()) return "설정 화면";
  if (lv_scr_act() == s_draftClean) return "시안 · 클린 다크 (미채용)";
  if (lv_scr_act() == s_draftClock) return "시안 · 시계 (분 단위 아날로그 시계 + 시:분:초 숫자)";
  const bool ac = samsungActive();
  switch (s_dashIndex) {
    case 0: return ac ? "화면 1 · 냉난방+환기 (AQI)" : "화면 1 · 원형 AQI";
    case 1: return ac ? "화면 2 · 냉난방+환기 (트렌드)" : "화면 2 · 24시간 트렌드";
    case 2: return "화면 3 · 화이트 글래스";
    default: return "화면 4 · 냉난방+전열환기";
  }
}

static void emitFrame() {
  if (s_backlightOn) {
    lv_obj_invalidate(lv_scr_act());
    lv_refr_now(nullptr);
  }
  const bool acOn = s_ac.controllable() && s_ac.power();
  std::string cmds = "[";
  for (size_t i = 0; i < s_cmds.size(); i++) cmds += (i ? ",\"" : "\"") + s_cmds[i] + "\"";
  cmds += "]";
  s_cmds.clear();
  printf("FRAME {\"screen\":\"%s\",\"settings\":%s,\"backlight\":%s,\"dim\":%s,\"dash\":%d,\"lang\":\"%s\",\"ac_link\":%s,\"erv_on\":%s,\"ac_on\":%s,"
         "\"erv_mode\":%d,\"erv_fan\":%d,\"resv\":%d,\"resv_pick\":%d,\"night\":%s,\"ac_mode\":%d,\"ac_fan\":%d,\"ac_set\":%d,\"cmds\":%s}\n",
         currentScreenLabel(),
         settingsIsOpen() ? "true" : "false",
         s_backlightOn ? "true" : "false",
         s_backlightOn && s_backlightDim ? "true" : "false",
         s_dashIndex,
         ui_lang::en() ? "en" : "ko",
         AcController::instance().enabled() ? "true" : "false",
         s_rc.isRunning() ? "true" : "false",
         acOn ? "true" : "false",
         (int)s_rc.uiMode(), (int)s_rc.volume, (int)s_rc.mode,
         ui_settings_screen::reservation_type(),
         s_rc.night ? "true" : "false",
         (int)s_ac.reg[aim::R_MODE], (int)s_ac.reg[aim::R_FAN], (int)s_ac.reg[aim::R_SET], cmds.c_str());
  fflush(stdout);
  const uint16_t *src = s_fb;
  if (!s_backlightOn) {
    src = s_blackFb;
  } else if (s_backlightDim) {
    // Same as the board: dim is 1/4 of the current backlight (not off).
    for (int i = 0; i < kW * kH; i++) {
      const uint16_t p = s_fb[i];
      s_dimFb[i] = (uint16_t)(((((p >> 11) & 0x1F) >> 2) << 11) | ((((p >> 5) & 0x3F) >> 2) << 5) |
                             ((p & 0x1F) >> 2));
    }
    src = s_dimFb;
  }
  fwrite(src, sizeof(uint16_t), kW * kH, stdout);
  fflush(stdout);
}

static bool parseButton(const char *name, touch::Button *out) {
  if (strcmp(name, "Power") == 0) { *out = touch::Button::Power; return true; }
  if (strcmp(name, "Setting") == 0) { *out = touch::Button::Setting; return true; }
  if (strcmp(name, "Left") == 0) { *out = touch::Button::Left; return true; }
  if (strcmp(name, "Up") == 0) { *out = touch::Button::Up; return true; }
  if (strcmp(name, "Down") == 0) { *out = touch::Button::Down; return true; }
  if (strcmp(name, "Right") == 0) { *out = touch::Button::Right; return true; }
  if (strcmp(name, "Ok") == 0) { *out = touch::Button::Ok; return true; }
  if (strcmp(name, "Back") == 0) { *out = touch::Button::Back; return true; }
  return false;
}

static bool savePpm(const char *path) {
  lv_obj_invalidate(lv_scr_act());
  lv_refr_now(nullptr);
  FILE *f = fopen(path, "wb");
  if (!f) return false;
  fprintf(f, "P6\n%d %d\n255\n", kW, kH);
  uint8_t row[kW * 3];
  for (int y = 0; y < kH; y++) {
    const uint16_t *src = s_fb + y * kW;
    for (int x = 0; x < kW; x++) {
      const uint16_t p = src[x];
      row[x * 3 + 0] = (uint8_t)((((p >> 11) & 0x1F) * 255 + 15) / 31);
      row[x * 3 + 1] = (uint8_t)((((p >> 5) & 0x3F) * 255 + 31) / 63);
      row[x * 3 + 2] = (uint8_t)(((p & 0x1F) * 255 + 15) / 31);
    }
    fwrite(row, 1, sizeof(row), f);
  }
  fclose(f);
  return true;
}

static int s_simSetSlot = 0;

static void openSettingsSection(int idx) {
  s_backlightOn = true;
  if (settingsIsOpen()) {
    for (int i = 0; i < 4; i++) {
      if (!ui_settings_screen::handle_back()) break;
    }
  }
  ui_settings_screen::set_state(s_rc);
  ui_settings_screen::ac_changed();
  lv_scr_load(s_settingsScreen);
  ui_settings_screen::on_show();
  const int slots = AcController::instance().enabled() ? 8 : 7;
  const int steps = (idx - s_simSetSlot + slots * 4) % slots;
  for (int i = 0; i < steps; i++) ui_settings_screen::handle_down();
  s_simSetSlot = idx;
  pumpPostKey();
}

// 기기 설정 is the PIN door. These shots are the pages behind it.
static void openEngineerPage(int page) {
  openSettingsSection(7);
  ui_settings_screen::enter_engineer();
  for (int i = 0; i < page; i++) ui_settings_screen::handle_down();
  pumpPostKey();
}

static bool applyPreset(const char *id) {
  s_backlightOn = true;
  init_mock_rc();
  init_mock_ac();
  AcController::instance().setLinkMode(AcController::LinkMode::On);
  if (settingsIsOpen()) {
    for (int i = 0; i < 4; i++) {
      if (!ui_settings_screen::handle_back()) break;
    }
  }

  if (strcmp(id, "ac_auto") == 0) {
    s_ac.reg[aim::R_MODE] = (uint16_t)aim::Mode::Auto;
    s_ac.reg[aim::R_FAN] = 0;
    s_ac.reg[aim::R_SET] = 240;
    s_ac.reg[aim::R_ROOM] = 232;
    s_acDirty = true;
    s_dashIndex = 3;
    showDashboard();
  } else if (strcmp(id, "ac_cool_low") == 0) {
    s_ac.reg[aim::R_MODE] = (uint16_t)aim::Mode::Cool;
    s_ac.reg[aim::R_FAN] = 1;
    s_ac.reg[aim::R_SET] = 240;
    s_ac.reg[aim::R_ROOM] = 251;
    s_acDirty = true;
    s_dashIndex = 3;
    showDashboard();
  } else if (strcmp(id, "ac_heat_mid") == 0) {
    s_ac.reg[aim::R_MODE] = (uint16_t)aim::Mode::Heat;
    s_ac.reg[aim::R_FAN] = 2;
    s_ac.reg[aim::R_SET] = 250;
    s_ac.reg[aim::R_ROOM] = 214;
    s_acDirty = true;
    s_dashIndex = 3;
    showDashboard();
  } else if (strcmp(id, "ac_cool_edit") == 0) {
    s_ac.reg[aim::R_MODE] = (uint16_t)aim::Mode::Cool;
    s_ac.reg[aim::R_FAN] = 3;
    s_ac.reg[aim::R_SET] = 220;
    s_ac.reg[aim::R_ROOM] = 265;
    s_acDirty = true;
    s_dashIndex = 3;
    showDashboard();
    pumpPostKey();
    ui_main_screen_samsung::handle_key(touch::Button::Ok);
    ui_main_screen_samsung::handle_key(touch::Button::Right);
    ui_main_screen_samsung::handle_key(touch::Button::Right);
  } else if (strcmp(id, "ac_trend") == 0) {
    s_dashIndex = 1;
    showDashboard();
  } else if (strcmp(id, "dash_a") == 0) {
    AcController::instance().setLinkMode(AcController::LinkMode::Off);
    s_dashIndex = 0;
    pumpPostKey();
    showDashboard();
  } else if (strcmp(id, "dash_b") == 0) {
    AcController::instance().setLinkMode(AcController::LinkMode::Off);
    s_dashIndex = 1;
    pumpPostKey();
    showDashboard();
  } else if (strcmp(id, "dash_c") == 0) {
    s_dashIndex = 2;
    showDashboard();
  } else if (strcmp(id, "draft_clean_bad") == 0) {
    s_ac.reg[aim::R_MODE] = (uint16_t)aim::Mode::Cool;
    s_ac.reg[aim::R_FAN] = 1;
    s_ac.reg[aim::R_SET] = 240;
    s_ac.reg[aim::R_ROOM] = 251;
    s_acDirty = true;
    ui_draft_clean::set_wifi_connected(false);
    ui_draft_clean::set_weather(tr("외기", "Outdoor"), 27.0f);
    ui_draft_clean::set_aqi(156, 3, tr("나쁨", "Bad"));
    ui_draft_clean::set_indoor(29.7f, 37);
    ui_draft_clean::set_sensors(11, 11, 1554, -1, -1);
    lv_scr_load(s_draftClean);
  } else if (strcmp(id, "draft_clean_normal") == 0) {
    s_ac.reg[aim::R_MODE] = (uint16_t)aim::Mode::Auto;
    s_ac.reg[aim::R_FAN] = 0;
    s_ac.reg[aim::R_SET] = 240;
    s_ac.reg[aim::R_ROOM] = 232;
    s_acDirty = true;
    ui_draft_clean::set_wifi_connected(true);
    ui_draft_clean::set_weather(tr("외기", "Outdoor"), 27.0f);
    ui_draft_clean::set_aqi(72, 2, tr("보통", "Moderate"));
    ui_draft_clean::set_indoor(23.5f, 44);
    ui_draft_clean::set_sensors(14, 18, 620, 95, 2);
    lv_scr_load(s_draftClean);
  } else if (strcmp(id, "draft_clean_good") == 0) {
    s_ac.reg[aim::R_MODE] = (uint16_t)aim::Mode::Auto;
    s_ac.reg[aim::R_FAN] = 0;
    s_ac.reg[aim::R_SET] = 240;
    s_ac.reg[aim::R_ROOM] = 232;
    s_acDirty = true;
    ui_draft_clean::set_wifi_connected(true);
    ui_draft_clean::set_weather(tr("외기", "Outdoor"), 22.0f);
    ui_draft_clean::set_aqi(38, 1, tr("좋음", "Good"));
    ui_draft_clean::set_indoor(23.5f, 44);
    ui_draft_clean::set_sensors(11, 24, 620, 65, 2);
    lv_scr_load(s_draftClean);
  } else if (strcmp(id, "draft_clock") == 0) {
    ui_draft_clock::tick();
    lv_scr_load(s_draftClock);
  } else if (strcmp(id, "set_air") == 0) {
    pumpPostKey();
    openSettingsSection(0);
  } else if (strcmp(id, "set_ac_auto") == 0) {
    s_ac.reg[aim::R_MODE] = (uint16_t)aim::Mode::Auto;
    s_ac.reg[aim::R_FAN] = 0;
    s_acDirty = true;
    pumpPostKey();
    openSettingsSection(1);
  } else if (strcmp(id, "set_ac_cool") == 0) {
    s_ac.reg[aim::R_MODE] = (uint16_t)aim::Mode::Cool;
    s_ac.reg[aim::R_FAN] = 2;
    s_acDirty = true;
    pumpPostKey();
    openSettingsSection(1);
  } else if (strcmp(id, "set_sched") == 0) {
    pumpPostKey();
    openSettingsSection(2);
  } else if (strcmp(id, "set_wifi") == 0) {
    pumpPostKey();
    openSettingsSection(3);
  } else if (strcmp(id, "set_filter") == 0) {
    pumpPostKey();
    openSettingsSection(4);
  } else if (strcmp(id, "set_clock") == 0) {
    pumpPostKey();
    openSettingsSection(5);
  } else if (strcmp(id, "set_lang") == 0) {
    pumpPostKey();
    openSettingsSection(6);
  } else if (strcmp(id, "set_eng") == 0) {
    pumpPostKey();
    openSettingsSection(7);
  } else if (strcmp(id, "eng_id") == 0) {
    openEngineerPage(0);
  } else if (strcmp(id, "eng_vsp") == 0) {
    openEngineerPage(1);
  } else if (strcmp(id, "eng_pin") == 0) {
    openEngineerPage(2);
  } else if (strcmp(id, "eng_ac") == 0) {
    openEngineerPage(3);
  } else if (strcmp(id, "eng_modes") == 0) {
    openEngineerPage(4);
  } else {
    return false;
  }
  pumpPostKey();
  return true;
}

static const char *const kGalleryIds[] = {
    "ac_auto", "ac_cool_low", "ac_heat_mid", "ac_cool_edit", "ac_trend",
    "dash_a", "dash_b", "dash_c",
    "draft_clean_bad", "draft_clean_normal", "draft_clean_good",
    "draft_clock",
    "set_air", "set_ac_auto", "set_ac_cool", "set_sched",
    "set_wifi", "set_filter", "set_clock", "set_lang", "set_eng",
    "eng_id", "eng_vsp", "eng_pin", "eng_ac", "eng_modes",
};

// Screens bake tr() at create time, so a language change rebuilds them.
// The active screen must not be the one being deleted.
static void reloadLanguage(ui_lang::Lang lang) {
  if (ui_lang::get() == lang) return;
  ui_lang::set(lang);
  lv_obj_t *hold = lv_obj_create(nullptr);
  lv_scr_load(hold);
  buildDashboards();
  buildSettings();
  lv_obj_del(hold);
}

static int writeGallery(const char *outDir, const char *suffix) {
  for (const char *id : kGalleryIds) {
    // Exit edit mode if previous preset was ac_cool_edit
    ui_main_screen_samsung::handle_key(touch::Button::Back);
    applyPreset(id);
    for (int t = 0; t < 10; t++) {
      ui_draft_clock::tick();
    }
    char path[512];
    snprintf(path, sizeof(path), "%s/%s%s.ppm", outDir, id, suffix);
    if (!savePpm(path)) {
      fprintf(stderr, "Failed to write %s\n", path);
      return 1;
    }
  }
  return 0;
}

static int runGallery(const char *outDir) {
  if (writeGallery(outDir, "")) return 1;
  reloadLanguage(ui_lang::Lang::En);
  return writeGallery(outDir, "_en");
}

// Temporary: drop the sleep ALPHA_8 onto the live firmware settings screen.
static void attachSleepProbe() {
  lv_obj_t *card = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(card);
  lv_obj_set_size(card, 200, 228);
  lv_obj_set_style_bg_color(card, lv_color_hex(0xFFFFFF), 0);
  lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(card, 18, 0);
  lv_obj_set_style_border_width(card, 1, 0);
  lv_obj_set_style_border_color(card, lv_color_hex(0xD8DEE4), 0);
  lv_obj_set_style_pad_all(card, 10, 0);
  lv_obj_align(card, LV_ALIGN_CENTER, 110, 36);

  lv_obj_t *img = lv_img_create(card);
  lv_img_set_src(img, &sleep_bed_clock);
  lv_obj_set_style_img_recolor(img, lv_color_hex(0x2B2F33), 0);
  lv_obj_set_style_img_recolor_opa(img, LV_OPA_COVER, 0);
  lv_obj_align(img, LV_ALIGN_TOP_MID, 0, 4);

  lv_obj_t *lbl = lv_label_create(card);
  lv_label_set_text(lbl, "TEMP");
  lv_obj_set_style_text_font(lbl, &ui_font_xs, 0);
  lv_obj_set_style_text_color(lbl, lv_color_hex(0x6B7280), 0);
  lv_obj_align(lbl, LV_ALIGN_BOTTOM_MID, 0, -2);
}

static void openSleepProbeScreen() {
  s_backlightOn = true;
  init_mock_rc();
  init_mock_ac();
  AcController::instance().setLinkMode(AcController::LinkMode::On);
  ui_settings_screen::set_state(s_rc);
  ui_settings_screen::ac_changed();
  lv_scr_load(s_settingsScreen);
  ui_settings_screen::on_show();
  ui_settings_screen::open_timer();
  ui_settings_screen::handle_down();
  ui_settings_screen::handle_right();
  ui_settings_screen::handle_right();
  pumpPostKey();
  attachSleepProbe();
  for (int i = 0; i < 6; i++) lv_timer_handler();
}

int main(int argc, char **argv) {
  const bool galleryMode = (argc >= 3 && strcmp(argv[1], "--gallery") == 0);
  const bool shotMode = (argc >= 3 && strcmp(argv[1], "--shot") == 0);
  if (!galleryMode && !shotMode) _setmode(_fileno(stdout), _O_BINARY);

  lv_init();
#if LV_USE_LOG
  lv_log_register_print_cb([](const char *buf) { fputs(buf, stderr); });
#endif
  lv_disp_draw_buf_init(&s_drawBuf, s_drawBufMem, nullptr, kW * 40);
  lv_disp_drv_init(&s_dispDrv);
  s_dispDrv.hor_res = kW;
  s_dispDrv.ver_res = kH;
  s_dispDrv.flush_cb = flush_cb;
  s_dispDrv.draw_buf = &s_drawBuf;
  lv_disp_drv_register(&s_dispDrv);

  s_wifi.state = WIFI::CONNECTED;
  snprintf(s_wifi.ssid, sizeof(s_wifi.ssid), "Cendori-Office");
  s_wifi.rssi = -52;
  snprintf(s_wifi.ip, sizeof(s_wifi.ip), "192.168.0.42");

  init_mock_rc();
  init_mock_ac();
  AcController::instance().init();

  buildDashboards();
  buildSettings();
  s_dashIndex = homeDashboard();
  showDashboard();
  for (int i = 0; i < 4; i++) lv_timer_handler();

  if (galleryMode) {
    return runGallery(argv[2]);
  }
  if (shotMode) {
    openSleepProbeScreen();
    return savePpm(argv[2]) ? 0 : 1;
  }

  char line[128];
  while (fgets(line, sizeof(line), stdin)) {
    char cmd[32] = {}, arg[32] = {};
    const int n = sscanf(line, "%31s %31s", cmd, arg);
    if (n <= 0) continue;
    if (strcmp(cmd, "QUIT") == 0) break;

    if (strcmp(cmd, "INIT") == 0 || strcmp(cmd, "TICK") == 0) {
      pumpPostKey();
      emitFrame();
      continue;
    }
    if (strcmp(cmd, "JUMP") == 0 && n >= 2) {
      const char *id = arg;
      char base[32];
      const size_t alen = strlen(arg);
      const bool en = alen > 3 && strcmp(arg + alen - 3, "_en") == 0;
      if (en) {
        snprintf(base, sizeof(base), "%.*s", (int)(alen - 3), arg);
        id = base;
      }
      if (en != ui_lang::en()) reloadLanguage(en ? ui_lang::Lang::En : ui_lang::Lang::Ko);
      ui_main_screen_samsung::handle_key(touch::Button::Back);
      applyPreset(id);
      ui_draft_clock::tick();
      emitFrame();
      continue;
    }
    if (strcmp(cmd, "SLEEP_END") == 0) {
      if (s_rc.night) s_sleepDueMs = millis();
      pumpPostKey();
      lv_obj_update_layout(lv_layer_top());
      emitFrame();
      continue;
    }
    if (strcmp(cmd, "OPEN_TIMER") == 0) {
      s_backlightOn = true;
      if (settingsIsOpen()) {
        for (int i = 0; i < 4; i++) {
          if (!ui_settings_screen::handle_back()) break;
        }
      }
      lv_scr_load(s_settingsScreen);
      ui_settings_screen::on_show();
      ui_settings_screen::open_timer();
      pumpPostKey();
      emitFrame();
      continue;
    }
    if (strcmp(cmd, "AC_LINK") == 0 && n >= 2) {
      const bool on = atoi(arg) != 0;
      AcController::instance().setLinkMode(on ? AcController::LinkMode::On : AcController::LinkMode::Off);
      pumpPostKey();
      if (!settingsIsOpen()) showDashboard();
      emitFrame();
      continue;
    }
    if (strcmp(cmd, "DASH") == 0 && n >= 2) {
      int d = atoi(arg);
      if (d >= 0 && d < kDashCount) {
        s_dashIndex = d;
        showDashboard();
      }
      pumpPostKey();
      emitFrame();
      continue;
    }

    touch::Button b;
    if (n >= 2 && parseButton(arg, &b)) {
      if (strcmp(cmd, "DOWN") == 0) {
        touch::s_pressed[(int)b] = true;
        onButtonPress(b);
      } else if (strcmp(cmd, "UP") == 0) {
        touch::s_pressed[(int)b] = false;
      } else if (strcmp(cmd, "TAP") == 0) {
        touch::s_pressed[(int)b] = true;
        onButtonPress(b);
        pumpPostKey();
        touch::s_pressed[(int)b] = false;
      }
      pumpPostKey();
      emitFrame();
    }
  }
  return 0;
}
