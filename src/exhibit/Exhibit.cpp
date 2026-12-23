#include "Exhibit.h"

#if RC_EXHIBIT

#include <stdio.h>

#include "aim/AimConfig.h"

namespace exhibit {

static aim::AcState s_ac;
static uint32_t s_acEv;
static bool s_inited;

static void bump(uint32_t ev) { s_acEv |= ev; }

void init() {
  if (s_inited) return;
  s_inited = true;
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
  s_ac.reg[aim::R_REMOTE] = 1;
  s_acEv = aim::EV_LINK | aim::EV_VALUES;
  printf("[EXHIBIT] demo values (no ERV / AIM) - same as the UI simulator\n");
}

aim::AcState acSnapshot() {
  init();
  return s_ac;
}

uint32_t takeAcEvents() {
  init();
  const uint32_t e = s_acEv;
  s_acEv = 0;
  return e;
}

aim::Result setPower(bool on) {
  init();
  s_ac.reg[aim::R_POWER] = on ? 1 : 0;
  bump(aim::EV_VALUES);
  return aim::Result::Ok;
}

aim::Result setMode(aim::Mode m) {
  init();
  if ((uint8_t)m > (uint8_t)aim::Mode::Heat) return aim::Result::OutOfRange;
  s_ac.reg[aim::R_MODE] = (uint16_t)m;
  if (m == aim::Mode::Auto) s_ac.reg[aim::R_FAN] = 0;
  else if (s_ac.reg[aim::R_FAN] == 0) s_ac.reg[aim::R_FAN] = 1;
  bump(aim::EV_VALUES);
  return aim::Result::Ok;
}

aim::Result setTempX10(int t) {
  init();
  if (s_ac.mode() == aim::Mode::Fan) return aim::Result::NotInMode;
  s_ac.reg[aim::R_SET] = (uint16_t)t;
  bump(aim::EV_VALUES);
  return aim::Result::Ok;
}

aim::Result setFan(uint8_t fan) {
  init();
  if (fan >= AIM_FAN_STEPS) return aim::Result::OutOfRange;
  s_ac.reg[aim::R_FAN] = fan;
  bump(aim::EV_VALUES);
  return aim::Result::Ok;
}

void fillRc(RcDto &rc) {
  init();
  rc.linkLost = false;
  rc.errCode = 0;
  rc.fireAlarm = false;
  rc.rxMask |= (uint8_t)(RC::RX_D5 | RC::RX_D6);
  rc.outdoorTemp = 22;
  rc.filterInit = 20;
  rc.filterRemain = 19;
  rc.filterUsage = 1;
}

void fillSensors(RC::SensorCache &c, int &tvocPpb) {
  init();
  c.hasTemp = true;
  c.tempC = 23.5f;
  c.humidity = 44.0f;
  c.hasCo2 = true;
  c.co2 = 620;
  c.hasVoc = true;
  c.tvoc = 210;
  tvocPpb = 95;
  c.hasPm = true;
  c.pm25 = 14;
  c.pm10 = 18;
  c.pm1 = 9;
  c.hasCo = true;
  c.co = 2;
}

}  // namespace exhibit

#endif
