/*
 * Standalone Simulator-Only Draft Design (tools/ui_preview/drafts/).
 * NOT linked into firmware src/ — displayed strictly in the "시안" tab.
 *
 * Calm neutral charcoal/graphite UI with restrained color usage:
 *   - Only the main AQI arc & status use the preserved 4 air-quality colors
 *     (Blue / Green / Orange / Red from ui_theme.h), with no color legend or
 *     per-card color clutter.
 *   - Clear top bar focused on Wi-Fi & outdoor temperature.
 *   - Spacious left temperature/humidity hero card (216x216 open arc).
 *   - Clean typographic bottom 5-sensor strip.
 */
#include "ui_draft_clean.h"

#include <stdio.h>

#include <string>

#include "aim/AcController.h"
#include "rc/RcCaps.h"
#include "rc/RcController.h"
#include "rc/RcDto.h"
#include "ui/fonts/ui_fonts.h"
#include "ui/ui_ac_text.h"
#include "ui/ui_format.h"
#include "ui/ui_icons.h"
#include "ui/ui_lang.h"
#include "ui/ui_theme.h"
#include "ui/ui_widgets.h"

using ui_lang::tr;
using aim::AcState;
using aim::Link;
using aim::Mode;

namespace ui_draft_clean {

namespace {

// ---- Calm Neutral Graphite Palette ------------------------------------------
constexpr uint32_t C_BG          = 0x11151B;  // canvas background
constexpr uint32_t C_CARD        = 0x191F28;  // card surface
constexpr uint32_t C_PILL        = 0x222A35;  // subtle inset chip / pill
constexpr uint32_t C_BORDER      = 0x2B3442;  // crisp 1px card border
constexpr uint32_t C_BORDER_SUB  = 0x333E4F;  // pill border
constexpr uint32_t C_DIVIDER     = 0x252E3B;  // subtle horizontal divider
constexpr uint32_t C_TRACK       = 0x28313E;  // empty arc / bar track
constexpr uint32_t C_BAR_ACTIVE  = 0xE6EDF6;  // active neutral bar
constexpr uint32_t C_FOCUS       = 0xDCE5F0;  // clean neutral focus border
constexpr uint32_t C_TXT_1       = 0xF5F7FA;  // primary crisp white
constexpr uint32_t C_TXT_2       = 0xA2AEBE;  // secondary neutral
constexpr uint32_t C_TXT_3       = 0x7A8799;  // tertiary / unit / dim
constexpr uint32_t C_SUN         = 0xD8BC6E;  // soft warm sun icon

// Exact preserved Air-Quality Semantic Colors from ui_theme.h (untouched)
constexpr uint32_t kAqiCol[5] = {
    ui_theme::AQI_NONE,      // 0: --
    ui_theme::AQI_GOOD,      // 1: 좋음 (파랑)
    ui_theme::AQI_NORMAL,    // 2: 보통 (초록)
    ui_theme::AQI_BAD,       // 3: 나쁨 (주황)
    ui_theme::AQI_VERY_BAD,  // 4: 매우 나쁨 (빨강)
};

constexpr int kModes = 5;
using ui_ac_text::kModeKo;
using ui_ac_text::kModeEn;
using ui_ac_text::kFanKo;
using ui_ac_text::kFanEn;
using ui_ac_text::formatX10;
const char *const kAcUp[kModes] = {"AUTO", "COOL", "DRY", "FAN", "HEAT"};
const char *const kLvlKo[4] = {"정지", "약", "중", "강"};
const char *const kLvlEn[4] = {"Off", "Low", "Mid", "High"};

constexpr int kVentModes = 4;
const RC::UiMode kVentMode[kVentModes] = {RC::UI_VENTILATION, RC::UI_BYPASS, RC::UI_CLEAN, RC::UI_AUTO};
const char *const kVentCmd[kVentModes] = {"ventilation", "bypass", "clean", "auto"};

constexpr uint32_t kOkLongMs = 2000;
constexpr uint32_t kMsgMs = 2500;
constexpr uint32_t kAcRegs = aim::bit(aim::R_POWER) | aim::bit(aim::R_MODE) | aim::bit(aim::R_SET) |
                             aim::bit(aim::R_FAN) | aim::bit(aim::R_SWING) | aim::bit(aim::R_PURIFY);

inline lv_color_t c(uint32_t hex) { return lv_color_hex(hex); }
using ui_widgets::make_plain;
using ui_widgets::make_label;

// ---- State copies -----------------------------------------------------------
AcState s_ac;

struct Erv {
  bool known = false;
  bool running = false;
  int uiMode = 0;
  int volume = 0;
  int effVolume = 0;
  char badge[40] = "";
  int filterPct = -1;
  int resvKind = 0;
  int resvMin = 0;
};
Erv s_erv;

bool s_lostAcked = false;
uint32_t s_lostShownAt = 0;
uint16_t s_errAcked = 0;
uint32_t s_searchSince = 0;
bool s_lastLost = false;

int s_focus = -1;  // -1 none, 0 냉난방, 1 환기
bool s_editing = false;
int s_item = 0;
int s_eMode = 0, s_eTemp = 0, s_eFan = 0;
int s_eVMode = -1, s_eVol = 1;
uint32_t s_lastKey = 0;
uint32_t s_okDown = 0;
bool s_okFired = false;
const char *s_msg = nullptr;
int s_msgCard = 0;
uint32_t s_msgUntil = 0;

// ---- Widgets ----------------------------------------------------------------
lv_obj_t *s_screen = nullptr;
lv_timer_t *s_timer = nullptr;

// Top bar
lv_obj_t *s_wifiIcon = nullptr;
lv_obj_t *s_wifiLbl = nullptr;
lv_obj_t *s_heaterIcon = nullptr;
lv_obj_t *s_weatherSum = nullptr;
lv_obj_t *s_weatherTemp = nullptr;
lv_obj_t *s_dateLbl = nullptr;
lv_obj_t *s_timeLbl = nullptr;
lv_obj_t *s_statusPill = nullptr;
lv_obj_t *s_statusLbl = nullptr;
lv_obj_t *s_topWarn = nullptr;
lv_obj_t *s_topWarnLbl = nullptr;

// Left AQI + Indoor Temp/RH card
lv_obj_t *s_aqiNum = nullptr;
lv_obj_t *s_aqiStatus = nullptr;
lv_obj_t *s_aqiArc = nullptr;
lv_obj_t *s_tempVal = nullptr;
lv_obj_t *s_rhVal = nullptr;

// Right AC card
lv_obj_t *s_acCard = nullptr, *s_acBody = nullptr;
lv_obj_t *s_acBadgeSlot = nullptr, *s_acDot = nullptr, *s_acBadge = nullptr;
lv_obj_t *s_acApply = nullptr;
lv_obj_t *s_acTempSlot = nullptr, *s_acTemp = nullptr;
lv_obj_t *s_acFanSlot = nullptr, *s_acFanBar[AIM_FAN_STEPS] = {}, *s_acFanLbl[AIM_FAN_STEPS] = {};
lv_obj_t *s_acIndoor = nullptr, *s_acStatus = nullptr, *s_acHint = nullptr;

// Right ERV card
lv_obj_t *s_vCard = nullptr, *s_vBody = nullptr;
lv_obj_t *s_vBadgeSlot = nullptr, *s_vBadge = nullptr, *s_vMsg = nullptr;
lv_obj_t *s_vFanSlot = nullptr, *s_vSeg[3] = {}, *s_vLvl = nullptr;
lv_obj_t *s_vDiv = nullptr;
lv_obj_t *s_vFilter = nullptr, *s_vResv = nullptr, *s_vResvText = nullptr, *s_vHint = nullptr;

// Bottom 5 air-quality cards (clean typographic)
lv_obj_t *s_senVal[5] = {};  // 0: PM2.5, 1: PM10, 2: CO2, 3: TVOC, 4: CO

// Popup
lv_obj_t *s_pop = nullptr, *s_popTri = nullptr, *s_popBang = nullptr;
lv_obj_t *s_popTitle = nullptr, *s_popCode = nullptr, *s_popBody = nullptr, *s_popFoot = nullptr;
lv_point_t s_triPts[4] = {{30, 2}, {58, 50}, {2, 50}, {30, 2}};

// ---- Helpers ----------------------------------------------------------------
void show(lv_obj_t *o, bool on) {
  if (!o) return;
  if (on) lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

lv_obj_t *make_card(lv_obj_t *parent, lv_coord_t w, lv_coord_t h, lv_coord_t radius = 16) {
  lv_obj_t *card = make_plain(parent);
  lv_obj_set_size(card, w, h);
  lv_obj_set_style_bg_color(card, c(C_CARD), 0);
  lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(card, radius, 0);
  lv_obj_set_style_border_width(card, 1, 0);
  lv_obj_set_style_border_color(card, c(C_BORDER), 0);
  return card;
}

lv_obj_t *make_pill(lv_obj_t *parent, lv_coord_t h, lv_coord_t pad_hor, lv_coord_t gap = 6) {
  lv_obj_t *p = make_plain(parent);
  lv_obj_set_size(p, LV_SIZE_CONTENT, h);
  lv_obj_set_style_bg_color(p, c(C_PILL), 0);
  lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(p, h / 2, 0);
  lv_obj_set_style_border_width(p, 1, 0);
  lv_obj_set_style_border_color(p, c(C_BORDER_SUB), 0);
  lv_obj_set_style_pad_hor(p, pad_hor, 0);
  lv_obj_set_flex_flow(p, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(p, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(p, gap, 0);
  return p;
}

lv_obj_t *make_slot(lv_obj_t *parent, lv_coord_t x, lv_coord_t y, lv_coord_t w, lv_coord_t h) {
  lv_obj_t *s = make_plain(parent);
  lv_obj_set_pos(s, x, y);
  lv_obj_set_size(s, w, h);
  lv_obj_set_style_radius(s, 8, 0);
  lv_obj_set_style_border_color(s, c(C_FOCUS), 0);
  lv_obj_set_style_border_width(s, 0, 0);
  return s;
}

void set_slot(lv_obj_t *s, bool on) {
  if (s) lv_obj_set_style_border_width(s, on ? 2 : 0, 0);
}

void set_focus_frame(lv_obj_t *card, bool on) {
  if (!card) return;
  lv_obj_set_style_border_color(card, c(on ? C_FOCUS : C_BORDER), 0);
  lv_obj_set_style_border_width(card, on ? 2 : 1, 0);
}

lv_obj_t *make_hint(lv_obj_t *parent) {
  lv_obj_t *row = make_plain(parent);
  lv_obj_set_size(row, LV_SIZE_CONTENT, 18);
  lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(row, 3, 0);
  make_label(row, LV_SYMBOL_UP LV_SYMBOL_DOWN, &lv_font_montserrat_14, C_TXT_1);
  make_label(row, tr("항목 ·", "Item ·"), &ui_font_tiny, C_TXT_2);
  make_label(row, LV_SYMBOL_LEFT LV_SYMBOL_RIGHT, &lv_font_montserrat_14, C_TXT_1);
  make_label(row, tr("변경 ·", "Change ·"), &ui_font_tiny, C_TXT_2);
  make_label(row, "OK", &ui_font_tiny, C_TXT_1);
  make_label(row, tr("저장 ·", "Save ·"), &ui_font_tiny, C_TXT_2);
  make_label(row, LV_SYMBOL_NEW_LINE, &lv_font_montserrat_14, C_TXT_1);
  make_label(row, tr("취소", "Cancel"), &ui_font_tiny, C_TXT_2);
  lv_obj_add_flag(row, LV_OBJ_FLAG_HIDDEN);
  return row;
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

bool ac_lost() {
  if (s_ac.link == Link::AimLost || s_ac.link == Link::NoReply) return true;
  return s_ac.link == Link::Searching && s_searchSince &&
         lv_tick_get() - s_searchSince >= AIM_SEARCH_POPUP_S * 1000u;
}

int due_popup() {
  if (!link_on()) return 0;
  if (ac_lost()) return s_lostAcked ? 0 : 1;
  if (s_ac.controllable() && s_ac.errorCode() && s_ac.errorCode() != s_errAcked) return 2;
  return 0;
}

// ---- Render -----------------------------------------------------------------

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
    lv_obj_set_style_bg_color(s_acDot, c(C_TXT_3), 0);
    lv_label_set_text(s_acTemp, "--");
  } else {
    if (ui_lang::en()) snprintf(buf, sizeof(buf), "%s", kAcUp[mode]);
    else snprintf(buf, sizeof(buf), "%s (%s)", kModeKo[mode], kAcUp[mode]);
    lv_label_set_text(s_acBadge, buf);
    lv_obj_set_style_bg_color(s_acDot, c(a.power() ? C_TXT_1 : C_TXT_3), 0);
    if (mode == (int)Mode::Fan) snprintf(buf, sizeof(buf), "--");
    else formatX10(buf, sizeof(buf), temp);
    lv_label_set_text(s_acTemp, buf);
  }
  lv_obj_set_style_opa(s_acTempSlot, data && mode == (int)Mode::Fan ? LV_OPA_30 : LV_OPA_COVER, 0);

  const bool autoMode = data && mode == (int)Mode::Auto;
  show(s_acFanBar[0], autoMode);
  show(s_acFanLbl[0], autoMode);
  if (autoMode) {
    lv_obj_set_style_bg_color(s_acFanBar[0], c(C_BAR_ACTIVE), 0);
    lv_obj_set_style_text_color(s_acFanLbl[0], c(C_TXT_1), 0);
  }
  for (int i = 1; i < AIM_FAN_STEPS; i++) {
    show(s_acFanBar[i], !autoMode);
    show(s_acFanLbl[i], !autoMode);
    const bool lit = data && !autoMode && i == fan;
    lv_obj_set_style_bg_color(s_acFanBar[i], c(lit ? C_BAR_ACTIVE : C_TRACK), 0);
    lv_obj_set_style_text_color(s_acFanLbl[i], c(lit ? C_TXT_1 : C_TXT_3), 0);
  }

  char t[16];
  if (data && (a.validMask & aim::bit(aim::R_ROOM))) formatX10(t, sizeof(t), a.roomX10());
  else snprintf(t, sizeof(t), "--");
  snprintf(buf, sizeof(buf), tr("실내 %s°C (에어컨 센서)", "Indoor %s°C (AC sensor)"), t);
  lv_label_set_text(s_acIndoor, buf);

  lv_obj_set_style_opa(s_acBody, !a.controllable() ? LV_OPA_30 : (!a.power() && !edit) ? LV_OPA_50 : LV_OPA_COVER, 0);

  uint32_t col = C_TXT_2;
  const char *txt;
  if (s_msg && s_msgCard == 0) {
    txt = s_msg;
    col = ui_theme::WARN;
  } else if (!data && a.link == Link::Searching) {
    txt = tr("에어컨 찾는 중...", "Searching for the AC...");
    col = C_TXT_3;
  } else if (!a.controllable()) {
    txt = data ? tr("통신 끊김 · 재연결 대기", "No link · reconnecting") : tr("에어컨 응답 없음", "No reply from the AC");
    col = C_TXT_3;
  } else if (a.refusedMask & kAcRegs) {
    txt = tr("변경 불가 · 에어컨 값 표시", "Cannot change · AC value shown");
    col = ui_theme::WARN;
  } else if (a.failedMask & kAcRegs) {
    txt = tr("적용 실패 · 에어컨 값 표시", "Not applied · AC value shown");
    col = ui_theme::WARN;
  } else if (a.errorCode()) {
    snprintf(buf, sizeof(buf), tr("에어컨 에러 E%u", "AC error E%u"), a.errorCode());
    txt = buf;
    col = ui_theme::DANGER;
  } else {
    txt = a.power() ? tr("운전 중", "Running") : tr("꺼짐", "Off");
    col = a.power() ? C_TXT_1 : C_TXT_3;
  }
  lv_label_set_text(s_acStatus, txt);
  lv_obj_set_style_text_color(s_acStatus, c(col), 0);

  show(s_acStatus, !edit);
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
  char buf[48];

  if (edit && s_eVMode >= 0) {
    const int vm = kVentMode[s_eVMode];
    if (ui_lang::en()) snprintf(buf, sizeof(buf), "%s", ui_format::mode_en(vm));
    else snprintf(buf, sizeof(buf), "%s (%s)", ui_format::mode_ko(vm), ui_format::mode_en(vm));
    lv_label_set_text(s_vBadge, buf);
  } else {
    lv_label_set_text(s_vBadge, v.known ? v.badge : "--");
  }

  const int lvl = edit ? s_eVol : (v.running ? v.effVolume : 0);
  for (int i = 0; i < 3; i++) lv_obj_set_style_bg_color(s_vSeg[i], c(i < lvl ? C_BAR_ACTIVE : C_TRACK), 0);
  lv_label_set_text(s_vLvl, v.known ? tr(kLvlKo[lvl], kLvlEn[lvl]) : "--");

  if (v.filterPct >= 0) {
    snprintf(buf, sizeof(buf), tr("필터 %d%%", "Filter %d%%"), v.filterPct);
    lv_label_set_text(s_vFilter, buf);
    lv_obj_set_style_text_color(s_vFilter, c(v.filterPct <= 10 ? ui_theme::WARN : C_TXT_2), 0);
  }
  show(s_vFilter, v.filterPct >= 0);

  if (v.resvKind) {
    snprintf(buf, sizeof(buf), "%s %d:%02d", v.resvKind == 1 ? tr("가동예약", "Start in") : tr("정지예약", "Stop in"),
             v.resvMin / 60, v.resvMin % 60);
    lv_label_set_text(s_vResvText, buf);
  }
  lv_obj_set_style_opa(s_vBody, (v.running || edit) ? LV_OPA_COVER : LV_OPA_50, 0);

  show(s_vResv, !edit && v.resvKind);
  show(s_vHint, edit);
  show(s_vDiv, edit || v.resvKind != 0);
  const bool msg = s_msg && s_msgCard == 1;
  if (msg) lv_label_set_text(s_vMsg, s_msg);
  show(s_vMsg, msg);
  set_slot(s_vBadgeSlot, edit && s_item == 0);
  set_slot(s_vFanSlot, edit && s_item == 1);
}

void render_top_warn() {
  if (!s_topWarn) return;
  const AcState &a = s_ac;
  const bool bad = ac_lost() || (a.controllable() && a.errorCode());
  const bool filt = !bad && a.controllable() && a.filterAlarm();
  show(s_topWarn, bad || filt);
  show(s_statusPill, !(bad || filt));
  if (s_topWarnLbl) {
    lv_label_set_text(s_topWarnLbl, bad ? tr("에어컨", "AC") : tr("에어컨 필터 청소", "Clean AC filter"));
    const uint32_t wc = bad ? ui_theme::DANGER : ui_theme::WARN;
    lv_obj_set_style_text_color(s_topWarnLbl, c(wc), 0);
    lv_obj_set_style_text_color(lv_obj_get_child(s_topWarn, 0), c(wc), 0);
    lv_obj_set_style_border_color(s_topWarn, c(wc), 0);
  }
}

void render_popup() {
  const int p = due_popup();
  show(s_pop, p != 0);
  if (!p) return;
  const uint32_t ic = p == 2 ? ui_theme::DANGER : ui_theme::WARN;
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
  render_top_warn();
}

// ---- Build UI ---------------------------------------------------------------

void build_top_bar(lv_obj_t *root) {
  lv_obj_t *bar = make_card(root, LV_PCT(100), 48, 14);
  lv_obj_set_style_pad_hor(bar, 10, 0);
  lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

  // Left: Wi-Fi chip + Outdoor temperature chip
  lv_obj_t *left = make_plain(bar);
  lv_obj_set_size(left, LV_SIZE_CONTENT, LV_PCT(100));
  lv_obj_set_flex_flow(left, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(left, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(left, 8, 0);

  lv_obj_t *wifiPill = make_pill(left, 30, 12, 7);
  s_wifiIcon = ui_icons::wifi(wifiPill, 17, c(C_TXT_1));
  s_wifiLbl = make_label(wifiPill, tr("미연결", "Not connected"), &ui_font_xs, C_TXT_2);
  s_heaterIcon = ui_icons::thermo(wifiPill, 16, c(ui_theme::HEATER_ON));
  lv_obj_add_flag(s_heaterIcon, LV_OBJ_FLAG_HIDDEN);

  lv_obj_t *wxPill = make_pill(left, 30, 12, 6);
  ui_icons::sun(wxPill, 16, c(C_SUN));
  s_weatherSum = make_label(wxPill, tr("외기", "Outdoor"), &ui_font_xs, C_TXT_2);
  s_weatherTemp = make_label(wxPill, "--°C", &ui_font_sm, C_TXT_1);

  // Center: Date (muted) + Time (bright)
  lv_obj_t *clk = make_plain(bar);
  lv_obj_set_size(clk, LV_SIZE_CONTENT, LV_PCT(100));
  lv_obj_set_flex_flow(clk, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(clk, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(clk, 8, 0);
  s_dateLbl = make_label(clk, "--", &ui_font_xs, C_TXT_2);
  s_timeLbl = make_label(clk, "--:--", &ui_font_sm, C_TXT_1);

  // Right: System status / AI accuracy pill (or AC warning pill)
  lv_obj_t *right = make_plain(bar);
  lv_obj_set_size(right, LV_SIZE_CONTENT, LV_PCT(100));
  lv_obj_set_flex_flow(right, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(right, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

  s_statusPill = make_pill(right, 30, 12, 6);
  s_statusLbl = make_label(s_statusPill, tr("필터 정상", "Filter OK"), &ui_font_xs, C_TXT_1);

  s_topWarn = make_pill(right, 30, 12, 5);
  make_label(s_topWarn, LV_SYMBOL_WARNING, &lv_font_montserrat_14, ui_theme::DANGER);
  s_topWarnLbl = make_label(s_topWarn, "", &ui_font_xs, ui_theme::DANGER);
  lv_obj_add_flag(s_topWarn, LV_OBJ_FLAG_HIDDEN);
}

void build_left_hero(lv_obj_t *mid) {
  lv_obj_t *card = make_card(mid, 330, LV_PCT(100), 16);

  // Quiet top header: "AQI 156" on left, single status word on right (no heavy colored box)
  lv_obj_t *head = make_plain(card);
  lv_obj_set_pos(head, 20, 16);
  lv_obj_set_size(head, 290, 28);
  lv_obj_set_flex_flow(head, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(head, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

  lv_obj_t *aqiLeft = make_plain(head);
  lv_obj_set_size(aqiLeft, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(aqiLeft, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(aqiLeft, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
  lv_obj_set_style_pad_column(aqiLeft, 7, 0);
  lv_obj_t *aqiTag = make_label(aqiLeft, "AQI", &ui_font_xs, C_TXT_3);
  lv_obj_set_style_pad_bottom(aqiTag, 3, 0);
  s_aqiNum = make_label(aqiLeft, "--", &ui_font_md, C_TXT_1);

  s_aqiStatus = make_label(head, "-", &ui_font_sm, kAqiCol[0]);

  // Large centered open-bottom arc gauge (216x216 -> generous 198px clear interior)
  constexpr lv_coord_t kArcSize = 216;
  constexpr lv_coord_t kArcCy = 172;
  s_aqiArc = lv_arc_create(card);
  lv_obj_remove_style_all(s_aqiArc);
  lv_obj_clear_flag(s_aqiArc, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_size(s_aqiArc, kArcSize, kArcSize);
  lv_obj_align(s_aqiArc, LV_ALIGN_TOP_MID, 0, kArcCy - kArcSize / 2);
  lv_arc_set_bg_angles(s_aqiArc, 138, 42);
  lv_arc_set_range(s_aqiArc, 0, 100);
  lv_arc_set_value(s_aqiArc, 0);
  lv_obj_remove_style(s_aqiArc, nullptr, LV_PART_KNOB);
  lv_obj_set_style_arc_width(s_aqiArc, 9, LV_PART_MAIN);
  lv_obj_set_style_arc_color(s_aqiArc, c(C_TRACK), LV_PART_MAIN);
  lv_obj_set_style_arc_rounded(s_aqiArc, true, LV_PART_MAIN);
  lv_obj_set_style_arc_width(s_aqiArc, 9, LV_PART_INDICATOR);
  lv_obj_set_style_arc_color(s_aqiArc, c(kAqiCol[0]), LV_PART_INDICATOR);
  lv_obj_set_style_arc_rounded(s_aqiArc, true, LV_PART_INDICATOR);

  lv_obj_t *inCap = make_label(card, tr("실내", "Indoor"), &ui_font_tiny, C_TXT_3);
  lv_obj_align(inCap, LV_ALIGN_TOP_MID, 0, 108);

  lv_obj_t *tRow = make_plain(card);
  lv_obj_set_size(tRow, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(tRow, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(tRow, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
  lv_obj_set_style_pad_column(tRow, 3, 0);
  s_tempVal = make_label(tRow, "--", &ui_font_hero, C_TXT_1);
  lv_obj_t *tUnit = make_label(tRow, "°C", &ui_font_md, C_TXT_2);
  lv_obj_set_style_pad_top(tUnit, 7, 0);
  lv_obj_align(tRow, LV_ALIGN_TOP_MID, 2, 132);

  lv_obj_t *rhPill = make_pill(card, 30, 14, 6);
  make_label(rhPill, tr("습도", "RH"), &ui_font_tiny, C_TXT_3);
  s_rhVal = make_label(rhPill, "--%", &ui_font_sm, C_TXT_1);
  lv_obj_align(rhPill, LV_ALIGN_TOP_MID, 0, 224);
}

void build_ac_card(lv_obj_t *col) {
  s_acCard = make_card(col, LV_PCT(100), 154, 16);
  lv_obj_t *title = make_label(s_acCard, tr("냉난방", "A/C"), &ui_font_xs, C_TXT_3);
  lv_obj_set_pos(title, 16, 12);

  s_acBody = make_plain(s_acCard);
  lv_obj_set_size(s_acBody, LV_PCT(100), LV_PCT(100));
  lv_obj_add_flag(s_acBody, LV_OBJ_FLAG_OVERFLOW_VISIBLE);

  s_acBadgeSlot = make_slot(s_acBody, 66, 6, LV_SIZE_CONTENT, 28);
  lv_obj_set_style_bg_color(s_acBadgeSlot, c(C_PILL), 0);
  lv_obj_set_style_bg_opa(s_acBadgeSlot, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(s_acBadgeSlot, 10, 0);
  lv_obj_set_style_pad_hor(s_acBadgeSlot, 10, 0);
  lv_obj_set_flex_flow(s_acBadgeSlot, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(s_acBadgeSlot, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(s_acBadgeSlot, 7, 0);

  s_acDot = make_plain(s_acBadgeSlot);
  lv_obj_set_size(s_acDot, 7, 7);
  lv_obj_set_style_radius(s_acDot, 4, 0);
  lv_obj_set_style_bg_opa(s_acDot, LV_OPA_COVER, 0);
  s_acBadge = make_label(s_acBadgeSlot, "--", &ui_font_sm, C_TXT_1);

  s_acTempSlot = make_slot(s_acBody, 12, 46, 152, 54);
  lv_obj_set_style_pad_hor(s_acTempSlot, 8, 0);
  lv_obj_set_flex_flow(s_acTempSlot, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(s_acTempSlot, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(s_acTempSlot, 4, 0);
  s_acTemp = make_label(s_acTempSlot, "--", &ui_font_xxl, C_TXT_1);
  lv_obj_t *unit = make_label(s_acTempSlot, "°C", &ui_font_sm, C_TXT_2);
  lv_obj_set_style_pad_bottom(unit, 6, 0);

  lv_obj_t *wind = make_label(s_acBody, tr("바람세기", "Fan speed"), &ui_font_tiny, C_TXT_3);
  lv_obj_set_pos(wind, 214, 42);
  s_acFanSlot = make_slot(s_acBody, 208, 60, 206, 40);

  s_acFanBar[0] = make_plain(s_acFanSlot);
  lv_obj_set_size(s_acFanBar[0], 130, 8);
  lv_obj_set_pos(s_acFanBar[0], 6, 6);
  lv_obj_set_style_radius(s_acFanBar[0], 4, 0);
  lv_obj_set_style_bg_opa(s_acFanBar[0], LV_OPA_COVER, 0);
  s_acFanLbl[0] = make_label(s_acFanSlot, tr(kFanKo[0], kFanEn[0]), &ui_font_xs, C_TXT_3);
  lv_obj_set_width(s_acFanLbl[0], 130);
  lv_obj_set_style_text_align(s_acFanLbl[0], LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_pos(s_acFanLbl[0], 6, 18);
  lv_obj_add_flag(s_acFanBar[0], LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_flag(s_acFanLbl[0], LV_OBJ_FLAG_HIDDEN);

  for (int i = 1; i < AIM_FAN_STEPS; i++) {
    const int j = i - 1;
    s_acFanBar[i] = make_plain(s_acFanSlot);
    lv_obj_set_size(s_acFanBar[i], 58, 8);
    lv_obj_set_pos(s_acFanBar[i], 6 + j * 66, 6);
    lv_obj_set_style_radius(s_acFanBar[i], 4, 0);
    lv_obj_set_style_bg_opa(s_acFanBar[i], LV_OPA_COVER, 0);
    s_acFanLbl[i] = make_label(s_acFanSlot, tr(kFanKo[i], kFanEn[i]), &ui_font_xs, C_TXT_3);
    lv_obj_set_width(s_acFanLbl[i], 60);
    lv_obj_set_style_text_align(s_acFanLbl[i], LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(s_acFanLbl[i], 5 + j * 66, 18);
  }

  lv_obj_t *div = make_plain(s_acCard);
  lv_obj_set_pos(div, 16, 118);
  lv_obj_set_size(div, 398, 1);
  lv_obj_set_style_bg_color(div, c(C_DIVIDER), 0);
  lv_obj_set_style_bg_opa(div, LV_OPA_COVER, 0);

  s_acIndoor = make_label(s_acBody, "", &ui_font_tiny, C_TXT_3);
  lv_obj_align(s_acIndoor, LV_ALIGN_BOTTOM_LEFT, 16, -12);

  s_acStatus = make_label(s_acCard, "", &ui_font_tiny, C_TXT_2);
  lv_obj_align(s_acStatus, LV_ALIGN_BOTTOM_RIGHT, -16, -12);
  s_acHint = make_hint(s_acCard);
  lv_obj_align(s_acHint, LV_ALIGN_BOTTOM_RIGHT, -14, -9);
  s_acApply = make_label(s_acCard, tr("적용 중...", "Applying..."), &ui_font_xs, ui_theme::WARN);
  lv_obj_align(s_acApply, LV_ALIGN_TOP_RIGHT, -16, 12);
  lv_obj_add_flag(s_acApply, LV_OBJ_FLAG_HIDDEN);
}

void build_vent_card(lv_obj_t *col) {
  s_vCard = make_card(col, LV_PCT(100), 136, 16);
  lv_obj_t *title = make_label(s_vCard, tr("환기", "Vent"), &ui_font_xs, C_TXT_3);
  lv_obj_set_pos(title, 16, 12);

  s_vBody = make_plain(s_vCard);
  lv_obj_set_size(s_vBody, LV_PCT(100), LV_PCT(100));

  s_vBadgeSlot = make_slot(s_vBody, 56, 6, LV_SIZE_CONTENT, 28);
  lv_obj_set_style_bg_color(s_vBadgeSlot, c(C_PILL), 0);
  lv_obj_set_style_bg_opa(s_vBadgeSlot, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(s_vBadgeSlot, 10, 0);
  lv_obj_set_style_pad_hor(s_vBadgeSlot, 12, 0);
  lv_obj_set_flex_flow(s_vBadgeSlot, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(s_vBadgeSlot, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  s_vBadge = make_label(s_vBadgeSlot, "--", &ui_font_sm, C_TXT_1);

  s_vFilter = make_label(s_vBody, "", &ui_font_xs, C_TXT_2);
  lv_obj_align(s_vFilter, LV_ALIGN_TOP_RIGHT, -16, 12);
  lv_obj_add_flag(s_vFilter, LV_OBJ_FLAG_HIDDEN);

  s_vFanSlot = make_slot(s_vBody, 10, 56, 280, 34);
  lv_obj_t *n = make_label(s_vFanSlot, tr("풍량", "Fan"), &ui_font_sm, C_TXT_2);
  lv_obj_align(n, LV_ALIGN_LEFT_MID, 6, 0);
  for (int i = 0; i < 3; i++) {
    s_vSeg[i] = make_plain(s_vFanSlot);
    lv_obj_set_size(s_vSeg[i], 48, 10);
    lv_obj_set_style_radius(s_vSeg[i], 5, 0);
    lv_obj_set_style_bg_opa(s_vSeg[i], LV_OPA_COVER, 0);
    lv_obj_align(s_vSeg[i], LV_ALIGN_LEFT_MID, 62 + i * 54, 0);
  }
  s_vLvl = make_label(s_vFanSlot, "--", &ui_font_sm, C_TXT_1);
  lv_obj_align(s_vLvl, LV_ALIGN_LEFT_MID, 232, 0);

  s_vDiv = make_plain(s_vCard);
  lv_obj_set_pos(s_vDiv, 16, 100);
  lv_obj_set_size(s_vDiv, 398, 1);
  lv_obj_set_style_bg_color(s_vDiv, c(C_DIVIDER), 0);
  lv_obj_set_style_bg_opa(s_vDiv, LV_OPA_COVER, 0);
  lv_obj_add_flag(s_vDiv, LV_OBJ_FLAG_HIDDEN);

  s_vResv = make_plain(s_vCard);
  lv_obj_set_size(s_vResv, LV_SIZE_CONTENT, 18);
  lv_obj_set_flex_flow(s_vResv, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(s_vResv, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(s_vResv, 5, 0);
  ui_icons::clock(s_vResv, 14, c(C_TXT_2));
  s_vResvText = make_label(s_vResv, "", &ui_font_tiny, C_TXT_2);
  lv_obj_align(s_vResv, LV_ALIGN_BOTTOM_LEFT, 16, -10);
  lv_obj_add_flag(s_vResv, LV_OBJ_FLAG_HIDDEN);

  s_vHint = make_hint(s_vCard);
  lv_obj_align(s_vHint, LV_ALIGN_BOTTOM_LEFT, 14, -9);
  s_vMsg = make_label(s_vCard, "", &ui_font_xs, ui_theme::WARN);
  lv_obj_align(s_vMsg, LV_ALIGN_TOP_RIGHT, -16, 52);
  lv_obj_add_flag(s_vMsg, LV_OBJ_FLAG_HIDDEN);
}

void build_sensor_strip(lv_obj_t *root) {
  lv_obj_t *strip = make_plain(root);
  lv_obj_set_size(strip, LV_PCT(100), 84);
  lv_obj_set_flex_flow(strip, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_column(strip, 8, 0);

  using IconFn = lv_obj_t *(*)(lv_obj_t *, lv_coord_t, lv_color_t);
  struct Meta {
    IconFn icon;
    const char *name;
    const char *unit;
  };
  static const Meta kMeta[5] = {
      {ui_icons::dust, "PM2.5", "µg/m³"},
      {ui_icons::dust, "PM10", "µg/m³"},
      {ui_icons::cloud, "CO₂", "ppm"},
      {nullptr, "TVOC", "ppb"},
      {ui_icons::gasring, "CO", "ppm"},
  };

  for (int i = 0; i < 5; i++) {
    lv_obj_t *card = make_card(strip, LV_PCT(100), LV_PCT(100), 12);
    lv_obj_set_flex_grow(card, 1);

    lv_obj_t *top = make_plain(card);
    lv_obj_set_pos(top, 14, 14);
    lv_obj_set_size(top, 120, 20);
    lv_obj_set_flex_flow(top, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(top, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(top, 5, 0);
    if (kMeta[i].icon) kMeta[i].icon(top, 14, c(C_TXT_3));
    make_label(top, kMeta[i].name, &ui_font_xs, C_TXT_2);

    lv_obj_t *valRow = make_plain(card);
    lv_obj_set_pos(valRow, 14, 42);
    lv_obj_set_size(valRow, 120, 30);
    lv_obj_set_flex_flow(valRow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(valRow, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    lv_obj_set_style_pad_column(valRow, 4, 0);
    lv_obj_t *val = make_label(valRow, "--", &ui_font_md, C_TXT_1);
    lv_label_set_long_mode(val, LV_LABEL_LONG_CLIP);
    lv_obj_t *u = make_label(valRow, kMeta[i].unit, &ui_font_tiny, C_TXT_3);
    lv_obj_set_style_pad_bottom(u, 3, 0);

    s_senVal[i] = val;
  }
}

void build_popup(lv_obj_t *scr) {
  s_pop = make_plain(scr);
  lv_obj_set_size(s_pop, LV_PCT(100), LV_PCT(100));
  lv_obj_add_flag(s_pop, LV_OBJ_FLAG_FLOATING);
  lv_obj_set_style_bg_color(s_pop, c(0x000000), 0);
  lv_obj_set_style_bg_opa(s_pop, LV_OPA_60, 0);

  lv_obj_t *box = make_card(s_pop, 520, 290, 18);
  lv_obj_center(box);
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
  s_popBang = make_label(icon, "!", &ui_font_md, ui_theme::WARN);
  lv_obj_align(s_popBang, LV_ALIGN_CENTER, 0, 6);

  s_popTitle = make_label(box, "", &ui_font_md, C_TXT_1);
  s_popCode = make_label(box, "", &ui_font_xxl, ui_theme::WARN);
  s_popBody = make_label(box, "", &ui_font_sm, C_TXT_2);
  lv_obj_set_style_text_align(s_popBody, LV_TEXT_ALIGN_CENTER, 0);
  s_popFoot = make_label(box, "", &ui_font_sm, C_TXT_1);
  lv_obj_add_flag(s_pop, LV_OBJ_FLAG_HIDDEN);
}

// ---- Edit / Key Logic -------------------------------------------------------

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
    s_ac = ac.snapshot();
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
    if (s_focus == 0 && s_item == 0 && s_eMode == (int)Mode::Fan) continue;
    if (s_focus == 0 && s_item == 2 && s_eMode == (int)Mode::Auto) continue;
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
        const int cur = (s_eFan >= 1 && s_eFan < AIM_FAN_STEPS) ? s_eFan : 1;
        s_eFan = cur + dir < 1 ? 1 : cur + dir > AIM_FAN_STEPS - 1 ? AIM_FAN_STEPS - 1 : cur + dir;
      }
    }
  } else if (s_item == 0) {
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

void toggle_power() {
  s_editing = false;
  if (s_focus != 1) {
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
  const bool lost = ac_lost();
  if (lost != s_lastLost) {
    s_lastLost = lost;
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

  if (shown && link_on() && !due_popup() && touch::isPressed(touch::Button::Ok)) {
    if (!s_okDown) s_okDown = now ? now : 1;
    if (!s_okFired && now - s_okDown >= kOkLongMs) {
      s_okFired = true;
      toggle_power();
      s_lastKey = now;
      dirty = true;
    }
  } else {
    s_okDown = 0;
    s_okFired = false;
  }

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
  s_topWarn = nullptr;
  s_topWarnLbl = nullptr;
}

void set_sen_val(int idx, int val) {
  if (!s_screen || idx < 0 || idx >= 5 || !s_senVal[idx]) return;
  char buf[16];
  if (val < 0) snprintf(buf, sizeof(buf), "--");
  else snprintf(buf, sizeof(buf), "%d", val);
  lv_label_set_text(s_senVal[idx], buf);
}

}  // namespace

// ---- Public API -------------------------------------------------------------

lv_obj_t *create(lv_obj_t *parent) {
  s_screen = parent;
  s_editing = false;

  lv_obj_t *root = make_plain(parent);
  lv_obj_set_size(root, LV_PCT(100), LV_PCT(100));
  lv_obj_set_style_bg_color(root, c(C_BG), 0);
  lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
  lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_all(root, 14, 0);
  lv_obj_set_style_pad_row(root, 10, 0);
  lv_obj_add_event_cb(root, on_delete, LV_EVENT_DELETE, nullptr);

  build_top_bar(root);

  lv_obj_t *mid = make_plain(root);
  lv_obj_set_size(mid, LV_PCT(100), 300);
  lv_obj_set_flex_flow(mid, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_column(mid, 12, 0);
  build_left_hero(mid);

  lv_obj_t *col = make_plain(mid);
  lv_obj_set_height(col, LV_PCT(100));
  lv_obj_set_flex_grow(col, 1);
  lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(col, 10, 0);
  build_ac_card(col);
  build_vent_card(col);

  build_sensor_strip(root);
  build_popup(parent);

  if (!s_timer) s_timer = lv_timer_create(tick, 100, nullptr);
  s_lastKey = lv_tick_get();
  render();
  return root;
}

void set_wifi_connected(bool connected) {
  if (!s_screen) return;
  if (s_wifiIcon) lv_obj_set_style_opa(s_wifiIcon, connected ? LV_OPA_COVER : LV_OPA_40, 0);
  if (s_wifiLbl) {
    lv_label_set_text(s_wifiLbl, connected ? tr("연결됨", "Connected") : tr("미연결", "Not connected"));
    lv_obj_set_style_text_color(s_wifiLbl, c(connected ? C_TXT_1 : C_TXT_3), 0);
  }
}

void set_heater(bool on, bool running) {
  if (!s_screen || !s_heaterIcon) return;
  show(s_heaterIcon, on || running);
  lv_obj_set_style_opa(s_heaterIcon, running ? LV_OPA_COVER : LV_OPA_40, 0);
}

void set_weather(const char *summary, float outdoor_c) {
  if (!s_screen) return;
  if (s_weatherSum && summary) lv_label_set_text(s_weatherSum, summary);
  if (s_weatherTemp) {
    char buf[16];
    snprintf(buf, sizeof(buf), "%.0f°C", outdoor_c);
    lv_label_set_text(s_weatherTemp, buf);
  }
}

void set_time(int year, int month, int day, int hour24, int minute) {
  if (!s_screen) return;
  char dbuf[20], tbuf[16];
  snprintf(dbuf, sizeof(dbuf), "%04d/%02d/%02d", year, month, day);
  const bool pm = hour24 >= 12;
  int h12 = hour24 % 12;
  if (h12 == 0) h12 = 12;
  snprintf(tbuf, sizeof(tbuf), "%02d:%02d %s", h12, minute, pm ? "PM" : "AM");
  if (s_dateLbl) lv_label_set_text(s_dateLbl, dbuf);
  if (s_timeLbl) lv_label_set_text(s_timeLbl, tbuf);
}

void set_filter_status(const char *text, bool ok) {
  if (!s_screen || !s_statusLbl || !text) return;
  lv_label_set_text(s_statusLbl, text);
  lv_obj_set_style_text_color(s_statusLbl, c(ok ? C_TXT_1 : ui_theme::DANGER), 0);
  if (s_statusPill) {
    lv_obj_set_style_border_color(s_statusPill, c(ok ? C_BORDER_SUB : ui_theme::DANGER), 0);
  }
}

void set_aqi(int aqi, int level, const char *label) {
  if (!s_screen) return;
  if (level < 0 || level > 4) level = 0;
  const uint32_t col = kAqiCol[level];

  char buf[16];
  if (aqi < 0) snprintf(buf, sizeof(buf), "--");
  else snprintf(buf, sizeof(buf), "%d", aqi);
  lv_label_set_text(s_aqiNum, buf);

  lv_label_set_text(s_aqiStatus, (label && label[0]) ? label : "-");
  lv_obj_set_style_text_color(s_aqiStatus, c(col), 0);

  int fill = aqi < 0 ? 0 : (aqi * 100) / 500;
  if (fill > 100) fill = 100;
  if (aqi >= 0 && fill < 6) fill = 6;
  lv_arc_set_value(s_aqiArc, fill);
  lv_obj_set_style_arc_color(s_aqiArc, c(col), LV_PART_INDICATOR);
}

void set_indoor(float temp_c, int humidity_pct) {
  if (!s_screen) return;
  char buf[16];
  if (temp_c < -90.0f) snprintf(buf, sizeof(buf), "--");
  else snprintf(buf, sizeof(buf), "%.1f", temp_c);
  lv_label_set_text(s_tempVal, buf);

  if (humidity_pct < 0) snprintf(buf, sizeof(buf), "--%%");
  else snprintf(buf, sizeof(buf), "%d%%", humidity_pct);
  lv_label_set_text(s_rhVal, buf);
}

void set_sensors(int pm25, int pm10, int co2, int tvoc_ppb, int co) {
  if (!s_screen) return;
  set_sen_val(0, pm25);
  set_sen_val(1, pm10);
  set_sen_val(2, co2);
  set_sen_val(3, tvoc_ppb);
  set_sen_val(4, co);
}

void set_ac(const AcState &s) {
  const Link prev = s_ac.link;
  if (s.link == Link::Ok) {
    s_lostAcked = false;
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
  s_erv.resvKind = rc.mode == RC::START_RESERVE ? 1 : rc.mode == RC::STOP_RESERVE ? 2 : 0;
  s_erv.resvMin = s_erv.resvKind == 1 ? rc.startMin : s_erv.resvKind == 2 ? rc.stopMin : 0;
  if (!(s_editing && s_focus == 1)) render();
}

bool handle_key(touch::Button b) {
  if (!s_screen) return false;
  s_lastKey = lv_tick_get();
  using touch::Button;
  const int pop = due_popup();
  if (pop) {
    if (b == Button::Left || b == Button::Right) return false;
    if (b == Button::Ok) {
      if (pop == 1) s_lostAcked = true;
      else s_errAcked = s_ac.errorCode();
      s_okFired = true;
      render();
    }
    return b == Button::Ok || b == Button::Up || b == Button::Down || b == Button::Back;
  }
  bool used = true;
  if (s_editing) {
    switch (b) {
      case Button::Up: move_item(-1); break;
      case Button::Down: move_item(+1); break;
      case Button::Left: change_value(-1); break;
      case Button::Right: change_value(+1); break;
      case Button::Ok: save_edit(); break;
      case Button::Back: s_editing = false; break;
      default: used = false; break;
    }
  } else {
    switch (b) {
      case Button::Up: s_focus = link_on() ? 0 : 1; break;
      case Button::Down: s_focus = 1; break;
      case Button::Ok:
        if (s_focus >= 0) enter_edit();
        break;
      case Button::Back:
        if (s_focus < 0) used = false;
        else s_focus = -1;
        break;
      case Button::Left:
      case Button::Right:
        used = s_focus >= 0;
        break;
      default: used = false; break;
    }
  }
  if (used) render();
  return used;
}

}  // namespace ui_draft_clean
