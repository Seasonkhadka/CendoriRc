#include "ui_erv_pick.h"

#include <lvgl.h>

#include <string>

#include "rc/RcCaps.h"
#include "rc/RcController.h"
#include "ui_lang.h"

using ui_lang::tr;

namespace ui_erv_pick {

namespace {

constexpr int kModes = 5;
const char *const kCmd[kModes] = {"ventilation", "bypass", "clean", "auto", "ai"};
const char *const kKo[kModes] = {"전열 모드", "바이패스", "청정모드", "자동모드", "AI 모드"};
const char *const kEn[kModes] = {"Ventilation", "Bypass", "Clean", "Auto", "AI Mode"};

int s_mode = -1;
int s_fan = -1;

// The mode as one of the 5 (양압 / 음압 count as 전열 / 바이패스).
int current_mode() {
  const RC::UiMode m = RcController::instance().getState().uiMode();
  if (m == RC::UI_POSITIVE || m == RC::UI_NEGATIVE) return RC::UI_VENTILATION;
  if (m == RC::UI_BP_POSITIVE || m == RC::UI_BP_NEGATIVE) return RC::UI_BYPASS;
  return m < kModes ? (int)m : 0;
}

// 자동 / AI / 양압 / 음압 pick the fan themselves (as on 환기 설정).
bool fan_by_rc(int mode) {
  if (mode == RC::UI_AUTO || mode == RC::UI_AI) return true;
  return s_mode < 0 && RcController::instance().getState().uiMode() >= RC::UI_POSITIVE;
}

}  // namespace

const char *mode_name(int mode) {
  if (mode < 0 || mode >= kModes) mode = 0;
  return tr(kKo[mode], kEn[mode]);
}

int step_mode(int dir) {
  int m = s_mode >= 0 ? s_mode : current_mode();
  for (int k = 0; k < kModes; k++) {
    m = (m + kModes + dir) % kModes;
    if (rc_caps::modeAllowed((RC::UiMode)m)) break;
  }
  s_mode = m;
  return m;
}

int step_fan(int dir) {
  if (fan_by_rc(s_mode >= 0 ? s_mode : current_mode())) return -1;
  int v = s_fan >= 0 ? s_fan : RcController::instance().getState().volume;
  v += dir;
  if (v < 1) v = 1;
  if (v > 3) v = 3;
  s_fan = v;
  return v;
}

int pending_mode() { return s_mode; }
int pending_fan() { return s_fan; }
bool has_pending() { return s_mode >= 0 || s_fan >= 0; }

void send() {
  RcController &rc = RcController::instance();
  if (s_mode >= 0 && s_mode != current_mode()) rc.setModeState(kCmd[s_mode]);
  const int mode = s_mode >= 0 ? s_mode : current_mode();
  if (s_fan >= 0 && !fan_by_rc(mode) && s_fan != rc.getState().volume) rc.setVolumeState(std::to_string(s_fan));
  s_mode = s_fan = -1;
}

void cancel() { s_mode = s_fan = -1; }

} // namespace ui_erv_pick
