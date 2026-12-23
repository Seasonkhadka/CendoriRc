/*
 * Dashboard A, Samsung AC link ON (see header). AC values: AcController
 * snapshot only. 환기 values: RcDto only. Nothing here invents a value.
 */
#include "ui_main_screen_samsung.h"

#include <stdio.h>

#include <string>

#include "aim/AcController.h"
#include "rc/RcCaps.h"
#include "fonts/ui_fonts.h"
#include "rc/RcConfig.h"
#include "rc/RcController.h"
#include "rc/RcDto.h"
#include "ui_dashboard_chrome.h"
#include "ui_icons.h"
#include "ui_lang.h"
#include "ui_format.h"
#include "ui_theme.h"
#include "ui_widgets.h"
#include "ui_ac_text.h"

using namespace ui_theme;
using ui_lang::tr;
using aim::AcState;
using aim::Link;
using aim::Mode;

namespace ui_main_screen_samsung {

namespace {

constexpr int kModes = 5;
using ui_ac_text::kModeKo;
using ui_ac_text::kModeEn;
using ui_ac_text::kFanKo;
using ui_ac_text::kFanEn;
using ui_ac_text::formatX10;
const char *const kAcUp[kModes] = {"AUTO", "COOL", "DRY", "FAN", "HEAT"};
const uint32_t kAcColor[kModes] = {0x7DEEFA, 0x5B9BFF, 0x34D399, 0xC5D0E0, 0xFF9440};
const char *const kLvlKo[4] = {"정지", "약", "중", "강"};
const char *const kLvlEn[4] = {"Off", "Low", "Mid", "High"};

// 환기 modes editable here (양압 / 음압 need the settings wizard, AI later).
constexpr int kVentModes = 4;
const RC::UiMode kVentMode[kVentModes] = {RC::UI_VENTILATION, RC::UI_BYPASS, RC::UI_CLEAN, RC::UI_AUTO};
const char *const kVentCmd[kVentModes] = {"ventilation", "bypass", "clean", "auto"};

constexpr uint32_t kMsgMs = 2500;
constexpr uint32_t kAcRegs = aim::bit(aim::R_POWER) | aim::bit(aim::R_MODE) | aim::bit(aim::R_SET) |
                             aim::bit(aim::R_FAN) | aim::bit(aim::R_SWING) | aim::bit(aim::R_PURIFY);

// ---- state (copies of the real sources) -------------------------------------

AcState s_ac;  // link Off until main.cpp feeds the first snapshot

struct Erv {
  bool known = false;
  bool running = false;
  int uiMode = 0;
  int volume = 0;     // user setting 0..3
  int effVolume = 0;  // what runs (auto / sleep)
  char badge[40] = "";
  int filterPct = -1;  // -1 = no filter info
  int resvKind = 0;    // 0 none, 1 start, 2 stop reservation
  int resvMin = 0;
  bool locked = false;  // 잠금
};
Erv s_erv;

// popups
bool s_lostAcked = false;     // closed with OK or after AIM_LOST_POPUP_S
uint32_t s_lostShownAt = 0;
uint16_t s_errAcked = 0;      // error code whose popup was closed
uint32_t s_searchSince = 0;   // Link::Searching since (0 = not searching)
bool s_lastLost = false;

// focus / edit
int s_focus = -1;  // -1 none (◀ ▶ change the dashboard), 0 냉난방, 1 환기
bool s_editing = false;
int s_item = 0;   // AC: 0 temp 1 mode 2 fan / 환기: 0 mode 1 fan
int s_eMode = 0, s_eTemp = 0, s_eFan = 0;
int s_eVMode = -1, s_eVol = 1;
uint32_t s_lastKey = 0;
const char *s_msg = nullptr;  // short notice on a card ("변경할 수 없음")
int s_msgCard = 0;
uint32_t s_msgUntil = 0;

// ---- widgets ------------------------------------------------------------------

lv_obj_t *s_screen = nullptr;
lv_timer_t *s_timer = nullptr;

lv_obj_t *s_aqiNum = nullptr, *s_aqiStatus = nullptr, *s_aqiArc = nullptr;
lv_obj_t *s_aqiTemp = nullptr, *s_aqiRh = nullptr;
lv_obj_t *s_aqiCard = nullptr, *s_mid = nullptr;  // left card / middle row (dashboard B docks its trend card here)

lv_obj_t *s_topStatus = nullptr;
lv_obj_t *s_topWarn = nullptr, *s_topWarnText = nullptr, *s_topFilter = nullptr;

lv_obj_t *s_pop = nullptr, *s_popTri = nullptr, *s_popBang = nullptr;
lv_obj_t *s_popTitle = nullptr, *s_popCode = nullptr, *s_popBody = nullptr, *s_popFoot = nullptr;
lv_point_t s_triPts[4] = {{30, 2}, {58, 50}, {2, 50}, {30, 2}};

lv_obj_t *s_acCard = nullptr, *s_acBody = nullptr;
lv_obj_t *s_acDot = nullptr, *s_acBadge = nullptr, *s_acBadgeSlot = nullptr;
lv_obj_t *s_acApply = nullptr;
lv_obj_t *s_acTempSlot = nullptr, *s_acTemp = nullptr;
lv_obj_t *s_acFanSlot = nullptr, *s_acFanBar[AIM_FAN_STEPS] = {}, *s_acFanLbl[AIM_FAN_STEPS] = {};
lv_obj_t *s_acIndoor = nullptr, *s_acStatus = nullptr, *s_acHint = nullptr;
lv_obj_t *s_acRun = nullptr, *s_acRunDot = nullptr;  // bottom right: "● 운전 중" / "● 꺼짐" or a notice

lv_obj_t *s_aiLine = nullptr;  // reserved for AI integration: built, hidden

lv_obj_t *s_vCard = nullptr, *s_vBody = nullptr;
lv_obj_t *s_vBadgeSlot = nullptr, *s_vBadge = nullptr, *s_vMsg = nullptr;
lv_obj_t *s_vFanSlot = nullptr, *s_vSeg[3] = {}, *s_vLvl = nullptr;
lv_obj_t *s_vFilter = nullptr, *s_vLock = nullptr, *s_vResv = nullptr, *s_vResvText = nullptr, *s_vHint = nullptr;
lv_obj_t *s_vRun = nullptr, *s_vRunDot = nullptr, *s_vRunText = nullptr;  // "● 운전 중" / "● 꺼짐"

// ---- helpers ------------------------------------------------------------------

using ui_widgets::make_plain;
using ui_widgets::make_label;

lv_obj_t *make_card(lv_obj_t *parent, lv_coord_t w, lv_coord_t h) {
  lv_obj_t *card = make_plain(parent);
  lv_obj_set_size(card, w, h);
  lv_obj_set_style_bg_color(card, c(CARD_BG), 0);
  lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(card, 14, 0);
  lv_obj_set_style_border_width(card, 1, 0);
  lv_obj_set_style_border_color(card, c(BORDER), 0);
  return card;
}

// Edit "slot": invisible frame that gets a cyan outline while its field is edited.
lv_obj_t *make_slot(lv_obj_t *parent, lv_coord_t x, lv_coord_t y, lv_coord_t w, lv_coord_t h) {
  lv_obj_t *s = make_plain(parent);
  lv_obj_set_pos(s, x, y);
  lv_obj_set_size(s, w, h);
  lv_obj_set_style_radius(s, 8, 0);
  lv_obj_set_style_border_color(s, c(ACCENT_CYAN), 0);
  lv_obj_set_style_border_width(s, 0, 0);
  return s;
}

void set_slot(lv_obj_t *s, bool on) {
  if (s) lv_obj_set_style_border_width(s, on ? 2 : 0, 0);
}

// Focus frame: cyan border + glow (slide 8).
void set_focus_frame(lv_obj_t *card, bool on) {
  if (!card) return;
  lv_obj_set_style_border_color(card, c(on ? ACCENT_CYAN : BORDER), 0);
  lv_obj_set_style_border_width(card, on ? 2 : 1, 0);
  lv_obj_set_style_shadow_width(card, on ? 14 : 0, 0);
  lv_obj_set_style_shadow_color(card, c(ACCENT_CYAN), 0);
  lv_obj_set_style_shadow_opa(card, LV_OPA_40, 0);
}

// "▲▼ 항목 · ◀▶ 변경 · OK 저장 · ↵ 취소" key hint (symbols from Montserrat).
lv_obj_t *make_hint(lv_obj_t *parent) {
  lv_obj_t *row = make_plain(parent);
  lv_obj_set_size(row, LV_SIZE_CONTENT, 18);
  lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(row, 3, 0);
  make_label(row, LV_SYMBOL_UP LV_SYMBOL_DOWN, &lv_font_montserrat_14, ACCENT_CYAN);
  make_label(row, tr("항목 ·", "Item ·"), &ui_font_xs, TEXT_SECONDARY);
  make_label(row, LV_SYMBOL_LEFT LV_SYMBOL_RIGHT, &lv_font_montserrat_14, ACCENT_CYAN);
  make_label(row, tr("변경 ·", "Change ·"), &ui_font_xs, TEXT_SECONDARY);
  make_label(row, "OK", &ui_font_xs, ACCENT_CYAN);
  make_label(row, tr("저장 ·", "Save ·"), &ui_font_xs, TEXT_SECONDARY);
  make_label(row, LV_SYMBOL_NEW_LINE, &lv_font_montserrat_14, ACCENT_CYAN);
  make_label(row, tr("취소", "Cancel"), &ui_font_xs, TEXT_SECONDARY);
  lv_obj_add_flag(row, LV_OBJ_FLAG_HIDDEN);
  return row;
}

void show(lv_obj_t *o, bool on) {
  if (!o) return;
  if (on) lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

// Running sign (user 2026-12-22: bigger, on both cards): a drawn dot (the fonts have
// no ●) and a label. Not inside the card body, so it is not dimmed with the values.
lv_obj_t *make_run_row(lv_obj_t *parent, lv_obj_t **dot, lv_obj_t **label) {
  lv_obj_t *row = make_plain(parent);
  lv_obj_set_size(row, 300, 24);  // fixed width, contents pushed to the right end
  lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(row, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(row, 6, 0);
  *dot = make_plain(row);
  lv_obj_set_size(*dot, 10, 10);
  lv_obj_set_style_radius(*dot, 5, 0);
  lv_obj_set_style_bg_opa(*dot, LV_OPA_COVER, 0);
  *label = make_label(row, "", &ui_font_sm, TEXT_SECONDARY);
  return row;
}

// state 1 = running (green, big), 0 = off (grey, big), -1 = a notice (small, no dot).
void set_run(lv_obj_t *dot, lv_obj_t *label, int state, const char *text, uint32_t col) {
  show(dot, state >= 0);
  if (state >= 0) lv_obj_set_style_bg_color(dot, c(state ? GOOD : TEXT_DIM), 0);
  lv_obj_set_style_text_font(label, state >= 0 ? &ui_font_sm : &ui_font_xs, 0);
  lv_obj_set_style_text_color(label, c(state == 1 ? GOOD : col), 0);
  lv_label_set_text(label, text);
}

int temp_min(int mode) { return aim::AimClient::tempMinX10((Mode)mode); }

void clamp_edit_temp() {
  if (s_eTemp < temp_min(s_eMode)) s_eTemp = temp_min(s_eMode);
  if (s_eTemp > AIM_TEMP_MAX_X10) s_eTemp = AIM_TEMP_MAX_X10;
}

void clamp_edit_fan() {
  if (s_eMode == (int)Mode::Auto) s_eFan = 0;
  else if (s_eFan < 1 || s_eFan >= AIM_FAN_STEPS) s_eFan = 1;
}

void notice(int card, const char *msg) {
  s_msg = msg;
  s_msgCard = card;
  s_msgUntil = lv_tick_get() + kMsgMs;
}

bool link_on() { return s_ac.link != Link::Off; }
// The 냉난방 card can be framed: linked, or 삼성 연동 AUTO / ON with no AIM
// found yet (power on it probes again, user 2026-12-22).
bool ac_card_usable() { return link_on() || AcController::instance().linkMode() != aim::LinkMode::Off; }
bool ac_probing() { return !link_on() && AcController::instance().probing(); }

// Lost: the AIM does not answer, the AIM lost the AC, or it has been
// searching longer than the AIM's own 3-minute link-loss time.
bool ac_lost() {
  if (s_ac.link == Link::AimLost || s_ac.link == Link::NoReply) return true;
  return s_ac.link == Link::Searching && s_searchSince &&
         lv_tick_get() - s_searchSince >= AIM_SEARCH_POPUP_S * 1000u;
}

// Which popup is due: 통신 끊김 first, then 에어컨 에러 (slide 20).
int due_popup() {
  if (!link_on()) return 0;
  if (ac_lost()) return s_lostAcked ? 0 : 1;
  if (s_ac.controllable() && s_ac.errorCode() && s_ac.errorCode() != s_errAcked) return 2;
  return 0;
}

// ---- render -------------------------------------------------------------------

void render_ac() {
  const AcState &a = s_ac;
  const bool data = a.everValid;
  const bool edit = s_editing && s_focus == 0;
  const int mode = edit ? s_eMode : (int)a.mode();
  const int temp = edit ? s_eTemp : a.setX10();
  const int fan = edit ? s_eFan : (int)a.fan();
  char buf[64];

  if (!data) {
    lv_label_set_text(s_acBadge, "--");
    lv_obj_set_style_bg_color(s_acDot, c(TEXT_DIM), 0);
    lv_label_set_text(s_acTemp, "--");
  } else {
    // "<  냉방  >" / "<  COOL  >": one language only (user 2026-12-22). ◀ ▶ change the mode (OK first to edit)
    snprintf(buf, sizeof(buf), "<  %s  >", ui_lang::en() ? kAcUp[mode] : kModeKo[mode]);
    lv_label_set_text(s_acBadge, buf);
    lv_obj_set_style_bg_color(s_acDot, c(kAcColor[mode]), 0);
    if (mode == (int)Mode::Fan) snprintf(buf, sizeof(buf), "--");  // 송풍: no set temp
    else formatX10(buf, sizeof(buf), temp);
    lv_label_set_text(s_acTemp, buf);
  }
  lv_obj_set_style_opa(s_acTempSlot, data && mode == (int)Mode::Fan ? LV_OPA_30 : LV_OPA_COVER, 0);

  const bool autoMode = data && mode == (int)Mode::Auto;
  show(s_acFanBar[0], autoMode);
  show(s_acFanLbl[0], autoMode);
  if (autoMode) {
    lv_obj_set_style_bg_color(s_acFanBar[0], c(ACCENT_CYAN), 0);
    lv_obj_set_style_text_color(s_acFanLbl[0], c(TEXT_PRIMARY), 0);
  }
  for (int i = 1; i < AIM_FAN_STEPS; i++) {
    show(s_acFanBar[i], !autoMode);
    show(s_acFanLbl[i], !autoMode);
    const bool lit = data && !autoMode && i == fan;
    lv_obj_set_style_bg_color(s_acFanBar[i], c(lit ? ACCENT_CYAN : TRACK), 0);
    lv_obj_set_style_text_color(s_acFanLbl[i], c(lit ? TEXT_PRIMARY : TEXT_DIM), 0);
  }

  char t[16];
  if (data && (a.validMask & aim::bit(aim::R_ROOM))) formatX10(t, sizeof(t), a.roomX10());
  else snprintf(t, sizeof(t), "--");
  snprintf(buf, sizeof(buf), tr("실내 %s°C (에어컨 센서)", "Indoor %s°C (AC sensor)"), t);
  lv_label_set_text(s_acIndoor, buf);

  // No data / link lost: grey (last values); off: much dimmer (user 2026-12-22).
  lv_obj_set_style_opa(s_acBody, !a.controllable() ? LV_OPA_30 : (!a.power() && !edit) ? LV_OPA_30 : LV_OPA_COVER, 0);

  uint32_t col = TEXT_SECONDARY;
  int run = -1;  // 1 운전 중, 0 꺼짐, -1 a notice
  const char *txt;
  if (s_msg && s_msgCard == 0) {
    txt = s_msg;
    col = WARN;
  } else if (!data && (a.link == Link::Searching || ac_probing())) {
    txt = tr("에어컨 찾는 중...", "Searching for the AC...");
    col = TEXT_DIM;
  } else if (!a.controllable()) {
    txt = data ? tr("통신 끊김 · 재연결 대기", "No link · reconnecting") : tr("에어컨 응답 없음", "No reply from the AC");
    col = TEXT_DIM;
  } else if (a.refusedMask & kAcRegs) {  // cool <-> heat not taken after all retries
    txt = tr("변경 불가 · 에어컨 값 표시", "Cannot change · AC value shown");
    col = WARN;
  } else if (a.failedMask & kAcRegs) {
    txt = tr("적용 안 됨 · 다시 시도해 주세요", "Not applied · try again");
    col = WARN;
  } else if (a.errorCode()) {
    snprintf(buf, sizeof(buf), tr("에어컨 에러 E%u", "AC error E%u"), a.errorCode());
    txt = buf;
    col = DANGER;
  } else {
    run = a.power() ? 1 : 0;
    txt = a.power() ? tr("운전 중", "Running") : tr("꺼짐", "Off");
  }
  set_run(s_acRunDot, s_acStatus, run, txt, col);

  show(s_acRun, !edit);
  show(s_acIndoor, !edit);
  show(s_acHint, edit);
  set_slot(s_acTempSlot, edit && s_item == 0);
  set_slot(s_acBadgeSlot, edit && s_item == 1);
  set_slot(s_acFanSlot, edit && s_item == 2);
  show(s_acApply, a.controllable() && (a.pendingMask & kAcRegs));
}

void render_vent() {
  const Erv &v = s_erv;
  const bool edit = s_editing && s_focus == 1;
  char buf[64];

  if (edit && s_eVMode >= 0) {
    const int vm = kVentMode[s_eVMode];
    snprintf(buf, sizeof(buf), "<  %s  >", ui_lang::en() ? ui_format::mode_en(vm) : ui_format::mode_ko(vm));  // one language only
    lv_label_set_text(s_vBadge, buf);
  } else if (v.known) {
    snprintf(buf, sizeof(buf), "<  %s  >", v.badge);  // ◀ ▶ change the mode (OK first to edit)
    lv_label_set_text(s_vBadge, buf);
  } else {
    lv_label_set_text(s_vBadge, "--");
  }

  const int lvl = edit ? s_eVol : (v.running ? v.effVolume : 0);
  for (int i = 0; i < 3; i++) lv_obj_set_style_bg_color(s_vSeg[i], c(i < lvl ? 0xE6F7FA : TRACK), 0);
  lv_label_set_text(s_vLvl, v.known ? tr(kLvlKo[lvl], kLvlEn[lvl]) : "--");

  if (v.filterPct >= 0) {
    snprintf(buf, sizeof(buf), tr("필터 %d%%", "Filter %d%%"), v.filterPct);
    lv_label_set_text(s_vFilter, buf);
    lv_obj_set_style_text_color(s_vFilter, c(v.filterPct <= 10 ? WARN : GOOD), 0);
  }
  show(s_vFilter, v.filterPct >= 0);
  show(s_vLock, v.locked);

  if (v.resvKind) {
    snprintf(buf, sizeof(buf), "%s %d:%02d",
             v.resvKind == 1 ? tr("가동예약", "Start in") : v.resvKind == 2 ? tr("정지예약", "Stop in") : tr("취침 모드", "Sleep"),
             v.resvMin / 60, v.resvMin % 60);
    lv_label_set_text(s_vResvText, buf);
  }
  lv_obj_set_style_opa(s_vBody, (v.running || edit) ? LV_OPA_COVER : LV_OPA_30, 0);  // off: much dimmer
  if (v.known) set_run(s_vRunDot, s_vRunText, v.running ? 1 : 0, v.running ? tr("운전 중", "Running") : tr("꺼짐", "Off"), TEXT_SECONDARY);
  show(s_vRun, v.known && !edit);  // the key hint takes the bottom line while editing
  lv_obj_align(s_vRun, LV_ALIGN_BOTTOM_RIGHT, v.locked ? -48 : -12, -6);  // same place as the AC's; left of the lock

  // While the card is edited the key hint takes the bottom line: the timer / sleep
  // row moves up above it instead of hiding (user 2026-12-18).
  lv_obj_align(s_vResv, LV_ALIGN_BOTTOM_LEFT, 14, edit ? -30 : -8);
  show(s_vResv, v.resvKind);
  show(s_vHint, edit);
  const bool msg = s_msg && s_msgCard == 1;
  if (msg) lv_label_set_text(s_vMsg, s_msg);
  show(s_vMsg, msg);
  set_slot(s_vBadgeSlot, edit && s_item == 0);
  set_slot(s_vFanSlot, edit && s_item == 1);
}

void render_top() {
  if (!s_topStatus) return;
  const AcState &a = s_ac;
  char ac[40], buf[96];
  if (!a.everValid) {
    // Never answered yet: the RC keeps polling, so it says so.
    snprintf(ac, sizeof(ac), "%s", a.link == Link::Searching ? tr("에어컨 찾는 중", "AC searching") : tr("에어컨 --", "AC --"));
  } else if (!a.controllable()) {
    snprintf(ac, sizeof(ac), "%s", tr("에어컨 --", "AC --"));
  } else if (!a.power()) {
    snprintf(ac, sizeof(ac), "%s", tr("에어컨 꺼짐", "AC off"));
  } else {
    const int m = (int)a.mode();
    if (m == (int)Mode::Fan) {
      snprintf(ac, sizeof(ac), "%s", tr(kModeKo[m], kModeEn[m]));
    } else {
      char t[12];
      formatX10(t, sizeof(t), a.setX10());
      snprintf(ac, sizeof(ac), "%s %s°C", tr(kModeKo[m], kModeEn[m]), t);
    }
  }
  (void)buf;
  lv_label_set_text(s_topStatus, "");  // no mode / temp summary at the top (user 2026-12-22)

  // Right end: "⚠ 에어컨" on error / lost link, AC filter alarm, else the
  // shared ERV filter text (slides 5, 17, 20).
  const bool bad = ac_lost() || (a.controllable() && a.errorCode());
  const bool filt = !bad && a.controllable() && a.filterAlarm();
  show(s_topWarn, bad || filt);
  show(s_topFilter, !(bad || filt));
  if (s_topWarnText) {
    lv_label_set_text(s_topWarnText, bad ? tr("에어컨", "AC") : tr("에어컨 필터 청소", "Clean AC filter"));
    const uint32_t wc = bad ? DANGER : WARN;
    lv_obj_set_style_text_color(s_topWarnText, c(wc), 0);
    lv_obj_set_style_text_color(lv_obj_get_child(s_topWarn, 0), c(wc), 0);
  }
}

void render_popup() {
  const int p = due_popup();
  show(s_pop, p != 0);
  if (!p) return;
  const uint32_t ic = p == 2 ? DANGER : WARN;
  lv_obj_set_style_line_color(s_popTri, c(ic), 0);
  lv_obj_set_style_text_color(s_popBang, c(ic), 0);
  char buf[48];
  if (p == 2) {
    lv_label_set_text(s_popTitle, tr("에어컨 점검이 필요합니다", "The air conditioner needs service"));
    snprintf(buf, sizeof(buf), tr("에러 코드 E%u", "Error code E%u"), s_ac.errorCode());
    lv_label_set_text(s_popCode, buf);
    show(s_popCode, true);
    lv_label_set_text(s_popBody, tr("삼성 서비스센터에 에러 코드를 알려 주세요", "Tell the Samsung service center this code"));
    lv_label_set_text(s_popFoot, tr("OK 확인 · 환기는 계속 운전합니다", "OK Close · Ventilation keeps running"));
  } else {
    lv_label_set_text(s_popTitle, tr("에어컨과 연결이 끊겼습니다", "Lost connection to the air conditioner"));
    show(s_popCode, false);
    lv_label_set_text(s_popBody, tr("냉난방 칸은 마지막 상태를 회색으로 표시합니다\n통신이 돌아오면 자동으로 다시 연결합니다",
                                    "The A/C card shows the last state in grey\nIt reconnects by itself when the link is back"));
    lv_label_set_text(s_popFoot, tr("OK 확인 · Engineer Mode > 삼성 연동에서 점검",
                                    "OK Close · Check in Engineer Mode > Samsung link"));
  }
}

void render() {
  if (!s_screen) return;
  render_popup();
  set_focus_frame(s_acCard, s_focus == 0);
  set_focus_frame(s_vCard, s_focus == 1);
  render_ac();
  render_vent();
  render_top();
}

// ---- build --------------------------------------------------------------------

constexpr lv_coord_t kLeftCardW = 320;

void build_aqi(lv_obj_t *row) {
  lv_obj_t *card = make_card(row, kLeftCardW, LV_PCT(100));
  s_aqiCard = card;
  lv_obj_set_style_pad_all(card, 14, 0);
  lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);

  lv_obj_t *head = make_plain(card);
  lv_obj_set_size(head, LV_PCT(100), 26);
  lv_obj_set_flex_flow(head, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_column(head, 6, 0);
  make_label(head, "AQI", &ui_font_md, TEXT_SECONDARY);
  s_aqiNum = make_label(head, "--", &ui_font_md, TEXT_PRIMARY);
  make_label(head, "/", &ui_font_md, TEXT_DIM);
  s_aqiStatus = make_label(head, "-", &ui_font_md, AQI_NONE);

  lv_obj_t *w = make_plain(card);
  lv_obj_set_size(w, LV_PCT(100), 238);

  lv_obj_t *meter = lv_meter_create(w);
  lv_obj_remove_style_all(meter);
  lv_obj_set_size(meter, 190, 190);
  lv_obj_center(meter);
  lv_obj_clear_flag(meter, LV_OBJ_FLAG_CLICKABLE);
  lv_meter_scale_t *sc = lv_meter_add_scale(meter);
  lv_meter_set_scale_range(meter, sc, 0, 100, 270, 135);
  lv_meter_set_scale_ticks(meter, sc, 33, 2, 8, c(TEXT_DIM));
  lv_meter_set_scale_major_ticks(meter, sc, 4, 3, 16, c(TEXT_PRIMARY), 0);
  lv_obj_set_style_text_opa(meter, LV_OPA_TRANSP, LV_PART_TICKS);

  s_aqiArc = lv_arc_create(w);
  lv_obj_remove_style_all(s_aqiArc);
  lv_obj_set_size(s_aqiArc, 140, 140);
  lv_obj_center(s_aqiArc);
  lv_obj_clear_flag(s_aqiArc, LV_OBJ_FLAG_CLICKABLE);
  lv_arc_set_bg_angles(s_aqiArc, 135, 45);
  lv_arc_set_range(s_aqiArc, 0, 100);
  lv_arc_set_value(s_aqiArc, 0);
  lv_obj_remove_style(s_aqiArc, NULL, LV_PART_KNOB);
  lv_obj_set_style_arc_width(s_aqiArc, 7, LV_PART_MAIN);
  lv_obj_set_style_arc_color(s_aqiArc, c(TRACK), LV_PART_MAIN);
  lv_obj_set_style_arc_rounded(s_aqiArc, true, LV_PART_MAIN);
  lv_obj_set_style_arc_width(s_aqiArc, 7, LV_PART_INDICATOR);
  lv_obj_set_style_arc_color(s_aqiArc, c(ACCENT_CYAN), LV_PART_INDICATOR);
  lv_obj_set_style_arc_rounded(s_aqiArc, true, LV_PART_INDICATOR);

  s_aqiTemp = make_label(w, "--", &ui_font_xxl, TEXT_PRIMARY);
  lv_obj_align(s_aqiTemp, LV_ALIGN_CENTER, 0, -14);
  s_aqiRh = make_label(w, "--", &ui_font_sm, TEXT_SECONDARY);
  lv_obj_align(s_aqiRh, LV_ALIGN_CENTER, 0, 20);
}

void build_ac(lv_obj_t *col) {
  s_acCard = make_card(col, LV_PCT(100), 116);
  lv_obj_set_flex_grow(s_acCard, 1);  // takes the hidden AI line's space
  make_label(s_acCard, tr("냉난방", "A/C"), &ui_font_xs, TEXT_DIM);
  lv_obj_set_pos(lv_obj_get_child(s_acCard, 0), 14, 9);

  // Everything that dims when off / greyed when no link.
  s_acBody = make_plain(s_acCard);
  lv_obj_set_size(s_acBody, LV_PCT(100), LV_PCT(100));
  lv_obj_add_flag(s_acBody, LV_OBJ_FLAG_OVERFLOW_VISIBLE);

  s_acBadgeSlot = make_slot(s_acBody, 66, 3, 180, 26);
  s_acDot = make_plain(s_acBadgeSlot);
  lv_obj_set_size(s_acDot, 8, 8);
  lv_obj_set_style_radius(s_acDot, 4, 0);
  lv_obj_set_style_bg_opa(s_acDot, LV_OPA_COVER, 0);
  lv_obj_align(s_acDot, LV_ALIGN_LEFT_MID, 8, 0);
  s_acBadge = make_label(s_acBadgeSlot, "--", &ui_font_sm, TEXT_PRIMARY);
  lv_obj_align(s_acBadge, LV_ALIGN_LEFT_MID, 22, 0);
  lv_obj_set_width(s_acBadgeSlot, LV_SIZE_CONTENT);  // the frame fits the mode name
  lv_obj_set_style_pad_right(s_acBadgeSlot, 10, 0);

  s_acTempSlot = make_slot(s_acBody, 10, 34, 140, 52);
  s_acTemp = make_label(s_acTempSlot, "--", &ui_font_xxl, TEXT_PRIMARY);
  lv_obj_align(s_acTemp, LV_ALIGN_LEFT_MID, 8, 0);
  lv_obj_t *unit = make_label(s_acTempSlot, "°C", &ui_font_sm, TEXT_PRIMARY);
  lv_obj_align(unit, LV_ALIGN_LEFT_MID, 96, 8);

  lv_obj_t *wind = make_label(s_acBody, tr("바람세기", "Fan speed"), &ui_font_xs, TEXT_SECONDARY);
  lv_obj_set_pos(wind, 232, 32);
  s_acFanSlot = make_slot(s_acBody, 226, 50, 200, 38);
  // [0]: 자동모드 전용 단일 막대바 (2/3 길이)
  s_acFanBar[0] = make_plain(s_acFanSlot);
  lv_obj_set_size(s_acFanBar[0], 126, 8);
  lv_obj_set_pos(s_acFanBar[0], 6, 6);
  lv_obj_set_style_radius(s_acFanBar[0], 4, 0);
  lv_obj_set_style_bg_opa(s_acFanBar[0], LV_OPA_COVER, 0);
  s_acFanLbl[0] = make_label(s_acFanSlot, tr(kFanKo[0], kFanEn[0]), &ui_font_xs, TEXT_DIM);
  lv_obj_set_width(s_acFanLbl[0], 126);
  lv_obj_set_style_text_align(s_acFanLbl[0], LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_pos(s_acFanLbl[0], 6, 17);
  lv_obj_add_flag(s_acFanBar[0], LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_flag(s_acFanLbl[0], LV_OBJ_FLAG_HIDDEN);
  // [1..3]: 자동모드 외 3단계 (약 / 중 / 강)
  for (int i = 1; i < AIM_FAN_STEPS; i++) {
    const int j = i - 1;
    s_acFanBar[i] = make_plain(s_acFanSlot);
    lv_obj_set_size(s_acFanBar[i], 57, 8);
    lv_obj_set_pos(s_acFanBar[i], 6 + j * 65, 6);
    lv_obj_set_style_radius(s_acFanBar[i], 4, 0);
    lv_obj_set_style_bg_opa(s_acFanBar[i], LV_OPA_COVER, 0);
    s_acFanLbl[i] = make_label(s_acFanSlot, tr(kFanKo[i], kFanEn[i]), &ui_font_xs, TEXT_DIM);
    lv_obj_set_width(s_acFanLbl[i], 60);
    lv_obj_set_style_text_align(s_acFanLbl[i], LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(s_acFanLbl[i], 4 + j * 65, 17);
  }

  s_acIndoor = make_label(s_acBody, "", &ui_font_xs, TEXT_SECONDARY);
  lv_obj_align(s_acIndoor, LV_ALIGN_BOTTOM_LEFT, 14, -8);

  // Not dimmed: status / hint / applying.
  s_acRun = make_run_row(s_acCard, &s_acRunDot, &s_acStatus);
  lv_obj_align(s_acRun, LV_ALIGN_BOTTOM_RIGHT, -12, -6);
  s_acHint = make_hint(s_acCard);
  lv_obj_align(s_acHint, LV_ALIGN_BOTTOM_RIGHT, -10, -6);
  s_acApply = make_label(s_acCard, tr("적용 중...", "Applying..."), &ui_font_xs, WARN);
  lv_obj_align(s_acApply, LV_ALIGN_TOP_RIGHT, -12, 9);
  lv_obj_add_flag(s_acApply, LV_OBJ_FLAG_HIDDEN);
}

// AI status line (slide 11): space kept for AI integration, hidden for now.
void build_ai_line(lv_obj_t *col) {
  s_aiLine = make_plain(col);
  lv_obj_set_size(s_aiLine, LV_PCT(100), 26);
  lv_obj_add_flag(s_aiLine, LV_OBJ_FLAG_HIDDEN);
}

void build_vent(lv_obj_t *col) {
  s_vCard = make_card(col, LV_PCT(100), 116);
  lv_obj_set_flex_grow(s_vCard, 1);
  make_label(s_vCard, tr("환기", "ERV"), &ui_font_xs, TEXT_DIM);
  lv_obj_set_pos(lv_obj_get_child(s_vCard, 0), 14, 9);

  s_vBody = make_plain(s_vCard);
  lv_obj_set_size(s_vBody, LV_PCT(100), LV_PCT(100));

  s_vBadgeSlot = make_slot(s_vBody, 56, 3, 250, 26);
  s_vBadge = make_label(s_vBadgeSlot, "--", &ui_font_sm, TEXT_PRIMARY);
  lv_obj_align(s_vBadge, LV_ALIGN_LEFT_MID, 8, 0);
  lv_obj_set_width(s_vBadgeSlot, LV_SIZE_CONTENT);  // the frame fits the mode name
  lv_obj_set_style_pad_right(s_vBadgeSlot, 10, 0);

  // One shared fan speed 1..3 (same as dashboard A).
  s_vFanSlot = make_slot(s_vBody, 8, 40, 230, 30);
  lv_obj_t *n = make_label(s_vFanSlot, tr("풍량", "Fan"), &ui_font_sm, TEXT_PRIMARY);
  lv_obj_align(n, LV_ALIGN_LEFT_MID, 6, 0);
  for (int i = 0; i < 3; i++) {
    s_vSeg[i] = make_plain(s_vFanSlot);
    lv_obj_set_size(s_vSeg[i], 38, 12);
    lv_obj_set_style_radius(s_vSeg[i], 4, 0);
    lv_obj_set_style_bg_opa(s_vSeg[i], LV_OPA_COVER, 0);
    lv_obj_align(s_vSeg[i], LV_ALIGN_LEFT_MID, 56 + i * 42, 0);
  }
  s_vLvl = make_label(s_vFanSlot, "--", &ui_font_sm, TEXT_PRIMARY);
  lv_obj_align(s_vLvl, LV_ALIGN_LEFT_MID, 186, 0);

  s_vFilter = make_label(s_vBody, "", &ui_font_xs, GOOD);
  lv_obj_align(s_vFilter, LV_ALIGN_TOP_RIGHT, -14, 48);
  lv_obj_add_flag(s_vFilter, LV_OBJ_FLAG_HIDDEN);

  // 잠금 (ERV only, so on this card): bottom right corner, 2 mm (15 px) from both edges.
  // The drawn lock is 5 px in from the right of its box and 4 px up from the bottom.
  s_vLock = ui_icons::lock(s_vCard, 26, c(WARN));
  lv_obj_align(s_vLock, LV_ALIGN_BOTTOM_RIGHT, -15 + 5, -15 + 4);
  lv_obj_add_flag(s_vLock, LV_OBJ_FLAG_HIDDEN);

  // Running sign, same place as the 냉난방 card's (moved left of the lock while locked).
  s_vRun = make_run_row(s_vCard, &s_vRunDot, &s_vRunText);
  lv_obj_align(s_vRun, LV_ALIGN_BOTTOM_RIGHT, -12, -6);
  lv_obj_add_flag(s_vRun, LV_OBJ_FLAG_HIDDEN);

  s_vResv = make_plain(s_vCard);
  lv_obj_set_size(s_vResv, LV_SIZE_CONTENT, 24);
  lv_obj_set_flex_flow(s_vResv, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(s_vResv, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(s_vResv, 4, 0);
  ui_icons::clock(s_vResv, 18, c(TEXT_SECONDARY));  // 18 px: easy to read (user 2026-12-18)
  s_vResvText = make_label(s_vResv, "", &ui_font_sm, TEXT_SECONDARY);
  lv_obj_align(s_vResv, LV_ALIGN_BOTTOM_LEFT, 14, -8);
  lv_obj_add_flag(s_vResv, LV_OBJ_FLAG_HIDDEN);

  s_vHint = make_hint(s_vCard);
  lv_obj_align(s_vHint, LV_ALIGN_BOTTOM_LEFT, 12, -6);
  s_vMsg = make_label(s_vCard, "", &ui_font_xs, WARN);
  lv_obj_align(s_vMsg, LV_ALIGN_TOP_RIGHT, -12, 9);
  lv_obj_add_flag(s_vMsg, LV_OBJ_FLAG_HIDDEN);
}

void build_popup(lv_obj_t *scr) {
  s_pop = make_plain(scr);
  lv_obj_set_size(s_pop, LV_PCT(100), LV_PCT(100));
  lv_obj_add_flag(s_pop, LV_OBJ_FLAG_FLOATING);
  lv_obj_set_style_bg_color(s_pop, c(0x000000), 0);
  lv_obj_set_style_bg_opa(s_pop, LV_OPA_60, 0);

  lv_obj_t *box = make_card(s_pop, 520, 290);
  lv_obj_center(box);
  lv_obj_set_style_radius(box, 18, 0);
  lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(box, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(box, 10, 0);
  lv_obj_set_style_pad_all(box, 16, 0);

  lv_obj_t *icon = make_plain(box);
  lv_obj_set_size(icon, 60, 54);
  s_popTri = lv_line_create(icon);
  lv_line_set_points(s_popTri, s_triPts, 4);
  lv_obj_set_style_line_width(s_popTri, 4, 0);
  lv_obj_set_style_line_rounded(s_popTri, true, 0);
  s_popBang = make_label(icon, "!", &ui_font_md, WARN);
  lv_obj_align(s_popBang, LV_ALIGN_CENTER, 0, 6);

  s_popTitle = make_label(box, "", &ui_font_md, TEXT_PRIMARY);
  s_popCode = make_label(box, "", &ui_font_xxl, WARN);
  s_popBody = make_label(box, "", &ui_font_sm, TEXT_SECONDARY);
  lv_obj_set_style_text_align(s_popBody, LV_TEXT_ALIGN_CENTER, 0);
  s_popFoot = make_label(box, "", &ui_font_sm, ACCENT_CYAN);
  lv_obj_add_flag(s_pop, LV_OBJ_FLAG_HIDDEN);
}

// ---- edit logic ---------------------------------------------------------------

void enter_edit() {
  if (s_focus == 0) {
    if (!s_ac.controllable()) {
      notice(0, tr("에어컨 제어 불가 · 통신 확인", "AC not controllable · check link"));
      return;
    }
    s_eMode = (int)s_ac.mode();
    s_eTemp = s_ac.setX10();
    s_eFan = s_ac.fan();
    clamp_edit_temp();
    clamp_edit_fan();
    s_item = s_eMode == (int)Mode::Fan ? 1 : 0;
  } else {
    if (!s_erv.known) return;
    s_eVMode = -1;
    for (int i = 0; i < kVentModes; i++)
      if (kVentMode[i] == s_erv.uiMode) s_eVMode = i;
    s_eVol = s_erv.volume ? s_erv.volume : 1;
    s_item = 0;
  }
  s_editing = true;
}

void save_edit() {
  s_editing = false;
  bool ok = true;
  if (s_focus == 0) {
    AcController &ac = AcController::instance();
    auto good = [](aim::Result r) { return r == aim::Result::Ok || r == aim::Result::Unchanged; };
    if (s_eMode != (int)s_ac.mode()) ok &= good(ac.setMode((Mode)s_eMode));
    if (s_eMode != (int)Mode::Fan && s_eTemp != s_ac.setX10()) ok &= good(ac.setTempX10(s_eTemp));
    if (s_eMode == (int)Mode::Auto) {
      if (s_eMode != (int)s_ac.mode() && s_ac.fan() != 0) ok &= good(ac.setFan(0));
    } else if (s_eFan != (int)s_ac.fan()) {
      ok &= good(ac.setFan((uint8_t)s_eFan));
    }
    s_ac = ac.snapshot();  // shows "적용 중..." at once
  } else {
    RcController &rc = RcController::instance();
    if (s_eVMode >= 0 && kVentMode[s_eVMode] != s_erv.uiMode) ok &= rc.setModeState(kVentCmd[s_eVMode]);
    if (s_eVol != s_erv.volume) ok &= rc.setVolumeState(std::to_string(s_eVol));
  }
  if (!ok) notice(s_focus, tr("변경할 수 없음", "Not allowed now"));
}

void move_item(int dir) {
  const int n = s_focus == 0 ? 3 : 2;
  for (int k = 0; k < n; k++) {
    s_item = (s_item + n + dir) % n;
    if (s_focus == 0 && s_item == 0 && s_eMode == (int)Mode::Fan) continue;   // 송풍: no set temp
    if (s_focus == 0 && s_item == 2 && s_eMode == (int)Mode::Auto) continue;  // 자동: fan fixed to 자동
    break;
  }
}

void change_value(int dir) {
  if (s_focus == 0) {
    if (s_item == 0) {
      s_eTemp += dir * AIM_TEMP_STEP_X10;
      clamp_edit_temp();
    } else if (s_item == 1) {
      s_eMode = (s_eMode + kModes + dir) % kModes;
      clamp_edit_temp();
      clamp_edit_fan();
    } else {
      if (s_eMode == (int)Mode::Auto) {
        s_eFan = 0;
      } else {
        // 1..3 (약, 중, 강), no wrap: 강 ▶ stays 강, 약 ◀ stays 약
        const int cur = (s_eFan >= 1 && s_eFan < AIM_FAN_STEPS) ? s_eFan : 1;
        s_eFan = cur + dir < 1 ? 1 : cur + dir > AIM_FAN_STEPS - 1 ? AIM_FAN_STEPS - 1 : cur + dir;
      }
    }
  } else if (s_item == 0) {
    // Modes this unit does not have (기기 설정 > 기능 설정) are skipped.
    int m = s_eVMode < 0 ? 0 : s_eVMode;
    for (int i = 0; i < kVentModes; i++) {
      m = (m + kVentModes + dir) % kVentModes;
      if (rc_caps::modeAllowed(kVentMode[m])) break;
    }
    s_eVMode = m;
  } else {
    s_eVol += dir;
    if (s_eVol < 1) s_eVol = 1;
    if (s_eVol > 3) s_eVol = 3;
  }
}

// Power key with a card framed: that device ON / OFF (user 2026-12-22, was OK held 2 s).
void toggle_power() {
  s_editing = false;
  if (s_focus == 0) {  // 냉난방 (only called with a card framed)
    if (!link_on() && ac_card_usable()) {  // no AIM found yet: AC on = probe, sent when it answers
      AcController::instance().setPower(true);
      return;
    }
    if (!s_ac.controllable()) {
      notice(0, tr("에어컨 제어 불가 · 통신 확인", "AC not controllable · check link"));
      return;
    }
    AcController::instance().setPower(!s_ac.power());
    s_ac = AcController::instance().snapshot();
  } else if (s_erv.known) {
    if (!RcController::instance().setPowerState(!s_erv.running)) notice(1, tr("변경할 수 없음", "Not allowed now"));
  }
}

void tick(lv_timer_t *) {
  if (!s_screen) return;
  const uint32_t now = lv_tick_get();
  const bool shown = lv_scr_act() == s_screen;
  bool dirty = false;

  if (s_msg && (int32_t)(now - s_msgUntil) >= 0) {
    s_msg = nullptr;
    dirty = true;
  }
  const bool lost = ac_lost();  // also turns true when searching runs too long
  if (lost != s_lastLost) {
    s_lastLost = lost;
    dirty = true;
  }
  static bool s_lastProbing = false;  // "에어컨 찾는 중..." while a probe runs
  if (ac_probing() != s_lastProbing) {
    s_lastProbing = !s_lastProbing;
    dirty = true;
  }
  if (due_popup() == 1 && shown) {
    if (!s_lostShownAt) s_lostShownAt = now ? now : 1;
    if (now - s_lostShownAt >= AIM_LOST_POPUP_S * 1000u) {
      s_lostAcked = true;
      dirty = true;
    }
  } else if (due_popup() != 1) {
    s_lostShownAt = 0;
  }

  // A framed card's device is switched with the power key (power_key(), main.cpp).
  // With nothing framed, main.cpp: short OK frames a card, 2 s = main dashboard.

  if (shown && !s_editing && s_focus >= 0 && now - s_lastKey >= AIM_FOCUS_IDLE_S * 1000u) {
    s_focus = -1;
    dirty = true;
  }
  if (dirty) render();
}

void on_delete(lv_event_t *) {
  if (s_timer) lv_timer_del(s_timer);
  s_timer = nullptr;
  s_screen = nullptr;
  s_topStatus = nullptr;
  s_topWarnText = nullptr;
  s_aqiCard = s_mid = nullptr;
}

}  // namespace

lv_obj_t *create(lv_obj_t *parent) {
  s_screen = parent;
  s_editing = false;

  lv_obj_t *root = make_plain(parent);
  lv_obj_set_size(root, LV_PCT(100), LV_PCT(100));
  lv_obj_set_style_bg_color(root, c(BG), 0);
  lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
  lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_all(root, 14, 0);
  lv_obj_set_style_pad_row(root, 10, 0);
  lv_obj_add_event_cb(root, on_delete, LV_EVENT_DELETE, nullptr);

  // Shared top bar; its Wi-Fi text is replaced by the combined run status
  // ("냉방 24.0°C · 전열 모드", slide 5). Only this copy.
  lv_obj_t *bar = ui_dashboard_chrome::build_top_bar(root);
  lv_obj_t *g1 = lv_obj_get_child(bar, 0);
  if (g1 && lv_obj_get_child_cnt(g1) >= 2) {
    lv_obj_add_flag(lv_obj_get_child(g1, 1), LV_OBJ_FLAG_HIDDEN);
    s_topStatus = make_label(g1, "", &ui_font_sm, TEXT_PRIMARY);
  }
  // Last child = shared filter text; this copy swaps it for "⚠ 에어컨".
  s_topFilter = lv_obj_get_child(bar, lv_obj_get_child_cnt(bar) - 1);
  s_topWarn = make_plain(bar);
  lv_obj_set_size(s_topWarn, LV_SIZE_CONTENT, LV_PCT(100));
  lv_obj_set_flex_flow(s_topWarn, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(s_topWarn, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(s_topWarn, 4, 0);
  make_label(s_topWarn, LV_SYMBOL_WARNING, &lv_font_montserrat_14, DANGER);
  s_topWarnText = make_label(s_topWarn, "", &ui_font_sm, DANGER);
  lv_obj_add_flag(s_topWarn, LV_OBJ_FLAG_HIDDEN);

  lv_obj_t *mid = make_plain(root);
  lv_obj_set_size(mid, LV_PCT(100), 300);
  lv_obj_set_flex_flow(mid, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_column(mid, 12, 0);
  s_mid = mid;
  build_aqi(mid);

  lv_obj_t *col = make_plain(mid);
  lv_obj_set_height(col, LV_PCT(100));
  lv_obj_set_flex_grow(col, 1);
  lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(col, 6, 0);
  build_ac(col);
  build_ai_line(col);
  build_vent(col);

  ui_dashboard_chrome::build_bottom_bar(root);
  build_popup(parent);

  if (!s_timer) s_timer = lv_timer_create(tick, 100, nullptr);
  s_lastKey = lv_tick_get();
  render();
  return root;
}

bool error_popup_due() { return s_screen && due_popup() == 2; }

lv_obj_t *mid_row() { return s_mid; }
lv_coord_t left_card_width() { return kLeftCardW; }

void show_own_aqi(bool show) {
  if (!s_aqiCard) return;
  if (show) lv_obj_clear_flag(s_aqiCard, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_add_flag(s_aqiCard, LV_OBJ_FLAG_HIDDEN);
}

void set_aqi(int aqi, const char *label, uint32_t color) {
  if (!s_screen) return;
  char buf[16];
  if (aqi < 0) snprintf(buf, sizeof(buf), "--");
  else snprintf(buf, sizeof(buf), "%d", aqi);
  lv_label_set_text(s_aqiNum, buf);
  lv_label_set_text(s_aqiStatus, label);
  lv_obj_set_style_text_color(s_aqiStatus, c(color), 0);
  int fill = aqi < 0 ? 0 : (aqi * 100) / 500;
  if (fill > 100) fill = 100;
  lv_arc_set_value(s_aqiArc, fill);
  lv_obj_set_style_arc_color(s_aqiArc, c(color), LV_PART_INDICATOR);
}

void set_indoor(float temp_c, int humidity_pct) {
  if (!s_screen) return;
  char buf[16];
  if (temp_c < -90.0f) snprintf(buf, sizeof(buf), "--");
  else snprintf(buf, sizeof(buf), "%.1f°C", temp_c);
  lv_label_set_text(s_aqiTemp, buf);
  if (humidity_pct < 0) snprintf(buf, sizeof(buf), "--");
  else snprintf(buf, sizeof(buf), "%d%% RH", humidity_pct);
  lv_label_set_text(s_aqiRh, buf);
}

void set_ac(const AcState &s) {
  const Link prev = s_ac.link;
  if (s.link == Link::Ok) {
    s_lostAcked = false;  // back: the next loss shows the popup again
    s_searchSince = 0;
  } else if (s.link == Link::Searching && prev != Link::Searching) {
    s_searchSince = lv_tick_get() ? lv_tick_get() : 1;
  } else if (s.link != Link::Searching) {
    s_searchSince = 0;
  }
  if (!s.errorCode()) s_errAcked = 0;
  if (!s.controllable() && s_focus == 0) s_editing = false;
  s_ac = s;
  s_lastLost = ac_lost();
  render();
}

void set_erv(const RcDto &rc, const char *badge) {
  s_erv.known = true;
  s_erv.running = rc.isRunning();
  s_erv.uiMode = rc.uiMode();
  s_erv.volume = rc.volume;
  s_erv.effVolume = rc.effectiveVolume();
  snprintf(s_erv.badge, sizeof(s_erv.badge), "%s", badge);
  s_erv.filterPct = rc.hasFilterInfo() ? rc.filterRemainPct() : -1;
  // 1 start / 2 stop timer, 3 sleep mode: time left under the 풍량 row
  s_erv.resvKind = rc.mode == RC::START_RESERVE ? 1 : rc.mode == RC::STOP_RESERVE ? 2 : rc.night ? 3 : 0;
  int left = -1;
  if (s_erv.resvKind == 3) left = RcController::instance().sleepLeftMin();
  else if (s_erv.resvKind) left = RcController::instance().reserveLeftMin();
  s_erv.resvMin = left >= 0                ? left
                  : s_erv.resvKind == 1 ? rc.startMin
                  : s_erv.resvKind == 2 ? rc.stopMin
                  : s_erv.resvKind == 3 ? RC_SLEEP_MIN
                                        : 0;
  s_erv.locked = rc.ahuLock;
  if (!(s_editing && s_focus == 1)) render();
  else show(s_vLock, s_erv.locked);
}

LinkView link_view() {
  if (!link_on()) return LINK_OFF;
  if (!ac_lost()) return LINK_CONNECTED;
  return s_lostAcked ? LINK_LOST : LINK_LOST_POPUP;
}

bool handle_key(touch::Button b) {
  if (!s_screen) return false;
  s_lastKey = lv_tick_get();
  using touch::Button;
  const int pop = due_popup();
  if (pop) {
    // Popup open: OK closes it (top-bar warning stays), ◀ ▶ still change dashboard.
    if (b == Button::Left || b == Button::Right) return false;
    if (b == Button::Ok) {
      if (pop == 1) s_lostAcked = true;
      else s_errAcked = s_ac.errorCode();
      render();
    }
    return b == Button::Ok || b == Button::Up || b == Button::Down || b == Button::Back;
  }
  bool used = true;
  if (s_editing) {
    switch (b) {
      case Button::Up: move_item(+1); break;      // ▲ ▼: item; ▲ = 온도 -> 모드 -> 바람세기 (user 2026-12-22)
      case Button::Down: move_item(-1); break;
      case Button::Left: change_value(-1); break;  // ◀ ▶: value
      case Button::Right: change_value(+1); break;
      case Button::Ok: save_edit(); break;
      case Button::Back: s_editing = false; break;
      default: used = false; break;
    }
  } else {
    switch (b) {
      // 삼성 연동 OFF (dash 4 without the AC): only the 환기 card. AUTO / ON with no AIM yet: the 냉난방 card too.
      case Button::Up: s_focus = ac_card_usable() ? 0 : 1; break;
      case Button::Down: s_focus = 1; break;
      case Button::Ok:  // nothing framed: main.cpp short = enter_default, 2 s = main dashboard
        if (s_focus >= 0) enter_edit();
        else used = false;
        break;
      case Button::Back:  // drop the frame; then ◀ ▶ change the dashboard
        if (s_focus < 0) used = false;
        else s_focus = -1;
        break;
      case Button::Left:
      case Button::Right:
        used = s_focus >= 0;  // a card is framed: Back first
        break;
      default: used = false; break;
    }
  }
  if (used) render();
  return used;
}

void enter_default() {
  if (!s_screen || s_editing || s_focus >= 0) return;
  s_focus = ac_card_usable() ? 0 : 1;
  s_lastKey = lv_tick_get();
  render();
}

bool power_key() {
  if (!s_screen || s_focus < 0 || due_popup()) return false;
  toggle_power();
  s_lastKey = lv_tick_get();  // the frame stays: press again to switch it back
  render();
  return true;
}

}  // namespace ui_main_screen_samsung
