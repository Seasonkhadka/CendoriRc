/*
 * Settings screen - sidebar + right-hand panel.
 *
 * The left list only picks a section. OK moves focus into the right panel
 * so Up/Down/Left/Right can change that page. OK again saves; Back
 * cancels. See ui_settings_screen.h for the full button model.
 */
#include "ui_settings_screen.h"
#include "ui_theme.h"
#include "ui_widgets.h"
#include "ui_ac_text.h"
#include "ui_icons.h"
#include "ui_soft_bg.h"
#include "fonts/ui_fonts.h"
#include "rc/RcCaps.h"
#include "rc/RcConfig.h"
#include "rc/RcController.h"
#include "aim/AcController.h"
#include "sched/WeeklyScheduler.h"
#include <time.h>

#include <stdio.h>
#include <string.h>
#include <string>

#include "io/sensors.h"
#include "net/WifiController.h"
#include "port/nvs_util.h"
#include "rs485/Rs485Config.h"
#include "ui_lang.h"
#include "ui_format.h"

using namespace ui_theme;
using ui_lang::tr;

namespace ui_settings_screen {

// ---- Light "glass" palette, same look as dashboard C (ui_main_screen_v3) ----
// These names hide the dark ui_theme colours inside this file only;
// dashboards A / B keep ui_theme.
constexpr uint32_t BG = 0xF2EDE4;              // dashboard C base (under the artwork)
constexpr uint32_t BAR_FROM = 0x1E7FE0;        // dashboard C fan bar blue
constexpr uint32_t CARD_BG = 0xFFFFFF;         // frosted white (GLASS_OPA)
constexpr uint32_t CARD_BG_ALT = 0xFFFFFF;
constexpr uint32_t BORDER = 0xD6DDE3;          // keys / chips outline
constexpr uint32_t TRACK = 0xDCD3F7;           // lavender track (dashboard C fan bar)
constexpr uint32_t TEXT_PRIMARY = 0x2F3437;
constexpr uint32_t TEXT_SECONDARY = 0x4A4F52;
constexpr uint32_t TEXT_DIM = 0x8C9196;
constexpr uint32_t ACCENT_CYAN = 0x0E8A9A;     // teal accent (lit mode button text)
constexpr uint32_t ACCENT_CYAN_DIM = 0x7FC7CF;
constexpr uint32_t GOOD = 0x14917F;
constexpr uint32_t WARN = 0xD97706;
constexpr uint32_t DANGER = 0xDC2626;
constexpr uint32_t PILL_BG = 0xFFFFFF;         // picked option: solid white ...
constexpr uint32_t PILL_GLOW = 0x9EE7EF;       // ... with a cyan glow ...
constexpr uint32_t PILL_TEXT = 0x0E8A9A;       // ... and teal text
constexpr uint32_t PILL_TEXT_SUB = 0x4A4F52;
constexpr lv_opa_t GLASS_OPA = LV_OPA_50;

// No drop shadows on cards (dashboard C uses flat frosted panels).
inline void elevate(lv_obj_t *) {}

// Frosted panel: translucent white, thin white rim.
inline void glass(lv_obj_t *o, lv_coord_t radius) {
  lv_obj_set_style_bg_color(o, c(CARD_BG), 0);
  lv_obj_set_style_bg_opa(o, GLASS_OPA, 0);
  lv_obj_set_style_radius(o, radius, 0);
  lv_obj_set_style_border_width(o, 1, 0);
  lv_obj_set_style_border_color(o, c(0xFFFFFF), 0);
  lv_obj_set_style_border_opa(o, LV_OPA_80, 0);
}

// Rebuilds whichever content panel is currently shown - defined further
// down (outer namespace, alongside create()/select_menu()/etc.), but the
// AHU send/confirm plumbing inside the anonymous namespace below needs
// to call it before that point, hence the forward declaration here (same
// outer scope as the real definition - a declaration inside the nested
// anonymous namespace would just create a second, unrelated symbol).
void refresh_content();
void seed_live();  // live state -> s_data for the shown page (preview outside a page)

namespace {

// Sections. The sidebar shows them in s_order: today's 7 items, or with the
// Samsung AC link active the same 7 (same names, same order) plus 냉난방 설정
// after 환기 설정 .
enum Sec { SEC_AIR, SEC_SCHED, SEC_WIFI, SEC_FILTER, SEC_CLOCK, SEC_LANG, SEC_ENG, SEC_AC };
constexpr int kMenuCount = 8;  // sections (kMenu entries)

struct MenuItem {
  const char *title;    // Korean title
  const char *subtitle; // "(English)" under the Korean title
  const char *title_en; // English title (English UI, no subtitle)
  bool enabled; // false = greyed out / not yet available
  bool locked;  // true = show a lock icon (password-protected section)
};

const MenuItem kMenu[kMenuCount] = {
    {"환기 설정 ", "(Airflow)", "Airflow", true, false},
    {"예약 설정", "(Schedule)", "Schedule", true, false},
    {"네트워크 설정", "(Wi-Fi)", "Wi-Fi", true, false},
    {"필터 상태", "(Filter)", "Filter", true, false},
    {"시간 설정", "(Clock)", "Clock", true, false},
    {"언어 설정", "(Language)", "Language", true, false},
    {"기기 설정", "(Engineer Mode)", "Engineer Mode", true, true},
    {"냉난방 설정", "(A/C)", "A/C", true, false},
};

const int kOrderOff[] = {SEC_AIR, SEC_SCHED, SEC_WIFI, SEC_FILTER, SEC_CLOCK, SEC_LANG, SEC_ENG};
const int kOrderAc[] = {SEC_AIR, SEC_AC, SEC_SCHED, SEC_WIFI, SEC_FILTER, SEC_CLOCK, SEC_LANG, SEC_ENG};
bool s_acMenu = false;            // sidebar built with the AC items
int s_slots = 7;                  // items in the sidebar
int s_selected = 0;               // sidebar slot
const int *order() { return s_acMenu ? kOrderAc : kOrderOff; }
int sel() { return order()[s_selected]; }  // section shown

// Engineer Mode is a locked sub-area with its own nested sidebar (3 items)
// and its own content panel per item - selecting it in the outer sidebar
// shows a simple "portal" panel; pressing OK on that portal drills in.
constexpr int kEngMenuCount = 5;
struct EngMenuItem {
  const char *title;
  const char *subtitle;
  const char *title_en;
};
const EngMenuItem kEngMenu[kEngMenuCount] = {
    {"ID 설정", "(Device ID)", "Device ID"},
    {"VSP 설정", "(Motor VSP)", "Motor VSP"},
    {"PIN 설정", "(Change PIN)", "Change PIN"},
    {"삼성 연동", "(Samsung A/C)", "Samsung A/C"},
    {"기능 설정", "(Unit modes)", "Unit modes"},
};

// Section title: the same with or without the AC link.
const char *menu_title(int i) { return tr(kMenu[i].title, kMenu[i].title_en); }
const char *eng_menu_title(int i) { return tr(kEngMenu[i].title, kEngMenu[i].title_en); }

int s_filterTab = 0;  // 필터 page: 0 환기 / 1 에어컨 (AC menu only)
int s_schedTab = 0;   // 예약 page: 0 타이머 (old relative reservation) / 1 주간 예약
int s_weekEdit = -1;  // 주간 예약 entry open in the editor, -1 = list
sched::Entry s_weekWork;  // editor working copy

enum class Mode { Outer, Engineer };
Mode s_mode = Mode::Outer;

lv_obj_t *s_breadcrumbRoot = nullptr;
lv_obj_t *s_breadcrumbSection = nullptr;
lv_obj_t *s_breadcrumbLock = nullptr;
lv_obj_t *s_breadcrumbWifi = nullptr;
lv_obj_t *s_breadcrumbTime = nullptr;
// Wi-Fi state, pushed in through set_wifi_state().
WifiDto s_wifi;
// Wi-Fi panel page while editing it: status / QR setup / network list /
// password keyboard. Outside the panel it always shows the status page.
enum class WifiView { Main, Qr, Scan, Keyboard };
WifiView s_wifiView = WifiView::Main;
int s_wifiSel = 0;          // network list selection (index apCount = "rescan")
char s_kbSsid[33] = "";     // network the keyboard types a password for
std::string s_kbText;       // password typed so far
int s_kbPage = 0;           // 0 abc / 1 ABC / 2 #+=
int s_kbRow = 0, s_kbCol = 0;
// Current RTC time, pushed in through set_time() (Schedule "acts at" line).
bool s_clockValid = false;
int s_clockY = 2026, s_clockMo = 1, s_clockD = 1, s_clockH = 0, s_clockM = 0;

lv_obj_t *s_sidebarSlot = nullptr; // rebuilt on Outer <-> Engineer switch
lv_obj_t *s_menuCards[kMenuCount] = {};
lv_obj_t *s_menuTitles[kMenuCount] = {};
lv_obj_t *s_menuSubtitles[kMenuCount] = {};
lv_obj_t *s_engMenuCards[kEngMenuCount] = {};
lv_obj_t *s_engMenuTitles[kEngMenuCount] = {};
lv_obj_t *s_engMenuSubtitles[kEngMenuCount] = {};

lv_obj_t *s_contentPanel = nullptr;
int s_engSelected = 0; // engineer sub-sidebar index (0-2), while s_mode == Engineer
bool s_pinOpen = false;
int s_pinPos = 0;
int s_pinDigit[4] = {};
bool s_pinWrong = false;
int s_savedPin = RC_ENGINEER_PIN;

int clamp_pin(int v) {
  if (v < 0) return 0;
  if (v > 9999) return 9999;
  return v;
}

void digits_from_pin(int pin, int d[4]) {
  pin = clamp_pin(pin);
  d[0] = pin / 1000;
  d[1] = (pin / 100) % 10;
  d[2] = (pin / 10) % 10;
  d[3] = pin % 10;
}

int pin_from_digits(const int d[4]) {
  return clamp_pin(d[0] * 1000 + d[1] * 100 + d[2] * 10 + d[3]);
}

void load_pin() {
  uint16_t v = 0;
  if (nvs_util::loadU16("ui", "eng_pin", &v)) s_savedPin = clamp_pin((int)v);
}

void save_pin(int pin) {
  s_savedPin = clamp_pin(pin);
  nvs_util::saveU16("ui", "eng_pin", (uint16_t)s_savedPin);
}

void pin_reset() {
  s_pinOpen = false;
  s_pinPos = 0;
  s_pinWrong = false;
  s_pinDigit[0] = s_pinDigit[1] = s_pinDigit[2] = s_pinDigit[3] = 0;
}

bool pin_matches() {
  return pin_from_digits(s_pinDigit) == s_savedPin;
}

// Right-panel edit session. While s_in_panel is true, arrows change the
// working copy (s_data). s_snap is the last saved copy; Back restores it.
bool s_in_panel = false;
int s_panel_row = 0;

struct SettingsData {
  // Local picks for the RC controls - seeded from RcController state on
  // entering the panel, sent only by fire_*() on OK.
  int ahu_mode = 0;        // top-level mode: 0 전열 / 1 바이패스 / 2 청정 / 3 자동 / 4 AI
  int vent_sub = 0;        // 전열 / 바이패스 방식: 0 일반 (balanced) / 1 양압 / 2 음압
  int press_kind = RC::PRESS_POSITIVE; // "다시 설정" row: which pressure mode to set up again
  int ahu_volume = 1;      // 1 low / 2 mid / 3 high (stop = power key)
  int resv_type = 0;       // 0 가동예약 / 1 정지예약 / 2 취침 / 3 취소 (old RC order)
  int resv_min = 60;       // 10..1440, 10-minute steps
  int eng_id = 1;        // device ID 1..99 (decimal = ID byte)
  // VSP edit buffer, 0.05 V units, old RC order:
  // 전열 배기 L/M/H, 전열 급기 L/M/H, 바이패스 배기 L/M/H, 바이패스 급기 L/M/H
  int vsp[12] = {};
  int vsp_slot = 0;      // 0..11 - Left/Right moves, Up/Down changes the value
  int filter_init = RC_FILTER_INIT_DEFAULT_X100; // x100 h
  int clock_y = 2026, clock_mo = 1, clock_d = 1, clock_h = 12, clock_mi = 0;
  int lang = 0;         // ui_lang::Lang: 0 한국어 / 1 English
  int pin = 0;          // 0000~9999, Engineer PIN edit
  // 냉난방 설정 (local picks, sent on OK)
  int ac_power = 0, ac_mode = 1, ac_temp = 240, ac_fan = 0, ac_swing = 0, ac_purify = 0;
  // 기기 설정 > 삼성 연동
  // 기기 설정 > 기능 설정: modes this ERV has
  int cap_bypass = 1, cap_clean = 1;
};

// Set when a new language was saved; main.cpp rebuilds the screens.
bool s_langChanged = false;

SettingsData s_data;
SettingsData s_snap;

// Pressure-mode setup wizard (Airflow panel): room type -> people / toilets ->
// result -> [적용]. Only Apply reaches the controller; nothing before it
// changes the unit.
struct PressWizard {
  bool open = false;
  uint8_t kind = RC::PRESS_POSITIVE;
  int step = 0;   // 0 room type, 1 count, 2 result
  int room = 0;
  int count = 1;
};
PressWizard s_wiz;

int wrap(int v, int n) { return (v % n + n) % n; }

void apply_focus_frame(lv_obj_t *obj, bool focused) {
  if (!obj) return;
  if (focused && s_in_panel) {
    lv_obj_set_style_outline_width(obj, 2, 0);
    lv_obj_set_style_outline_color(obj, c(ACCENT_CYAN), 0);
    lv_obj_set_style_outline_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_style_outline_pad(obj, 3, 0);
  } else {
    lv_obj_set_style_outline_width(obj, 0, 0);
  }
}

void snapshot_data() { s_snap = s_data; }
void restore_data() { s_data = s_snap; }

// ---- RC state (RcController) -------------------------------------------
// s_data.ahu_* is the local pick edited with Left/Right. s_rc is the
// controller's current state, pushed in through set_state(). OK only calls
// a controller command: the change reaches MAIN in the next poll reply.
RcDto s_rc;
lv_obj_t *s_screen = nullptr;
char s_ahuResultBuf[96] = "";
const char *s_ahuResultMsg = nullptr;

// 취침 / 취소 are one-shot. Sidebar preview and a new edit session both
// start at 가동 예약 so cancel does not stick after OK, Back, and 설정 again.
void reset_schedule_picks() {
  s_data.resv_type = 0;
  s_data.resv_min = s_rc.startMin >= RC_RESERVE_STEP_MIN ? s_rc.startMin : 60;
}


void show_result(bool ok) {
  snprintf(s_ahuResultBuf, sizeof(s_ahuResultBuf), "%s",
           ok ? tr("적용됨 - 다음 응답에 전송", "Queued - sent in the next reply")
              : tr("무시됨 - 잠금/꺼짐/자동/취침/양압·음압", "Ignored - LOCK/OFF/AUTO/SLEEP/PRESSURE"));
  s_ahuResultMsg = s_ahuResultBuf;
  refresh_content();
}

void open_wizard(uint8_t kind) {
  int n = 0;
  const RC::PressureRoom *rooms = RC::pressureRooms(kind, n);
  const RC::PressureSetup *saved = s_rc.pressureSetup(kind);
  const bool have = saved && saved->valid && saved->room < n;
  s_wiz.open = true;
  s_wiz.kind = kind;
  s_wiz.step = 0;
  s_wiz.room = have ? saved->room : 0;
  s_wiz.count = have ? saved->count : rooms[s_wiz.room].defCount;
  s_ahuResultMsg = nullptr;
  refresh_content();
}

// Mode only - fan speed and power are untouched. A pressure mode that was
// never set up opens the setup wizard instead (nothing is sent).
// Returns false when the wizard was opened instead of sending.
bool fire_mode_only(bool &ok) {
  static const char *names[RC::UI_MODE_COUNT] = {"ventilation", "bypass", "clean", "auto", "ai",
                                                 "positive",    "negative", "bypass_positive", "bypass_negative"};
  // 전열 / 바이패스 + 양압 / 음압 -> the RC pressure modes on that air path;
  // + 일반 -> plain ventilation / bypass.
  int m = s_data.ahu_mode;
  if (m == RC::UI_VENTILATION && s_data.vent_sub == 1) m = RC::UI_POSITIVE;
  if (m == RC::UI_VENTILATION && s_data.vent_sub == 2) m = RC::UI_NEGATIVE;
  if (m == RC::UI_BYPASS && s_data.vent_sub == 1) m = RC::UI_BP_POSITIVE;
  if (m == RC::UI_BYPASS && s_data.vent_sub == 2) m = RC::UI_BP_NEGATIVE;
  if (m >= RC::UI_POSITIVE) {
    const uint8_t kind = (m == RC::UI_POSITIVE || m == RC::UI_BP_POSITIVE) ? RC::PRESS_POSITIVE : RC::PRESS_NEGATIVE;
    const RC::PressureSetup *saved = s_rc.pressureSetup(kind);
    if (!saved || !saved->valid) {
      open_wizard(kind);
      return false;
    }
  }
  ok = RcController::instance().setModeState(names[m]);
  s_snap.ahu_mode = s_data.ahu_mode;
  s_snap.vent_sub = s_data.vent_sub;
  return true;
}

// 환기 설정 OK: sends every row the user changed on the page in one go
// (mode / 방식 first, then fan), so several picks need just one OK.
// The fan pick is dropped when the new mode picks the fan itself
// (자동, 양압 / 음압). With nothing changed it re-sends the mode.
void fire_airflow() {
  const bool modeChanged = s_data.ahu_mode != s_snap.ahu_mode || s_data.vent_sub != s_snap.vent_sub;
  const bool fanChanged = s_data.ahu_volume != s_snap.ahu_volume;
  bool ok = true;
  if (modeChanged || !fanChanged) {
    bool sent = false;
    if (!fire_mode_only(sent)) return;  // wizard opened; it starts the mode itself
    ok = sent;
  }
  if (fanChanged) {
    const bool pathMode = s_data.ahu_mode == RC::UI_VENTILATION || s_data.ahu_mode == RC::UI_BYPASS;
    const bool fanByRc = s_data.ahu_mode == RC::UI_AUTO || s_data.ahu_mode == RC::UI_AI || (pathMode && s_data.vent_sub != 0);
    if (fanByRc) {
      s_data.ahu_volume = s_snap.ahu_volume;
    } else {
      ok &= RcController::instance().setVolumeState(std::to_string(s_data.ahu_volume));
      s_snap.ahu_volume = s_data.ahu_volume;
    }
  }
  show_result(ok);
}

// Schedule panel send row: one-shot, leaves the panel afterwards.
bool s_goHome = false;  // take_go_home(): 취침 set, leave settings

void fire_reservation() {
  const int type = s_data.resv_type;
  std::string cmd;
  switch (type) {
    case 0: cmd = "start_reserve_" + std::to_string(s_data.resv_min); break;
    case 1: cmd = "stop_reserve_" + std::to_string(s_data.resv_min); break;
    case 2: cmd = "sleep"; break;
    default: cmd = "cancel"; break;
  }
  bool ok = RcController::instance().setReservationState(cmd);
  if (ok && type == 2) s_goHome = true;  // 취침: straight back to the main screen
  s_in_panel = false;
  s_panel_row = 0;
  if (type >= 2) reset_schedule_picks();
  show_result(ok);
}

// Persistent footer bar. Labels are rebuilt by set_footer() whenever
// the user enters/leaves the right panel or changes section.
lv_obj_t *s_footerBar = nullptr;
void set_footer();

// ---- style helpers (plain / row / label shared: ui_widgets.h) ----

using ui_widgets::make_plain;
using ui_widgets::make_row;
using ui_widgets::make_label;

lv_obj_t *make_card(lv_obj_t *parent, uint32_t bg) {
  (void)bg;  // every card is the same frosted glass (dashboard C)
  lv_obj_t *card = make_plain(parent);
  glass(card, 16);
  return card;
}

// A segmented-control option that always shows a radio dot (filled when
// selected, hollow when not) - used for the airflow-mode row.
lv_obj_t *make_mode_option(lv_obj_t *parent, const char *main_text, const char *sub_text, bool selected) {
  lv_obj_t *pill = make_plain(parent);
  lv_obj_set_size(pill, LV_PCT(100), LV_PCT(100));
  lv_obj_set_flex_grow(pill, 1);
  lv_obj_set_style_radius(pill, 12, 0);
  lv_obj_set_style_bg_opa(pill, selected ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
  lv_obj_set_style_bg_color(pill, c(PILL_BG), 0);
  if (selected) {
    lv_obj_set_style_shadow_width(pill, 14, 0);
    lv_obj_set_style_shadow_color(pill, c(PILL_GLOW), 0);
    lv_obj_set_style_shadow_opa(pill, LV_OPA_40, 0);
  }
  lv_obj_set_flex_flow(pill, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(pill, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

  lv_obj_t *top = make_row(pill, LV_SIZE_CONTENT, LV_SIZE_CONTENT, 5);
  lv_obj_t *dot = lv_obj_create(top);
  lv_obj_remove_style_all(dot);
  lv_obj_set_size(dot, 9, 9);
  lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
  if (selected) {
    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(dot, c(PILL_TEXT), 0);
  } else {
    lv_obj_set_style_bg_opa(dot, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(dot, 1, 0);
    lv_obj_set_style_border_color(dot, c(TEXT_SECONDARY), 0);
  }
  make_label(top, main_text, &ui_font_sm, selected ? PILL_TEXT : TEXT_PRIMARY);

  if (sub_text[0]) make_label(pill, sub_text, &ui_font_xs, selected ? PILL_TEXT_SUB : TEXT_DIM);
  return pill;
}

// Small status strip shared by the Airflow and Schedule panels: shows
// "sending...", the last send result, or idle - never silent about which
// of the three it is.
void build_ahu_status_strip(lv_obj_t *parent) {
  lv_obj_t *card = make_card(parent, CARD_BG_ALT);
  lv_obj_set_size(card, LV_PCT(100), 36);
  lv_obj_set_flex_grow(card, 0);
  lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  const char *text = s_rc.linkLost ? tr("통신 끊김", "No link to main unit")
                                   : (s_ahuResultMsg ? s_ahuResultMsg : tr("PLC 대기", "PLC idle"));
  make_label(card, text, &ui_font_xs, s_rc.linkLost ? ACCENT_CYAN : TEXT_DIM);
}

// Current RC state (what the next reply to MAIN will carry), separate from
// the editable pick below.
void build_ahu_confirmed_badge(lv_obj_t *parent) {
  static const char *modeShort[RC::UI_MODE_COUNT] = {"Ventilation", "Bypass", "Clean", "Auto", "AI",
                                                     "Positive",    "Negative", "Bypass positive", "Bypass negative"};
  char buf[96];
  static const char *fanName[4] = {"Off", "Low", "Mid", "High"};  // same words as the dashboards
  static const char *fanKo[4] = {"정지", "약", "중", "강"};
  const int vol = s_rc.effectiveVolume() <= 3 ? s_rc.effectiveVolume() : 0;
  const int m = s_rc.uiMode();
  snprintf(buf, sizeof(buf), "%s: %s / %s / %s%s%s", tr("현재 상태", "State"),
           s_rc.isRunning() ? tr("켜짐", "ON") : tr("꺼짐", "OFF"),
           tr(ui_format::mode_ko(m), modeShort[m]), tr(fanKo[vol], fanName[vol]),
           s_rc.night ? tr(" / 취침", " / SLEEP") : "", s_rc.ahuLock ? tr(" / 잠금", " / LOCK") : "");
  lv_obj_t *l = make_label(parent, buf, &ui_font_xs, TEXT_DIM);
  lv_obj_set_flex_grow(l, 0);

  // Pressure-mode status: both airflows, offset, CO2 boost.
  uint16_t sup = 0, exh = 0;
  if (s_rc.pressureAirflow(sup, exh)) {
    const RC::PressureSetup *ps = s_rc.pressureSetup(s_rc.pressure);
    const bool pos = s_rc.pressure == RC::PRESS_POSITIVE;
    snprintf(buf, sizeof(buf), "%s %c%u%%  %s %u m³/h · %s %u m³/h%s", pos ? tr("양압 모드", "Positive mode")
             : tr("음압 모드", "Negative mode"), pos ? '+' : '-', (unsigned)ps->offsetPct, tr("급기", "Supply"),
             (unsigned)sup, tr("배기", "Exhaust"), (unsigned)exh,
             s_rc.pressBoost ? tr(" · CO₂ 부스트 동작 중", " · CO₂ boost active") : "");
    lv_obj_t *pl = make_label(parent, buf, &ui_font_xs, ACCENT_CYAN);
    lv_obj_set_flex_grow(pl, 0);
  }
}

// ---- Airflow section -> repurposed as live AHU control -----------------
// Up/Down selects a row; Left/Right only edits the LOCAL pick
// (s_data.ahu_mode/ahu_volume) - nothing is sent yet. OK
// (handle_ok()) sends the focused row's command and stays in the panel;
// Back discards whatever was picked but never sent (see handle_back()).

void build_pressure_wizard(lv_obj_t *parent);

// Airflow panel rows. 전열 and 바이패스 show their 방식 row (일반 / 양압 / 음압)
// and the pressure re-run row; the other modes show only mode + fan.
enum AirRow { AIR_MODE, AIR_VENT, AIR_FAN, AIR_RERUN };

bool vent_picked() { return s_data.ahu_mode == RC::UI_VENTILATION || s_data.ahu_mode == RC::UI_BYPASS; }

int airflow_row_count() { return vent_picked() ? 4 : 2; }

AirRow airflow_row(int idx) {
  static const AirRow vent[4] = {AIR_MODE, AIR_VENT, AIR_FAN, AIR_RERUN};
  static const AirRow other[2] = {AIR_MODE, AIR_FAN};
  return vent_picked() ? vent[idx < 4 ? idx : 0] : other[idx < 2 ? idx : 0];
}

bool airflow_focused(AirRow r) { return airflow_row(s_panel_row) == r; }

// One choice in a row card: white filled pill when picked, plain text
// otherwise - the only selection indicator. icon: 0 none, 1 양압, 2 음압.
// enabled = false: a mode this unit does not have - dim, never picked.
void make_choice(lv_obj_t *parent, const char *text, bool sel, int icon, bool enabled = true) {
  lv_obj_t *pill = make_plain(parent);
  lv_obj_set_height(pill, LV_PCT(100));
  lv_obj_set_flex_grow(pill, 1);
  lv_obj_set_style_radius(pill, 12, 0);
  lv_obj_set_style_bg_color(pill, c(PILL_BG), 0);
  lv_obj_set_style_bg_opa(pill, sel ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
  if (sel) {
    lv_obj_set_style_shadow_width(pill, 12, 0);
    lv_obj_set_style_shadow_color(pill, c(PILL_GLOW), 0);
    lv_obj_set_style_shadow_opa(pill, LV_OPA_60, 0);
  }
  lv_obj_set_flex_flow(pill, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(pill, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(pill, 5, 0);
  const uint32_t col = sel ? PILL_TEXT : enabled ? TEXT_SECONDARY : TEXT_DIM;
  if (!enabled) lv_obj_set_style_opa(pill, LV_OPA_40, 0);
  if (icon == 1) ui_icons::pressure_out(pill, 16, c(col));
  if (icon == 2) ui_icons::pressure_in(pill, 16, c(col));
  make_label(pill, text, &ui_font_sm, col);
}

// Row card: optional title on the left, choices filling the rest.
lv_obj_t *make_choice_card(lv_obj_t *parent, lv_coord_t h, const char *title, bool focused) {
  lv_obj_t *card = make_card(parent, CARD_BG);
  lv_obj_set_size(card, LV_PCT(100), h);
  lv_obj_set_flex_grow(card, 0);
  lv_obj_set_style_pad_all(card, 6, 0);
  lv_obj_set_style_pad_left(card, title ? 16 : 6, 0);
  lv_obj_set_flex_flow(card, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(card, 6, 0);
  apply_focus_frame(card, focused);
  if (title) {
    lv_obj_t *t = make_label(card, title, &ui_font_md, TEXT_PRIMARY);
    lv_obj_set_width(t, 118);
  }
  return card;
}

void build_airflow_panel(lv_obj_t *parent) {
  if (s_wiz.open) {
    build_pressure_wizard(parent);
    return;
  }
  build_ahu_confirmed_badge(parent);

  // Row: mode (전열 모드 / 바이패스 / 청정 / 자동 / AI)
  static const char *modeMain[5] = {"전열 모드", "바이패스", "청정", "자동", "AI"};
  static const char *modeEn[5] = {"Ventilation", "Bypass", "Clean", "Auto", "AI"};
  lv_obj_t *mode_card = make_choice_card(parent, 52, nullptr, airflow_focused(AIR_MODE));
  for (int i = 0; i < 5; i++)
    make_choice(mode_card, tr(modeMain[i], modeEn[i]), i == s_data.ahu_mode, 0, rc_caps::modeAllowed((RC::UiMode)i));

  // Row: 전열 / 바이패스 방식 (only under those two) - 일반 / 양압 / 음압
  if (vent_picked()) {
    static const char *subMain[3] = {"일반", "양압", "음압"};
    static const char *subEn[3] = {"Normal", "Positive", "Negative"};
    const bool bp = s_data.ahu_mode == RC::UI_BYPASS;
    lv_obj_t *sub = make_choice_card(parent, 48, bp ? tr("바이패스 방식", "Bypass type") : tr("환기 방식", "Ventilation type"),
                                     airflow_focused(AIR_VENT));
    for (int i = 0; i < 3; i++) make_choice(sub, tr(subMain[i], subEn[i]), i == s_data.vent_sub, i);
  }

  // Row: fan level
  static const char *volMain[3] = {"약", "중", "강"};
  static const char *volEn[3] = {"Low", "Mid", "High"};
  lv_obj_t *vol = make_choice_card(parent, 48, tr("풍량", "Fan"), airflow_focused(AIR_FAN));
  for (int i = 0; i < 3; i++) make_choice(vol, tr(volMain[i], volEn[i]), i + 1 == s_data.ahu_volume, 0);

  // Row: re-run the pressure setup (only under 전열 / 바이패스) - plain text.
  // Left/Right picks 양압 / 음압, OK opens the wizard.
  if (vent_picked()) {
    lv_obj_t *rerun = make_card(parent, CARD_BG);
    lv_obj_set_size(rerun, LV_PCT(100), 40);
    lv_obj_set_flex_grow(rerun, 0);
    lv_obj_set_style_pad_hor(rerun, 16, 0);
    lv_obj_set_flex_flow(rerun, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(rerun, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    const bool focus = airflow_focused(AIR_RERUN);
    apply_focus_frame(rerun, focus);
    make_label(rerun, tr("양압/음압 다시 설정", "Re-run pressure setup"), &ui_font_xs, TEXT_PRIMARY);
    const uint8_t k = (uint8_t)s_data.press_kind;
    const RC::PressureSetup *ps = s_rc.pressureSetup(k);
    char sub[24];
    if (ps && ps->valid) snprintf(sub, sizeof(sub), "%c%u%%", k == RC::PRESS_POSITIVE ? '+' : '-', (unsigned)ps->offsetPct);
    else snprintf(sub, sizeof(sub), "%s", tr("미설정", "Not set"));
    char text[64];
    snprintf(text, sizeof(text), (s_in_panel && focus) ? "<  %s %s  >" : "%s %s",
             k == RC::PRESS_POSITIVE ? tr("양압", "Positive") : tr("음압", "Negative"), sub);
    make_label(rerun, text, &ui_font_xs, (s_in_panel && focus) ? TEXT_PRIMARY : TEXT_SECONDARY);
  }

  build_ahu_status_strip(parent);
}

// ---- Schedule section - old RC reservation (SHR-L2 2.3) ---------------
// Row 0: type pills, Left/Right cycles 가동예약 -> 정지예약 -> 취침 -> 취소.
// Row 1: time stepper in 10-minute steps (start / stop reservation only).
// OK on either row sends (fire_reservation()) and leaves the panel.

// Round "-" / "+" key of the time stepper.
void make_step_key(lv_obj_t *parent, const char *glyph, bool active) {
  lv_obj_t *key = make_plain(parent);
  lv_obj_set_size(key, 52, 52);
  lv_obj_set_style_radius(key, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(key, c(CARD_BG_ALT), 0);
  lv_obj_set_style_bg_opa(key, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(key, 1, 0);
  lv_obj_set_style_border_color(key, c(active ? TEXT_SECONDARY : BORDER), 0);
  lv_obj_t *l = make_label(key, glyph, &ui_font_md, active ? TEXT_PRIMARY : TEXT_DIM);
  lv_obj_center(l);
}

// "0:10 후 가동 (03:00 PM)" / "Start after 0:10 (03:00 PM)"; no clock time
// without the RTC.
void reservation_info(char *buf, size_t n) {
  const int type = s_data.resv_type;
  if (type == 2) {
    snprintf(buf, n, "%s", tr("취침 모드 - 약풍 8시간", "Sleep mode - Low fan, 8 h"));
    return;
  }
  if (type == 3) {
    snprintf(buf, n, "%s", tr("예약 취소", "Cancel reservation"));
    return;
  }
  const int h = s_data.resv_min / 60, mi = s_data.resv_min % 60;
  char at[16] = "";
  if (s_clockValid) {
    const int t = (s_clockH * 60 + s_clockM + s_data.resv_min) % (24 * 60);
    char hm[12];
    ui_format::clock(hm, sizeof(hm), t / 60, t % 60);
    snprintf(at, sizeof(at), " (%s)", hm);
  }
  if (ui_lang::en()) snprintf(buf, n, "%s %d:%02d%s", type == 0 ? "Start after" : "Stop after", h, mi, at);
  else snprintf(buf, n, "%d:%02d 후 %s%s", h, mi, type == 0 ? "가동" : "정지", at);
}

void build_week_panel(lv_obj_t *parent);

void build_schedule_tabs(lv_obj_t *parent) {
  lv_obj_t *r = make_choice_card(parent, 40, nullptr, s_in_panel && s_panel_row == 0 && s_weekEdit < 0);
  make_choice(r, tr("타이머", "Timer"), s_schedTab == 0, 0);
  make_choice(r, tr("주간 예약", "Weekly"), s_schedTab == 1, 0);
}

void build_schedule_panel(lv_obj_t *parent) {
  if (s_schedTab == 1) {
    if (s_weekEdit < 0) build_schedule_tabs(parent);
    build_week_panel(parent);
    return;
  }
  build_schedule_tabs(parent);
  static const char *typeMain[4] = {"가동 예약", "정지 예약", "취침", "취소"};
  static const char *typeEn[4] = {"Start", "Stop", "Sleep", "Cancel"};
  const bool timed = s_data.resv_type <= 1;

  lv_obj_t *type_row = make_row(parent, LV_PCT(100), 64, 8);
  lv_obj_set_flex_grow(type_row, 0);
  apply_focus_frame(type_row, s_panel_row == 1);
  for (int i = 0; i < 4; i++) {
    make_mode_option(type_row, tr(typeMain[i], typeEn[i]), "", i == s_data.resv_type);
  }

  char info_buf[80];
  reservation_info(info_buf, sizeof(info_buf));
  if (!timed) {  // 취침 / 취소: a button below the pills - ▼ to it, OK applies
    const bool focus = s_panel_row == 2;
    lv_obj_t *info = make_card(parent, CARD_BG_ALT);
    lv_obj_set_size(info, LV_PCT(100), 44);
    lv_obj_set_flex_grow(info, 0);
    lv_obj_set_style_radius(info, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_flex_flow(info, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(info, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    apply_focus_frame(info, focus);
    make_label(info, info_buf, &ui_font_sm, focus ? TEXT_PRIMARY : TEXT_SECONDARY);
    return;
  }

  // Time stepper card: [-]  Start after 1:30  [+], with the clock time below.
  lv_obj_t *card = make_card(parent, CARD_BG);
  lv_obj_set_size(card, LV_PCT(100), 140);
  lv_obj_set_flex_grow(card, 0);
  lv_obj_set_style_pad_all(card, 10, 0);
  lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(card, 8, 0);
  apply_focus_frame(card, s_panel_row == 2);

  lv_obj_t *stepper = make_row(card, LV_PCT(100), 80, 0);
  lv_obj_set_flex_align(stepper, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_hor(stepper, 24, 0);
  make_step_key(stepper, "-", true);

  lv_obj_t *value = make_row(stepper, LV_SIZE_CONTENT, LV_SIZE_CONTENT, 10);
  lv_obj_set_flex_align(value, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
  char time_buf[16];
  snprintf(time_buf, sizeof(time_buf), "%d:%02d", s_data.resv_min / 60, s_data.resv_min % 60);
  const bool start = s_data.resv_type == 0;
  if (ui_lang::en()) {  // "Start after 0:10"
    make_label(value, "After", &ui_font_md, TEXT_SECONDARY);
    make_label(value, time_buf, &ui_font_xxl, TEXT_PRIMARY);
  } else {  // "0:10 후 가동"
    make_label(value, time_buf, &ui_font_xxl, TEXT_PRIMARY);
    make_label(value, start ? "후 가동" : "후 정지", &ui_font_md, TEXT_SECONDARY);
  }

  make_step_key(stepper, "+", true);

  lv_obj_t *info = make_card(card, CARD_BG_ALT);
  lv_obj_set_size(info, LV_PCT(100), 34);
  lv_obj_set_style_radius(info, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_flex_flow(info, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(info, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  make_label(info, info_buf, &ui_font_xs, TEXT_SECONDARY);

  build_ahu_status_strip(parent);
}

lv_obj_t *make_status_chip(lv_obj_t *parent, const char *text, uint32_t color);

// ---- 주간 예약 (weekly schedule) ----------------------------------------
// List: Up/Down picks an entry, OK opens its editor. Editor rows: 사용,
// 요일, 시, 분, 동작, 대상; Left/Right changes, OK saves, Back closes.

const char *const kDayKo[7] = {"월", "화", "수", "목", "금", "토", "일"};
const char *const kDayEn[7] = {"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};
constexpr int kWeekFields = 6;

void week_days_text(uint8_t days, char *buf, size_t n) {
  const int p = sched::presetIndex(days);
  static const char *pk[3] = {"매일", "평일", "주말"};
  static const char *pe[3] = {"Every day", "Weekdays", "Weekend"};
  if (p >= 0 && p < 3) {
    snprintf(buf, n, "%s", tr(pk[p], pe[p]));
    return;
  }
  buf[0] = 0;
  for (int i = 0; i < 7; i++) {
    if (!(days & (1u << i))) continue;
    if (buf[0]) strncat(buf, ui_lang::en() ? " " : "", n - strlen(buf) - 1);
    strncat(buf, tr(kDayKo[i], kDayEn[i]), n - strlen(buf) - 1);
  }
}

const char *week_target_text(uint8_t t) {
  switch (t) {
    case sched::TARGET_AC: return tr("에어컨", "A/C");
    case sched::TARGET_BOTH: return tr("환기+에어컨", "Vent+A/C");
    default: return tr("환기", "Vent");
  }
}

void build_week_list(lv_obj_t *parent) {
  for (int i = 0; i < sched::kEntries; i++) {
    const sched::Entry &e = weekly_scheduler::entry(i);
    lv_obj_t *card = make_card(parent, CARD_BG);
    lv_obj_set_size(card, LV_PCT(100), 50);
    lv_obj_set_flex_grow(card, 0);
    lv_obj_set_style_pad_hor(card, 14, 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(card, 14, 0);
    apply_focus_frame(card, s_panel_row == i + 1);
    char buf[48];
    snprintf(buf, sizeof(buf), "%d", i + 1);
    make_label(card, buf, &ui_font_md, TEXT_DIM);
    make_status_chip(card, e.enabled ? tr("사용", "On") : tr("안 함", "Off"), e.enabled ? ACCENT_CYAN : TEXT_DIM);
    const uint32_t col = e.enabled ? TEXT_PRIMARY : TEXT_DIM;
    ui_format::clock(buf, sizeof(buf), e.hour, e.minute);
    make_label(card, buf, &ui_font_md, col);
    week_days_text(e.days, buf, sizeof(buf));
    make_label(card, buf, &ui_font_xs, col);
    snprintf(buf, sizeof(buf), "%s %s", week_target_text(e.target), e.turnOn ? tr("켜기", "ON") : tr("끄기", "OFF"));
    make_label(card, buf, &ui_font_xs, col);
  }
  if (!sensors::hasRtc())
    make_label(parent, tr("* 시계(RTC)가 없어 예약이 동작하지 않습니다", "* No clock (RTC): the schedule cannot run"),
               &ui_font_xs, WARN);
}

void week_row(lv_obj_t *parent, int row, const char *title, const char *value) {
  const bool f = s_panel_row == row;
  lv_obj_t *r = make_choice_card(parent, 38, title, f);
  char buf[48];
  snprintf(buf, sizeof(buf), f ? "<   %s   >" : "%s", value);
  make_label(r, buf, &ui_font_sm, f ? PILL_TEXT : TEXT_PRIMARY);
}

void build_week_editor(lv_obj_t *parent) {
  const sched::Entry &e = s_weekWork;
  char title[40], buf[40];
  snprintf(title, sizeof(title), tr("주간 예약 %d", "Weekly schedule %d"), s_weekEdit + 1);
  make_label(parent, title, &ui_font_sm, TEXT_SECONDARY);
  week_row(parent, 0, tr("사용", "Use"), e.enabled ? tr("사용", "On") : tr("안 함", "Off"));
  week_days_text(e.days, buf, sizeof(buf));
  week_row(parent, 1, tr("요일", "Days"), buf);
  snprintf(buf, sizeof(buf), "%02d %s", ui_format::hour12(e.hour), ui_format::ampm(e.hour));
  week_row(parent, 2, tr("시", "Hour"), buf);
  snprintf(buf, sizeof(buf), "%02u", e.minute);
  week_row(parent, 3, tr("분", "Minute"), buf);
  week_row(parent, 4, tr("동작", "Action"), e.turnOn ? tr("켜기", "Turn ON") : tr("끄기", "Turn OFF"));
  week_row(parent, 5, tr("대상", "Target"), week_target_text(e.target));
}

void build_week_panel(lv_obj_t *parent) {
  if (s_weekEdit >= 0) build_week_editor(parent);
  else build_week_list(parent);
}

void week_adjust(int delta) {
  sched::Entry &e = s_weekWork;
  switch (s_panel_row) {
    case 0: e.enabled = !e.enabled; break;
    case 1: {
      int p = sched::presetIndex(e.days);
      p = p < 0 ? 0 : wrap(p + delta, sched::kDayPresets);
      e.days = sched::presetDays(p);
      break;
    }
    case 2: e.hour = (uint8_t)wrap(e.hour + delta, 24); break;
    case 3: e.minute = (uint8_t)(wrap(e.minute / 5 + delta, 12) * 5); break;
    case 4: e.turnOn = !e.turnOn; break;
    case 5:
      // AC targets only with the Samsung link (AC menu).
      e.target = s_acMenu ? (uint8_t)wrap(e.target + delta, 3) : (uint8_t)sched::TARGET_VENT;
      break;
  }
}

void week_open(int idx) {
  s_weekEdit = idx;
  s_weekWork = weekly_scheduler::entry(idx);
  if (!s_acMenu) s_weekWork.target = sched::TARGET_VENT;
  s_panel_row = 0;
}

void week_close(bool save) {
  const int idx = s_weekEdit;
  if (save) {
    if (s_weekWork.enabled && !s_weekWork.days) s_weekWork.days = sched::DAYS_ALL;
    weekly_scheduler::setEntry(idx, s_weekWork);
  }
  s_weekEdit = -1;
  s_panel_row = idx + 1;  // back on that entry in the list
}

// ---- Filter status section ----------------------------------------------

// Small outlined status chip (e.g. "정상"/Normal) - distinct from the
// solid glowing PILL used for selected options elsewhere.
lv_obj_t *make_status_chip(lv_obj_t *parent, const char *text, uint32_t color) {
  lv_obj_t *chip = make_plain(parent);
  lv_obj_set_size(chip, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_style_radius(chip, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_border_width(chip, 1, 0);
  lv_obj_set_style_border_color(chip, c(color), 0);
  lv_obj_set_style_pad_hor(chip, 10, 0);
  lv_obj_set_style_pad_ver(chip, 2, 0);
  make_label(chip, text, &ui_font_xs, color);
  return chip;
}

// Filter values: MAIN's D6 when it sends one, otherwise the RC's own
// running-time count (RC_FILTER_LOCAL_COUNT). OK sends the initial value
// (B5 Data2 = 5), which also resets the filter time to it.
void build_filter_tabs(lv_obj_t *parent);
void build_ac_filter_tab(lv_obj_t *parent);

void build_filter_panel(lv_obj_t *parent) {
  if (s_acMenu) {
    build_filter_tabs(parent);
    if (s_filterTab == 1) {
      build_ac_filter_tab(parent);
      return;
    }
  }
  const bool have = s_rc.hasFilterInfo();
  const int init = s_in_panel ? s_data.filter_init : s_rc.filterInit;
  const int remainH = s_rc.filterRemainHours();
  const int pct = have ? s_rc.filterRemainPct() : 0;
  const char *chipText = tr("정상", "Normal");
  uint32_t chipColor = ACCENT_CYAN;
  if (s_rc.filterReplaceDue()) {
    chipText = tr("교체", "Replace");
    chipColor = DANGER;
  } else if (s_rc.errCode & PLC::FILTER_CLEAN_ALARM) {
    chipText = tr("청소", "Clean");
    chipColor = WARN;
  }
  const char *hours = tr("시간", "h");

  const bool tabs = s_acMenu;  // tab row above: 40 px less for the rest
  const lv_coord_t ringSz = tabs ? 150 : 180;
  lv_obj_t *top_row = make_row(parent, LV_PCT(100), tabs ? 156 : 190, 20);
  lv_obj_set_flex_grow(top_row, 0);

  // Full-circle percentage ring (no gap, unlike the gauges elsewhere).
  lv_obj_t *gauge = make_plain(top_row);
  lv_obj_set_size(gauge, ringSz, ringSz);

  lv_obj_t *ring = lv_arc_create(gauge);
  lv_obj_remove_style_all(ring);
  lv_obj_set_size(ring, ringSz, ringSz);
  lv_obj_center(ring);
  lv_obj_clear_flag(ring, LV_OBJ_FLAG_CLICKABLE);
  lv_arc_set_bg_angles(ring, 0, 360);
  lv_arc_set_range(ring, 0, 100);
  lv_arc_set_value(ring, pct);
  lv_obj_remove_style(ring, NULL, LV_PART_KNOB);
  lv_obj_set_style_arc_width(ring, 14, LV_PART_MAIN);
  lv_obj_set_style_arc_color(ring, c(TRACK), LV_PART_MAIN);
  lv_obj_set_style_arc_rounded(ring, true, LV_PART_MAIN);
  lv_obj_set_style_arc_width(ring, 14, LV_PART_INDICATOR);
  lv_obj_set_style_arc_color(ring, c(BAR_FROM), LV_PART_INDICATOR);
  lv_obj_set_style_arc_rounded(ring, true, LV_PART_INDICATOR);

  char pct_buf[8];
  if (have) snprintf(pct_buf, sizeof(pct_buf), "%d%%", pct);
  else snprintf(pct_buf, sizeof(pct_buf), "--%%");
  lv_obj_t *pct_label = make_label(gauge, pct_buf, &ui_font_xxl, TEXT_PRIMARY);
  lv_obj_align(pct_label, LV_ALIGN_CENTER, 0, -16);
  lv_obj_t *chip = make_status_chip(gauge, chipText, chipColor);
  lv_obj_align(chip, LV_ALIGN_CENTER, 0, 24);

  // Usage stats, to the right of the ring.
  lv_obj_t *info = make_plain(top_row);
  lv_obj_set_size(info, LV_PCT(100), LV_PCT(100));
  lv_obj_set_flex_grow(info, 1);
  lv_obj_set_flex_flow(info, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(info, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
  lv_obj_set_style_pad_row(info, tabs ? 8 : 16, 0);

  lv_obj_t *usage = make_plain(info);
  lv_obj_set_size(usage, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(usage, LV_FLEX_FLOW_COLUMN);
  make_label(usage, tr("누적 사용:", "Used:"), &ui_font_md, TEXT_SECONDARY);
  char hours_buf[20];
  if (have) {
    snprintf(hours_buf, sizeof(hours_buf), "%d %s", s_rc.filterUsedHours(), hours);
  } else {
    snprintf(hours_buf, sizeof(hours_buf), "-- %s", hours);
  }
  make_label(usage, hours_buf, &ui_font_md, TEXT_PRIMARY);

  lv_obj_t *replace = make_plain(info);
  lv_obj_set_size(replace, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(replace, LV_FLEX_FLOW_COLUMN);
  make_label(replace, tr("잔여 시간:", "Remaining:"), &ui_font_md, TEXT_SECONDARY);
  lv_obj_t *dateRow = make_row(replace, LV_SIZE_CONTENT, LV_SIZE_CONTENT, 6);
  char remain_buf[20];
  if (have) snprintf(remain_buf, sizeof(remain_buf), "%d %s", remainH, hours);
  else snprintf(remain_buf, sizeof(remain_buf), "-- %s", hours);
  make_label(dateRow, remain_buf, &ui_font_md, TEXT_PRIMARY);

  lv_obj_t *note = make_label(parent,
                              tr("* 실내외 공기질 및 사용 환경에 따라\n차이가 있을 수 있습니다.",
                                 "* May vary with indoor/outdoor air quality\nand usage."),
                              &ui_font_xs, TEXT_DIM);
  lv_obj_set_size(note, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_flex_grow(note, 0);

  lv_obj_t *reset_btn = make_card(parent, CARD_BG_ALT);
  lv_obj_set_size(reset_btn, LV_PCT(100), 52);
  lv_obj_set_style_radius(reset_btn, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_flex_align(reset_btn, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  apply_focus_frame(reset_btn, !tabs || s_panel_row == 1);
  lv_obj_t *reset_row = make_row(reset_btn, LV_SIZE_CONTENT, LV_SIZE_CONTENT, 8);
  ui_icons::refresh(reset_row, 20, c(TEXT_PRIMARY));
  char reset_buf[48];
  if (ui_lang::en()) snprintf(reset_buf, sizeof(reset_buf), "Press OK to reset - (Default %d h)", init * 100);
  else snprintf(reset_buf, sizeof(reset_buf), "필터 초기화 - 초기값 %d 시간", init * 100);
  make_label(reset_row, reset_buf, &ui_font_sm, TEXT_PRIMARY);
}

// ---- Wi-Fi section ------------------------------------------------------

lv_obj_t *make_action_button(lv_obj_t *parent, lv_obj_t *(*icon_fn)(lv_obj_t *, lv_coord_t, lv_color_t),
                              const char *main_text, const char *sub_text) {
  lv_obj_t *btn = make_card(parent, CARD_BG);
  lv_obj_set_size(btn, LV_PCT(100), LV_PCT(100));
  lv_obj_set_flex_grow(btn, 1);
  lv_obj_set_style_pad_hor(btn, 14, 0);
  lv_obj_set_flex_flow(btn, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(btn, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(btn, 10, 0);

  icon_fn(btn, 26, c(TEXT_PRIMARY));

  lv_obj_t *text = make_plain(btn);
  lv_obj_set_flex_flow(text, LV_FLEX_FLOW_COLUMN);
  make_label(text, main_text, &ui_font_sm, TEXT_PRIMARY);
  if (sub_text[0]) make_label(text, sub_text, &ui_font_xs, TEXT_SECONDARY);
  return btn;
}

// Signal-strength icon: the first `bars` of 4 lit, the rest dim.
void make_signal(lv_obj_t *parent, lv_coord_t size, int bars, uint32_t color) {
  lv_obj_t *icon = ui_icons::wifi_bars(parent, size, c(color));
  for (int i = bars; i < 4; i++) {
    lv_obj_t *bar = lv_obj_get_child(icon, i);
    if (bar) lv_obj_set_style_bg_color(bar, c(TRACK), 0);
  }
}

// A label that wraps inside its parent's width.
lv_obj_t *make_wrap_label(lv_obj_t *parent, const char *text, const lv_font_t *font, uint32_t color) {
  lv_obj_t *l = make_label(parent, text, font, color);
  lv_obj_set_width(l, LV_PCT(100));
  lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
  return l;
}

// "'SSID' 연결 실패 - 비밀번호를 확인하세요" for the last failed new network.
void wifi_fail_text(char *buf, size_t n) {
  const char *ssid = s_wifi.failSsid;
  switch (s_wifi.fail) {
    case WIFI::FAIL_AUTH:
      snprintf(buf, n, tr("'%s' 연결 실패 - 비밀번호를 확인하세요", "'%s' failed - check the password"), ssid);
      break;
    case WIFI::FAIL_NO_AP:
      snprintf(buf, n, tr("'%s' 연결 실패 - 네트워크를 찾을 수 없음", "'%s' failed - network not found"), ssid);
      break;
    default:
      snprintf(buf, n, tr("'%s' 연결 실패", "'%s' failed to connect"), ssid);
      break;
  }
}

// Main view: live status + the three actions (QR setup, scan, forget).
void build_wifi_main(lv_obj_t *parent) {
  const bool connected = s_wifi.connected();
  lv_obj_t *card = make_card(parent, CARD_BG);
  lv_obj_set_size(card, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_flex_grow(card, 0);
  lv_obj_set_style_pad_all(card, 14, 0);
  lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(card, 6, 0);

  lv_obj_t *ssid_row = make_row(card, LV_PCT(100), LV_SIZE_CONTENT, 8);
  lv_obj_set_flex_align(ssid_row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  const bool named = s_wifi.ssid[0] && s_wifi.state != WIFI::OFF;
  make_label(ssid_row, named ? s_wifi.ssid : tr("네트워크 없음", "No network"), &ui_font_md, TEXT_PRIMARY);
  make_signal(ssid_row, 22, connected ? WIFI::bars(s_wifi.rssi) : 0, ACCENT_CYAN);

  switch (s_wifi.state) {
    case WIFI::CONNECTED:
      make_status_chip(card, tr("연결됨", "Connected"), ACCENT_CYAN);
      break;
    case WIFI::CONNECTING:
      make_status_chip(card, tr("연결 중...", "Connecting..."), WARN);
      break;
    case WIFI::FAILED:
      make_status_chip(card, tr("연결 실패", "Failed"), DANGER);
      break;
    default:
      make_status_chip(card, tr("미연결", "Not connected"), TEXT_DIM);
      break;
  }
  if (s_wifi.fail != WIFI::FAIL_NONE && s_wifi.failSsid[0]) {
    char fail[96];
    wifi_fail_text(fail, sizeof(fail));
    make_wrap_label(card, fail, &ui_font_xs, DANGER);
  }

  lv_obj_t *ip_row = make_row(card, LV_SIZE_CONTENT, LV_SIZE_CONTENT, 6);
  make_label(ip_row, "IP:", &ui_font_sm, TEXT_SECONDARY);
  make_label(ip_row, s_wifi.ip[0] ? s_wifi.ip : "-", &ui_font_sm, TEXT_PRIMARY);
#if AIM_WIFI_LOG
  // TEMP 로그 확인용 와이파이 (임시)
  make_wrap_label(card, tr("임시 로그  :8080/aimlog", "TEMP log  :8080/aimlog"), &ui_font_xs, TEXT_DIM);
#endif
  lv_obj_t *mac_row = make_row(card, LV_SIZE_CONTENT, LV_SIZE_CONTENT, 6);
  make_label(mac_row, "MAC:", &ui_font_sm, TEXT_SECONDARY);
  make_label(mac_row, s_wifi.mac[0] ? s_wifi.mac : "-", &ui_font_sm, TEXT_PRIMARY);

  lv_obj_t *actions_row = make_row(parent, LV_PCT(100), 72, 8);
  lv_obj_set_flex_grow(actions_row, 0);
  lv_obj_t *pair_btn = make_action_button(actions_row, ui_icons::phone, tr("스마트폰 간편 연결", "Phone / QR Setup"),
                                          "");
  lv_obj_t *scan_btn = make_action_button(actions_row, ui_icons::search, tr("주변 Wi-Fi 검색", "Scan Wi-Fi"),
                                          "");
  apply_focus_frame(pair_btn, s_panel_row == 0);
  apply_focus_frame(scan_btn, s_panel_row == 1);

  lv_obj_t *disconnect_btn = make_card(parent, CARD_BG_ALT);
  lv_obj_set_size(disconnect_btn, LV_PCT(100), 44);
  lv_obj_set_flex_grow(disconnect_btn, 0);
  lv_obj_set_style_radius(disconnect_btn, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_flex_align(disconnect_btn, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  apply_focus_frame(disconnect_btn, s_panel_row == 2);
  lv_obj_t *dc_row = make_row(disconnect_btn, LV_SIZE_CONTENT, LV_SIZE_CONTENT, 8);
  ui_icons::disconnect(dc_row, 18, c(TEXT_PRIMARY));
  make_label(dc_row, tr("네트워크 초기화", "Disconnect & forget"), &ui_font_sm, TEXT_PRIMARY);
}

// QR view: the phone scans the code, joins the setup AP and gets the
// portal page (WifiPortal) to pick the home network and type the password.
void build_wifi_qr(lv_obj_t *parent) {
  lv_obj_t *row = make_row(parent, LV_PCT(100), LV_PCT(100), 14);
  lv_obj_set_flex_grow(row, 1);
  lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

  // White quiet zone around the code so phone cameras lock on easily.
  lv_obj_t *qr_box = make_plain(row);
  lv_obj_set_size(qr_box, 196, 196);
  lv_obj_set_style_bg_color(qr_box, lv_color_white(), 0);
  lv_obj_set_style_bg_opa(qr_box, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(qr_box, 12, 0);
  char qr_text[96];
  snprintf(qr_text, sizeof(qr_text), "WIFI:T:WPA;S:%s;P:%s;;", s_wifi.apSsid, s_wifi.apPass);
  lv_obj_t *qr = lv_qrcode_create(qr_box, 172, lv_color_black(), lv_color_white());
  lv_qrcode_update(qr, qr_text, strlen(qr_text));
  lv_obj_center(qr);

  lv_obj_t *info = make_plain(row);
  lv_obj_set_size(info, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_flex_grow(info, 1);
  lv_obj_set_flex_flow(info, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(info, 8, 0);

  make_wrap_label(info, tr("스마트폰으로 연결", "Connect with your phone"), &ui_font_md, TEXT_PRIMARY);
  make_wrap_label(info, tr("1. 휴대폰 카메라로 QR 코드를 스캔하세요", "1. Scan the QR code with your phone camera"),
                  &ui_font_xs, TEXT_SECONDARY);
  make_wrap_label(info,
                  tr("2. 열린 페이지에서 Wi-Fi 를 선택하고 비밀번호를 입력하세요",
                     "2. Once the page opens, select your Wi-Fi network and enter the password"),
                  &ui_font_xs, TEXT_SECONDARY);
  make_wrap_label(info, tr("페이지가 안 열리면 브라우저에서 " WIFI_AP_IP " 접속",
                            "If the page doesn't open, open your browser and go to " WIFI_AP_IP),
                    &ui_font_xs, TEXT_DIM);

  char buf[64];
  snprintf(buf, sizeof(buf), "%s %s", tr("네트워크:", "Network:"), s_wifi.apSsid);
  make_label(info, buf, &ui_font_sm, TEXT_PRIMARY);
  snprintf(buf, sizeof(buf), "%s %s", tr("비밀번호:", "Password:"), s_wifi.apPass);
  make_label(info, buf, &ui_font_sm, TEXT_PRIMARY);

  char status[96];
  uint32_t color = TEXT_DIM;
  if (s_wifi.state == WIFI::CONNECTED && s_wifi.setup) {
    snprintf(status, sizeof(status), "%s %s", tr("연결됨:", "Connected:"), s_wifi.ssid);
    color = ACCENT_CYAN;
  } else if (s_wifi.state == WIFI::CONNECTING && s_wifi.ssid[0]) {
    snprintf(status, sizeof(status), "%s %s", tr("연결 중:", "Connecting:"), s_wifi.ssid);
    color = WARN;
  } else if (s_wifi.fail != WIFI::FAIL_NONE && s_wifi.failSsid[0]) {
    wifi_fail_text(status, sizeof(status));
    color = DANGER;
  } else if (!s_wifi.setup) {
    snprintf(status, sizeof(status), "%s", tr("준비 중...", "Starting..."));
  } else if (s_wifi.apClients > 0) {
    snprintf(status, sizeof(status), "%s", tr("휴대폰 연결됨", "Phone connected"));
    color = ACCENT_CYAN;
  } else {
    snprintf(status, sizeof(status), "%s", tr("휴대폰 연결 대기 중", "Waiting for the phone"));
  }
  make_wrap_label(info, status, &ui_font_sm, color);
}

// Scan view: nearby networks (strongest first) + a "rescan" row at the end.
constexpr int kScanVisible = 6;

void build_wifi_scan(lv_obj_t *parent) {
  const int n = s_wifi.apCount;
  if (s_wifiSel > n) s_wifiSel = n;

  lv_obj_t *head = make_row(parent, LV_PCT(100), LV_SIZE_CONTENT, 8);
  lv_obj_set_flex_align(head, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  make_label(head, tr("주변 Wi-Fi", "Nearby networks"), &ui_font_md, TEXT_SECONDARY);
  if (s_wifi.scanning) make_label(head, tr("검색 중...", "Scanning..."), &ui_font_xs, WARN);

  if (n == 0) {
    lv_obj_t *empty = make_card(parent, CARD_BG);
    lv_obj_set_size(empty, LV_PCT(100), 80);
    lv_obj_set_flex_grow(empty, 0);
    lv_obj_set_flex_align(empty, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    make_label(empty,
               s_wifi.scanning ? tr("검색 중...", "Scanning...")
                               : tr("네트워크를 찾지 못했습니다", "No networks found"),
               &ui_font_sm, TEXT_DIM);
  }

  // Window of kScanVisible rows that keeps the selection visible.
  const int total = n + 1;
  int first = s_wifiSel - (kScanVisible - 1);
  if (first < 0) first = 0;
  const int last = first + kScanVisible < total ? first + kScanVisible : total;
  for (int i = first; i < last; i++) {
    lv_obj_t *item = make_card(parent, CARD_BG);
    lv_obj_set_size(item, LV_PCT(100), 40);
    lv_obj_set_flex_grow(item, 0);
    lv_obj_set_style_pad_hor(item, 12, 0);
    lv_obj_set_flex_flow(item, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(item, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(item, 10, 0);
    apply_focus_frame(item, i == s_wifiSel);
    if (i < n) {
      const WIFI::ApInfo &ap = s_wifi.aps[i];
      make_signal(item, 18, WIFI::bars(ap.rssi), ACCENT_CYAN);
      lv_obj_t *name = make_label(item, ap.ssid, &ui_font_sm, TEXT_PRIMARY);
      lv_obj_set_flex_grow(name, 1);
      lv_label_set_long_mode(name, LV_LABEL_LONG_DOT);
      if (s_wifi.connected() && strcmp(ap.ssid, s_wifi.ssid) == 0) {
        make_label(item, tr("연결됨", "Connected"), &ui_font_xs, ACCENT_CYAN);
      }
      if (ap.secure) ui_icons::lock(item, 14, c(TEXT_SECONDARY));
    } else {
      ui_icons::refresh(item, 18, c(TEXT_SECONDARY));
      make_label(item, tr("다시 검색", "Rescan"), &ui_font_sm, TEXT_SECONDARY);
    }
  }
}

// Keyboard view: password entry with the arrow keys. Rows 0-3 are the
// character grid of the current page, row 4 the special keys.
const char *const kKbPages[3][4] = {
    {"1234567890", "qwertyuiop", "asdfghjkl", "zxcvbnm-_."},
    {"1234567890", "QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM-_."},
    {"!@#$%^&*()", "`~-_=+[]{}", "\\|;:'\",<>", "./?"},
};
constexpr int kKbRows = 5;
constexpr int kKbSpecial = 4; // page / space / delete / connect
constexpr size_t kKbMaxLen = 63;

int kb_row_len(int row) { return row < 4 ? (int)strlen(kKbPages[s_kbPage][row]) : kKbSpecial; }

lv_obj_t *make_key(lv_obj_t *parent, const char *text, const lv_font_t *font, bool selected, lv_coord_t w,
                   uint32_t text_color) {
  lv_obj_t *key = make_card(parent, CARD_BG);
  lv_obj_set_size(key, w, 34);
  lv_obj_set_style_radius(key, 8, 0);
  lv_obj_set_flex_align(key, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  if (selected) {
    lv_obj_set_style_bg_color(key, c(PILL_BG), 0);
    lv_obj_set_style_shadow_width(key, 12, 0);
    lv_obj_set_style_shadow_color(key, c(PILL_BG), 0);
    lv_obj_set_style_shadow_opa(key, LV_OPA_40, 0);
  }
  make_label(key, text, font, selected ? PILL_TEXT : text_color);
  return key;
}

void build_wifi_keyboard(lv_obj_t *parent) {
  char title[64];
  snprintf(title, sizeof(title), "'%s' %s", s_kbSsid, tr("비밀번호", "password"));
  lv_obj_t *t = make_label(parent, title, &ui_font_sm, TEXT_SECONDARY);
  lv_obj_set_width(t, LV_PCT(100));
  lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);

  lv_obj_t *field = make_card(parent, CARD_BG_ALT);
  lv_obj_set_size(field, LV_PCT(100), 40);
  lv_obj_set_flex_grow(field, 0);
  lv_obj_set_style_pad_hor(field, 12, 0);
  lv_obj_set_flex_flow(field, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(field, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  std::string shown = s_kbText + "_";
  lv_obj_t *text = make_label(field, shown.c_str(), &ui_font_md, TEXT_PRIMARY);
  lv_obj_set_flex_grow(text, 1);
  lv_label_set_long_mode(text, LV_LABEL_LONG_CLIP);
  if (!s_kbText.empty() && s_kbText.size() < 8) {
    make_label(field, tr("8자 이상", "min 8 chars"), &ui_font_xs, WARN);
  }

  lv_obj_t *grid = make_plain(parent);
  lv_obj_set_size(grid, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(grid, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(grid, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(grid, 5, 0);
  for (int r = 0; r < 4; r++) {
    lv_obj_t *row = make_row(grid, LV_SIZE_CONTENT, LV_SIZE_CONTENT, 5);
    const char *chars = kKbPages[s_kbPage][r];
    for (int i = 0; chars[i]; i++) {
      char ch[2] = {chars[i], 0};
      make_key(row, ch, &ui_font_sm, r == s_kbRow && i == s_kbCol, 44, TEXT_PRIMARY);
    }
  }
  static const char *kNextPage[3] = {"ABC", "#+=", "abc"};
  lv_obj_t *special = make_row(grid, LV_SIZE_CONTENT, LV_SIZE_CONTENT, 5);
  const bool onSpecial = s_kbRow == 4;
  make_key(special, kNextPage[s_kbPage], &ui_font_sm, onSpecial && s_kbCol == 0, 80, TEXT_SECONDARY);
  make_key(special, tr("공백", "Space"), &ui_font_sm, onSpecial && s_kbCol == 1, 140, TEXT_SECONDARY);
  make_key(special, LV_SYMBOL_BACKSPACE, &lv_font_montserrat_20, onSpecial && s_kbCol == 2, 80, TEXT_SECONDARY);
  make_key(special, tr("연결", "Connect"), &ui_font_sm, onSpecial && s_kbCol == 3, 140, ACCENT_CYAN);
}

void build_wifi_panel(lv_obj_t *parent) {
  switch (s_in_panel ? s_wifiView : WifiView::Main) {
    case WifiView::Qr:
      build_wifi_qr(parent);
      break;
    case WifiView::Scan:
      build_wifi_scan(parent);
      break;
    case WifiView::Keyboard:
      build_wifi_keyboard(parent);
      break;
    default:
      build_wifi_main(parent);
      break;
  }
}

// ---- Wi-Fi panel keys ----------------------------------------------------

enum class Key { Up, Down, Left, Right, Ok, Back };

bool wifi_panel_active() { return s_in_panel && s_mode == Mode::Outer && sel() == 2; }

void wifi_main_ok() {
  WifiController &wifi = WifiController::instance();
  if (s_panel_row == 0) {
    wifi.startSetup();
    s_wifiView = WifiView::Qr;
  } else if (s_panel_row == 1) {
    wifi.startScan();
    s_wifiSel = 0;
    s_wifiView = WifiView::Scan;
  } else {
    wifi.forget();
  }
}

void wifi_scan_ok() {
  if (s_wifiSel >= s_wifi.apCount) {
    WifiController::instance().startScan();
    return;
  }
  const WIFI::ApInfo &ap = s_wifi.aps[s_wifiSel];
  if (!ap.secure) {
    WifiController::instance().connect(ap.ssid, "");
    s_wifiView = WifiView::Main;
    return;
  }
  snprintf(s_kbSsid, sizeof(s_kbSsid), "%s", ap.ssid);
  s_kbText.clear();
  s_kbPage = 0;
  s_kbRow = 1;
  s_kbCol = 0;
  s_wifiView = WifiView::Keyboard;
}

void wifi_keyboard_ok() {
  if (s_kbRow < 4) {
    if (s_kbText.size() < kKbMaxLen) s_kbText += kKbPages[s_kbPage][s_kbRow][s_kbCol];
    return;
  }
  switch (s_kbCol) {
    case 0:
      s_kbPage = (s_kbPage + 1) % 3;
      break;
    case 1:
      if (s_kbText.size() < kKbMaxLen) s_kbText += ' ';
      break;
    case 2:
      if (!s_kbText.empty()) s_kbText.pop_back();
      break;
    default:
      // WPA needs 8+ characters; an empty password is an open network.
      if (s_kbText.empty() || s_kbText.size() >= 8) {
        WifiController::instance().connect(s_kbSsid, s_kbText);
        s_kbText.clear();
        s_wifiView = WifiView::Main;
      }
      break;
  }
}

// Handles a key in the Wi-Fi panel. Returns false if the generic panel
// handling should run instead (main view: row moves, Back leaves).
bool wifi_key(Key k) {
  if (!wifi_panel_active()) return false;
  switch (s_wifiView) {
    case WifiView::Main:
      if (k != Key::Ok) return false;
      wifi_main_ok();
      break;
    case WifiView::Qr:
      if (k == Key::Back) {
        WifiController::instance().stopSetup();
        s_wifiView = WifiView::Main;
      }
      break;
    case WifiView::Scan: {
      const int total = s_wifi.apCount + 1;
      if (k == Key::Up || k == Key::Left) s_wifiSel = wrap(s_wifiSel - 1, total);
      else if (k == Key::Down || k == Key::Right) s_wifiSel = wrap(s_wifiSel + 1, total);
      else if (k == Key::Ok) wifi_scan_ok();
      else s_wifiView = WifiView::Main;
      break;
    }
    case WifiView::Keyboard:
      if (k == Key::Up && s_kbRow > 0) s_kbRow--;
      else if (k == Key::Down && s_kbRow < kKbRows - 1) s_kbRow++;
      else if (k == Key::Left) s_kbCol = wrap(s_kbCol - 1, kb_row_len(s_kbRow));
      else if (k == Key::Right) s_kbCol = wrap(s_kbCol + 1, kb_row_len(s_kbRow));
      else if (k == Key::Ok) wifi_keyboard_ok();
      else if (k == Key::Back) s_wifiView = WifiView::Scan;
      if (s_kbCol >= kb_row_len(s_kbRow)) s_kbCol = kb_row_len(s_kbRow) - 1;
      break;
  }
  refresh_content();
  return true;
}

// ---- Clock (user sets RTC date + time) --------------------------------

int days_in_month(int y, int m) {
  static const int kDays[] = {0, 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) return 29;
  if (m < 1 || m > 12) return 31;
  return kDays[m];
}

// ---- Pressure-mode setup wizard -----------------------------------------

const char *count_unit(const RC::PressureRoom &r) {
  return r.countKind == RC::COUNT_TOILETS ? tr("개", "toilets") : tr("명", "people");
}

void wizard_apply() {
  RC::PressureSetup r = {};
  const uint8_t kind = s_wiz.kind;
  const bool pos = kind == RC::PRESS_POSITIVE;
  // Starts on the air path picked on the page (전열 / 바이패스).
  const bool bpPath = s_data.ahu_mode == RC::UI_BYPASS;
  const bool started =
      RcController::instance().applyPressureSetup(kind, (uint8_t)s_wiz.room, (uint8_t)s_wiz.count, bpPath, &r);
  if (kind == RC::PRESS_NEGATIVE && !s_rc.gasWarned) RcController::instance().markGasWarned();
  s_wiz.open = false;
  if (started) {
    s_data.ahu_mode = s_snap.ahu_mode = bpPath ? RC::UI_BYPASS : RC::UI_VENTILATION;
    s_data.vent_sub = s_snap.vent_sub = pos ? 1 : 2;
    snprintf(s_ahuResultBuf, sizeof(s_ahuResultBuf), "%s",
             pos ? tr("양압 모드 시작 - 설정 저장됨", "Positive mode on - setpoints saved")
                 : tr("음압 모드 시작 - 설정 저장됨", "Negative mode on - setpoints saved"));
  } else {
    snprintf(s_ahuResultBuf, sizeof(s_ahuResultBuf), "%s",
             tr("설정 저장됨 - 전원 Off/잠금이라 시작 안 함", "Saved - not started (power off or locked)"));
  }
  s_ahuResultMsg = s_ahuResultBuf;
  refresh_content();
}

// Wizard keys while it is open on the Airflow panel. Returns true if used.
bool wizard_key(Key k) {
  if (!(s_wiz.open && s_in_panel && s_mode == Mode::Outer && sel() == 0)) return false;
  int n = 0;
  const RC::PressureRoom *rooms = RC::pressureRooms(s_wiz.kind, n);
  const RC::PressureRoom &rt = rooms[s_wiz.room];
  int delta = 0;
  switch (k) {
    case Key::Left: delta = -1; break;
    case Key::Right: delta = 1; break;
    case Key::Up: delta = s_wiz.step == 1 ? 1 : 0; break;
    case Key::Down: delta = s_wiz.step == 1 ? -1 : 0; break;
    case Key::Ok:
      if (s_wiz.step < 2) s_wiz.step++;
      else {
        wizard_apply();
        return true;
      }
      break;
    case Key::Back:
      if (s_wiz.step > 0) s_wiz.step--;
      else s_wiz.open = false;  // closed, nothing changed on the unit
      break;
  }
  if (delta && s_wiz.step == 0) {
    s_wiz.room = wrap(s_wiz.room + delta, n);
    s_wiz.count = rooms[s_wiz.room].defCount;  // people <-> toilets: start from that room's default
  } else if (delta && s_wiz.step == 1) {
    s_wiz.count += delta;
    if (s_wiz.count < 1) s_wiz.count = 1;
    if (s_wiz.count > rt.maxCount) s_wiz.count = rt.maxCount;
  }
  refresh_content();
  return true;
}

void build_pressure_wizard(lv_obj_t *parent) {
  const uint8_t kind = s_wiz.kind;
  const bool pos = kind == RC::PRESS_POSITIVE;
  int n = 0;
  const RC::PressureRoom *rooms = RC::pressureRooms(kind, n);
  const RC::PressureRoom &rt = rooms[s_wiz.room];
  const char *modeName = pos ? tr("양압 모드", "Positive mode") : tr("음압 모드", "Negative mode");
  char buf[160];

  // Header: icon, "양압 모드 설정", step n/3
  lv_obj_t *head = make_row(parent, LV_PCT(100), 36, 10);
  lv_obj_set_flex_grow(head, 0);
  if (pos) ui_icons::pressure_out(head, 30, c(ACCENT_CYAN));
  else ui_icons::pressure_in(head, 30, c(ACCENT_CYAN));
  snprintf(buf, sizeof(buf), "%s %s", modeName, tr("설정", "setup"));
  lv_obj_t *title = make_label(head, buf, &ui_font_md, TEXT_PRIMARY);
  lv_obj_set_flex_grow(title, 1);
  snprintf(buf, sizeof(buf), "%d / 3", s_wiz.step + 1);
  make_label(head, buf, &ui_font_xs, TEXT_DIM);

  static const char *stepKo[3] = {"공간 종류를 고르세요", "", "결과를 확인하고 적용하세요"};
  static const char *stepEn[3] = {"Choose the room type", "", "Check the result, then apply"};
  if (s_wiz.step == 1) {
    snprintf(buf, sizeof(buf), "%s", rt.countKind == RC::COUNT_TOILETS ? tr("변기 수를 정하세요", "Set the number of toilets")
                                                                      : tr("인원 수를 정하세요", "Set the number of people"));
  } else {
    snprintf(buf, sizeof(buf), "%s", tr(stepKo[s_wiz.step], stepEn[s_wiz.step]));
  }
  lv_obj_t *hint = make_label(parent, buf, &ui_font_xs, TEXT_SECONDARY);
  lv_obj_set_flex_grow(hint, 0);

  lv_obj_t *card = make_card(parent, CARD_BG);
  lv_obj_set_width(card, LV_PCT(100));
  lv_obj_set_flex_grow(card, 1);
  lv_obj_set_style_pad_all(card, 12, 0);
  lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(card, 8, 0);
  apply_focus_frame(card, true);

  if (s_wiz.step == 0) {
    lv_obj_t *opts = make_row(card, LV_PCT(100), 64, 8);
    for (int i = 0; i < n; i++) make_mode_option(opts, tr(rooms[i].ko, rooms[i].en), "", i == s_wiz.room);
    snprintf(buf, sizeof(buf), "%s %u m³/h · %s %c%u%%",
             rt.countKind == RC::COUNT_TOILETS ? tr("변기 1개당", "Per toilet") : tr("1인당", "Per person"),
             (unsigned)rt.perUnit, modeName, pos ? '+' : '-', (unsigned)rt.offsetPct);
    make_label(card, buf, &ui_font_xs, TEXT_DIM);
  } else if (s_wiz.step == 1) {
    lv_obj_t *stepper = make_row(card, LV_PCT(100), 80, 0);
    lv_obj_set_flex_align(stepper, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_hor(stepper, 24, 0);
    make_step_key(stepper, "-", s_wiz.count > 1);
    lv_obj_t *value = make_row(stepper, LV_SIZE_CONTENT, LV_SIZE_CONTENT, 10);
    lv_obj_set_flex_align(value, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    snprintf(buf, sizeof(buf), "%d", s_wiz.count);
    make_label(value, buf, &ui_font_xxl, TEXT_PRIMARY);
    make_label(value, count_unit(rt), &ui_font_md, TEXT_SECONDARY);
    make_step_key(stepper, "+", s_wiz.count < rt.maxCount);
    make_label(card, tr(rt.ko, rt.en), &ui_font_xs, TEXT_DIM);
  } else {
    // Preview only - the unit changes when Apply is pressed.
    const RC::PressureSetup r = RC::pressureCompute(kind, (uint8_t)s_wiz.room, (uint8_t)s_wiz.count);
    snprintf(buf, sizeof(buf), "%s · %d%s", tr(rt.ko, rt.en), s_wiz.count, count_unit(rt));
    make_label(card, buf, &ui_font_xs, TEXT_DIM);
    snprintf(buf, sizeof(buf), "%s %u m³/h · %s %u m³/h", tr("급기", "Supply"), (unsigned)r.supply,
             tr("배기", "Exhaust"), (unsigned)r.exhaust);
    make_label(card, buf, &ui_font_md, TEXT_PRIMARY);
    snprintf(buf, sizeof(buf), "%s %c%u%%", modeName, pos ? '+' : '-', (unsigned)r.offsetPct);
    make_label(card, buf, &ui_font_sm, ACCENT_CYAN);
    if (!r.capped && (uint32_t)s_wiz.count * rt.perUnit < RC_PRESS_MIN_M3H) {
      snprintf(buf, sizeof(buf), tr("최소 풍량 %d m³/h 적용", "Minimum airflow %d m³/h applied"), RC_PRESS_MIN_M3H);
      make_label(card, buf, &ui_font_xs, TEXT_DIM);
    }
    // Warnings: one plain sentence each - what is happening and what to do.
    if (r.capped) {
      snprintf(buf, sizeof(buf),
               tr("필요 풍량 %u m³/h가 정격 %u m³/h보다 커서 %u m³/h로 제한되니, 더 큰 장치를 검토하세요.",
                  "Unit too small: it needs %u m³/h but is rated %u m³/h, so it runs at %u m³/h - consider a larger unit."),
               (unsigned)r.needed, (unsigned)RC_FAN_RATED_M3H, (unsigned)RC_FAN_RATED_M3H);
      lv_obj_t *w = make_wrap_label(card, buf, &ui_font_xs, WARN);
      lv_obj_set_style_text_align(w, LV_TEXT_ALIGN_CENTER, 0);
    }
    if (!pos && !s_rc.gasWarned) {
      lv_obj_t *w = make_wrap_label(card,
                                    tr("음압 모드는 가스기기의 배기가스를 실내로 끌어들일 수 있으니, 가스기기를 쓸 때는 창문을 조금 열어 두세요.",
                                       "Negative mode can pull fumes back from gas appliances, so open a window slightly while one is in use."),
                                    &ui_font_xs, WARN);
      lv_obj_set_style_text_align(w, LV_TEXT_ALIGN_CENTER, 0);
    }
    lv_obj_t *apply_row = make_row(card, 140, 40, 0);
    make_mode_option(apply_row, tr("적용", "Apply"), "", true);
  }
}

void clamp_clock_day() {
  const int maxd = days_in_month(s_data.clock_y, s_data.clock_mo);
  if (s_data.clock_d > maxd) s_data.clock_d = maxd;
  if (s_data.clock_d < 1) s_data.clock_d = 1;
}

void make_clock_field(lv_obj_t *parent, int row, const char *text) {
  const bool on = s_in_panel && s_panel_row == row;
  lv_obj_t *box = make_plain(parent);
  lv_obj_set_height(box, 80);
  lv_obj_set_flex_grow(box, 1);
  lv_obj_set_style_radius(box, 14, 0);
  lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(box, c(on ? PILL_BG : CARD_BG_ALT), 0);
  lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(box, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  apply_focus_frame(box, on);
  make_label(box, text, &ui_font_xxl, on ? PILL_TEXT : TEXT_PRIMARY);
}

void build_clock_panel(lv_obj_t *parent) {
  const int y = s_in_panel ? s_data.clock_y : (s_clockValid ? s_clockY : 2026);
  const int mo = s_in_panel ? s_data.clock_mo : (s_clockValid ? s_clockMo : 1);
  const int d = s_in_panel ? s_data.clock_d : (s_clockValid ? s_clockD : 1);
  const int h = s_in_panel ? s_data.clock_h : (s_clockValid ? s_clockH : 0);
  const int mi = s_in_panel ? s_data.clock_mi : (s_clockValid ? s_clockM : 0);

  char yb[8], mb[8], db[8], hb[8], mib[8];
  snprintf(yb, sizeof(yb), "%d", y);
  snprintf(mb, sizeof(mb), "%02d", mo);
  snprintf(db, sizeof(db), "%02d", d);
  snprintf(hb, sizeof(hb), "%02d", ui_format::hour12(h));
  snprintf(mib, sizeof(mib), "%02d", mi);

  lv_obj_t *date_card = make_card(parent, CARD_BG);
  lv_obj_set_size(date_card, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_flex_grow(date_card, 0);
  lv_obj_set_style_pad_all(date_card, 16, 0);
  lv_obj_set_flex_flow(date_card, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(date_card, 12, 0);
  make_label(date_card, tr("일자", "Date"), &ui_font_md, TEXT_SECONDARY);
  lv_obj_t *date_row = make_row(date_card, LV_PCT(100), 80, 8);
  make_clock_field(date_row, 0, yb);
  make_label(date_row, ".", &ui_font_xxl, TEXT_DIM);
  make_clock_field(date_row, 1, mb);
  make_label(date_row, ".", &ui_font_xxl, TEXT_DIM);
  make_clock_field(date_row, 2, db);

  lv_obj_t *time_card = make_card(parent, CARD_BG);
  lv_obj_set_size(time_card, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_flex_grow(time_card, 0);
  lv_obj_set_style_pad_all(time_card, 16, 0);
  lv_obj_set_flex_flow(time_card, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(time_card, 12, 0);
  make_label(time_card, tr("시간", "Time"), &ui_font_md, TEXT_SECONDARY);
  lv_obj_t *time_row = make_row(time_card, LV_PCT(100), 80, 8);
  make_clock_field(time_row, 3, hb);
  make_label(time_row, ":", &ui_font_xxl, TEXT_DIM);
  make_clock_field(time_row, 4, mib);
  make_label(time_row, h < 12 ? "AM" : "PM", &ui_font_md, TEXT_SECONDARY);

  make_label(parent, tr("* ▲▼ 변경  ◀▶ 이동  OK 저장", "* ▲▼ Change  ◀▶ Move  OK Save"),
             &ui_font_xs, TEXT_DIM);
}

// ---- Language section ---------------------------------------------------
// Left/Right picks 한국어 / English; OK saves it, and main.cpp rebuilds the
// screens in the new language (see take_language_changed()).

void build_language_panel(lv_obj_t *parent) {
  const int lang = s_in_panel ? s_data.lang : (int)ui_lang::get();

  lv_obj_t *card = make_card(parent, CARD_BG);
  lv_obj_set_size(card, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_flex_grow(card, 0);
  lv_obj_set_style_pad_all(card, 16, 0);
  lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(card, 12, 0);
  make_label(card, tr("화면 언어", "Display Language"), &ui_font_md, TEXT_SECONDARY);

  lv_obj_t *row = make_row(card, LV_PCT(100), 80, 10);
  apply_focus_frame(row, true);
  make_mode_option(row, "한국어", "", lang == (int)ui_lang::Lang::Ko);
  make_mode_option(row, "English", "", lang == (int)ui_lang::Lang::En);

  make_label(parent, tr("* OK = 저장 후 바로 적용", "* Applied when you press OK"), &ui_font_xs,
             TEXT_DIM);
}

// ---- Samsung AC (AIM-A19N): 냉난방 설정, AC filter tab, 삼성 연동 ---------
// Values come from AcController::snapshot(); main.cpp calls ac_changed()
// on AC events so these pages follow the AC.

const char *s_acMsg = nullptr;   // result line on the AC pages
uint32_t s_acMsgColor = TEXT_SECONDARY;

using ui_ac_text::kModeKo;
using ui_ac_text::kModeEn;
using ui_ac_text::kFanKo;
using ui_ac_text::kFanEn;

aim::AcState ac_snap() { return AcController::instance().snapshot(); }

void ac_msg(const char *m, uint32_t color) {
  s_acMsg = m;
  s_acMsgColor = color;
}

const char *ac_link_text(const aim::AcState &a) {
  switch (a.link) {
    case aim::Link::Ok: return a.everValid ? tr("연결됨", "Connected") : tr("에어컨 찾는 중...", "Searching...");
    case aim::Link::Searching: return tr("에어컨 찾는 중...", "Searching...");
    case aim::Link::AimLost: return tr("통신 끊김", "Link lost");
    case aim::Link::NoReply: return tr("응답 없음", "No reply");
    default: return tr("연동 꺼짐", "Link off");
  }
}

int ac_temp_min(int mode) {
  return mode == (int)aim::Mode::Heat ? AIM_TEMP_HEAT_MIN_X10 : AIM_TEMP_COOL_MIN_X10;
}

void fmt_x10(char *buf, size_t n, int x10) {
  char t[16];
  ui_ac_text::formatX10(t, sizeof(t), x10);
  snprintf(buf, n, "%s°C", t);
}

// One-line status card: link · room temp · error · last result.
void build_ac_status_line(lv_obj_t *parent, const aim::AcState &a) {
  lv_obj_t *card = make_card(parent, CARD_BG);
  lv_obj_set_size(card, LV_PCT(100), 36);
  lv_obj_set_flex_grow(card, 0);
  lv_obj_set_style_pad_hor(card, 16, 0);
  lv_obj_set_flex_flow(card, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(card, 12, 0);
  make_label(card, ac_link_text(a), &ui_font_xs, a.controllable() ? GOOD : WARN);
  if (a.dataShown()) {
    char t[24], buf[40];
    fmt_x10(t, sizeof(t), a.roomX10());
    snprintf(buf, sizeof(buf), "%s %s", tr("실내", "Room"), t);
    make_label(card, buf, &ui_font_xs, TEXT_SECONDARY);
    if (a.errorCode()) {
      snprintf(buf, sizeof(buf), "%s E%u", tr("에러", "Error"), a.errorCode());
      make_label(card, buf, &ui_font_xs, DANGER);
    }
  }
  if (s_acMsg) make_label(card, s_acMsg, &ui_font_xs, s_acMsgColor);
}

// 냉난방 설정 rows: power, mode, set temp, fan [, swing] [, purify].
enum AcRow { AC_POWER, AC_MODE, AC_TEMP, AC_FAN, AC_SWING, AC_PURIFY };

int ac_rows(AcRow out[6]) {
  int n = 0;
  out[n++] = AC_POWER;
  out[n++] = AC_MODE;
  out[n++] = AC_TEMP;
  out[n++] = AC_FAN;
  if (AcController::instance().swingSupported()) out[n++] = AC_SWING;
  if (AcController::instance().purifySupported()) out[n++] = AC_PURIFY;
  return n;
}

int ac_row_count() {
  AcRow r[6];
  return ac_rows(r);
}

AcRow ac_row(int idx) {
  AcRow r[6];
  const int n = ac_rows(r);
  return r[idx >= 0 && idx < n ? idx : 0];
}

void ac_seed() {
  const aim::AcState a = ac_snap();
  s_data.ac_power = a.power();
  s_data.ac_mode = (int)a.mode();
  s_data.ac_temp = a.setX10();
  if (s_data.ac_temp < ac_temp_min(s_data.ac_mode)) s_data.ac_temp = ac_temp_min(s_data.ac_mode);
  if (s_data.ac_temp > AIM_TEMP_MAX_X10) s_data.ac_temp = AIM_TEMP_MAX_X10;
  s_data.ac_fan = a.fan() < AIM_FAN_STEPS ? a.fan() : 0;
  if (s_data.ac_mode == (int)aim::Mode::Auto) s_data.ac_fan = 0;
  else if (s_data.ac_fan < 1) s_data.ac_fan = 1;
  s_data.ac_swing = a.swing();
  s_data.ac_purify = a.purify();
}

void build_ac_panel(lv_obj_t *parent) {
  const aim::AcState a = ac_snap();
  build_ac_status_line(parent, a);
  if (!a.dataShown()) {
    lv_obj_t *card = make_card(parent, CARD_BG);
    lv_obj_set_size(card, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_grow(card, 1);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(card, 8, 0);
    make_label(card, tr("에어컨 값을 아직 받지 못했습니다", "No A/C data yet"), &ui_font_sm, TEXT_SECONDARY);
    make_label(card, tr("기기 설정 > 삼성 연동에서 통신 확인", "Check Engineer Mode > Samsung A/C"), &ui_font_xs,
               TEXT_DIM);
    return;
  }
  // Outside the panel: what the AC has now.
  if (!s_in_panel) ac_seed();

  AcRow rows[6];
  const int n = ac_rows(rows);
  const lv_coord_t h = n > 4 ? 40 : 48;
  for (int i = 0; i < n; i++) {
    const bool f = s_panel_row == i;
    switch (rows[i]) {
      case AC_POWER: {
        lv_obj_t *r = make_choice_card(parent, h, tr("전원", "Power"), f);
        make_choice(r, tr("켜짐", "On"), s_data.ac_power, 0);
        make_choice(r, tr("꺼짐", "Off"), !s_data.ac_power, 0);
        break;
      }
      case AC_MODE: {
        lv_obj_t *r = make_choice_card(parent, h, tr("운전 모드", "Mode"), f);
        for (int m = 0; m < 5; m++) make_choice(r, tr(kModeKo[m], kModeEn[m]), m == s_data.ac_mode, 0);
        break;
      }
      case AC_TEMP: {
        lv_obj_t *r = make_choice_card(parent, h, tr("희망 온도", "Set temp"), f);
        char t[24], buf[40];
        if (s_data.ac_mode == (int)aim::Mode::Fan) {
          snprintf(buf, sizeof(buf), "%s", tr("송풍 모드: 온도 없음", "Fan mode: no set temp"));
        } else {
          fmt_x10(t, sizeof(t), s_data.ac_temp);
          snprintf(buf, sizeof(buf), (s_in_panel && f) ? "<   %s   >" : "%s", t);
        }
        make_label(r, buf, &ui_font_md, TEXT_PRIMARY);
        break;
      }
      case AC_FAN: {
        lv_obj_t *r = make_choice_card(parent, h, tr("바람세기", "Fan speed"), f);
        if (s_data.ac_mode == (int)aim::Mode::Auto) {
          make_choice(r, tr(kFanKo[0], kFanEn[0]), true, 0);
        } else {
          for (int k = 1; k < AIM_FAN_STEPS && k < 4; k++)
            make_choice(r, tr(kFanKo[k], kFanEn[k]), k == s_data.ac_fan, 0);
        }
        break;
      }
      case AC_SWING: {
        lv_obj_t *r = make_choice_card(parent, h, tr("스윙", "Swing"), f);
        make_choice(r, tr("켜짐", "On"), s_data.ac_swing, 0);
        make_choice(r, tr("꺼짐", "Off"), !s_data.ac_swing, 0);
        break;
      }
      case AC_PURIFY: {
        lv_obj_t *r = make_choice_card(parent, h, tr("청정", "Purify"), f);
        make_choice(r, tr("켜짐", "On"), s_data.ac_purify, 0);
        make_choice(r, tr("꺼짐", "Off"), !s_data.ac_purify, 0);
        break;
      }
    }
  }
  if (!s_in_panel)
    make_label(parent, tr("* OK = 변경, 저장하면 에어컨으로 전송", "* OK = Edit, saved values are sent to the A/C"),
               &ui_font_xs, TEXT_DIM);
}

void ac_adjust(int delta) {
  switch (ac_row(s_panel_row)) {
    case AC_POWER: s_data.ac_power = !s_data.ac_power; break;
    case AC_MODE:
      s_data.ac_mode = wrap(s_data.ac_mode + delta, 5);
      if (s_data.ac_temp < ac_temp_min(s_data.ac_mode)) s_data.ac_temp = ac_temp_min(s_data.ac_mode);
      if (s_data.ac_mode == (int)aim::Mode::Auto) s_data.ac_fan = 0;
      else if (s_data.ac_fan < 1 || s_data.ac_fan >= AIM_FAN_STEPS) s_data.ac_fan = 1;
      break;
    case AC_TEMP:
      if (s_data.ac_mode == (int)aim::Mode::Fan) break;
      s_data.ac_temp += delta * AIM_TEMP_STEP_X10;
      if (s_data.ac_temp < ac_temp_min(s_data.ac_mode)) s_data.ac_temp = ac_temp_min(s_data.ac_mode);
      if (s_data.ac_temp > AIM_TEMP_MAX_X10) s_data.ac_temp = AIM_TEMP_MAX_X10;
      break;
    case AC_FAN:
      if (s_data.ac_mode == (int)aim::Mode::Auto) s_data.ac_fan = 0;
      else s_data.ac_fan = wrap((s_data.ac_fan >= 1 ? s_data.ac_fan - 1 : 0) + delta, AIM_FAN_STEPS - 1) + 1;
      break;
    case AC_SWING: s_data.ac_swing = !s_data.ac_swing; break;
    case AC_PURIFY: s_data.ac_purify = !s_data.ac_purify; break;
  }
}

// OK: send what was changed (power first, mode before the set temp).
void ac_send() {
  AcController &c = AcController::instance();
  const SettingsData &o = s_snap;
  bool bad = false, any = false;
  auto chk = [&](aim::Result r) {
    any = true;
    if (r != aim::Result::Ok && r != aim::Result::Unchanged) bad = true;
  };
  if (s_data.ac_power != o.ac_power) chk(c.setPower(s_data.ac_power));
  if (s_data.ac_mode != o.ac_mode) chk(c.setMode((aim::Mode)s_data.ac_mode));
  if (s_data.ac_mode != (int)aim::Mode::Fan && (s_data.ac_temp != o.ac_temp || s_data.ac_mode != o.ac_mode))
    chk(c.setTempX10(s_data.ac_temp));
  if (s_data.ac_fan != o.ac_fan) chk(c.setFan((uint8_t)s_data.ac_fan));
  if (s_data.ac_swing != o.ac_swing) chk(c.setSwing(s_data.ac_swing));
  if (s_data.ac_purify != o.ac_purify) chk(c.setPurify(s_data.ac_purify));
  if (!any) ac_msg(nullptr, TEXT_SECONDARY);
  else if (bad) ac_msg(tr("일부 값 적용 안 됨 · 다시 시도해 주세요", "Some values not applied · try again"), WARN);
  else ac_msg(tr("에어컨으로 전송함", "Sent to the A/C"), GOOD);
}

// 필터 > 에어컨 tab.
void build_ac_filter_tab(lv_obj_t *parent) {
  const aim::AcState a = ac_snap();
  lv_obj_t *card = make_card(parent, CARD_BG);
  lv_obj_set_size(card, LV_PCT(100), LV_PCT(100));
  lv_obj_set_flex_grow(card, 1);
  lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(card, 12, 0);
  make_label(card, tr("에어컨 필터", "A/C filter"), &ui_font_md, TEXT_SECONDARY);
  if (!a.dataShown()) {
    make_label(card, ac_link_text(a), &ui_font_sm, WARN);
  } else if (a.filterAlarm()) {
    make_status_chip(card, tr("청소 필요", "Clean filter"), WARN);
    make_label(card, tr("필터를 청소한 뒤 알림을 해제하세요", "Clean the filter, then clear the alarm"), &ui_font_xs,
               TEXT_SECONDARY);
  } else {
    make_status_chip(card, tr("정상", "Normal"), ACCENT_CYAN);
  }
  if (s_acMsg) make_label(card, s_acMsg, &ui_font_xs, s_acMsgColor);

  lv_obj_t *btn = make_card(parent, CARD_BG_ALT);
  lv_obj_set_size(btn, LV_PCT(100), 52);
  lv_obj_set_flex_grow(btn, 0);
  lv_obj_set_style_radius(btn, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_flex_align(btn, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  apply_focus_frame(btn, s_panel_row == 1);
  lv_obj_t *row = make_row(btn, LV_SIZE_CONTENT, LV_SIZE_CONTENT, 8);
  ui_icons::refresh(row, 20, c(TEXT_PRIMARY));
  make_label(row, tr("필터 알림 해제", "Clear filter alarm"), &ui_font_sm, TEXT_PRIMARY);
}

// 필터 page tabs (AC menu only): Left/Right on the tab row switches.
void build_filter_tabs(lv_obj_t *parent) {
  lv_obj_t *r = make_choice_card(parent, 40, nullptr, s_panel_row == 0);
  make_choice(r, tr("환기", "Ventilation"), s_filterTab == 0, 0);
  make_choice(r, tr("에어컨", "A/C"), s_filterTab == 1, 0);
}

// ---- 기기 설정 > 삼성 연동 ----
// Fixed behaviour, nothing to set: link mode AUTO, the AIM address found by the
// scan, handheld remote always allowed (AcController). The page only shows the
// link state and the error history; its one row clears that history (OK).
constexpr int kAimRows = 1;
constexpr int kAimRowClear = 0;

void build_engineer_aim_panel(lv_obj_t *parent) {
  AcController &c = AcController::instance();
  const aim::AcState a = c.snapshot();

  lv_obj_t *info = make_card(parent, CARD_BG);
  lv_obj_set_size(info, LV_PCT(100), LV_PCT(100));
  lv_obj_set_flex_grow(info, 1);
  lv_obj_set_style_pad_all(info, 12, 0);
  lv_obj_set_flex_flow(info, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(info, 4, 0);
  char buf[64];
  snprintf(buf, sizeof(buf), "%s: %s", tr("상태", "Status"), ac_link_text(a));
  make_label(info, buf, &ui_font_xs, a.controllable() ? GOOD : WARN);
  if (a.dataShown()) {
    if (a.errorCode()) snprintf(buf, sizeof(buf), "%s: E%u", tr("에러", "Error"), a.errorCode());
    else snprintf(buf, sizeof(buf), "%s: %s", tr("에러", "Error"), tr("없음", "None"));
    make_label(info, buf, &ui_font_xs, a.errorCode() ? DANGER : TEXT_SECONDARY);
  }
  AcErrorRecord hist[4];
  const int nh = c.errorHistory(hist, 4);
  make_label(info, tr("에러 이력", "Error history"), &ui_font_sm, TEXT_SECONDARY);
  if (!nh) make_label(info, "  -", &ui_font_xs, TEXT_DIM);
  for (int i = 0; i < nh; i++) {
    if (hist[i].epoch) {
      const time_t t = (time_t)hist[i].epoch;
      struct tm tmv;
      localtime_r(&t, &tmv);
      char hm[12];
      ui_format::clock(hm, sizeof(hm), tmv.tm_hour, tmv.tm_min);
      snprintf(buf, sizeof(buf), "  E%u  %02d/%02d %s", hist[i].code, tmv.tm_mon + 1, tmv.tm_mday, hm);
    } else {
      snprintf(buf, sizeof(buf), "  E%u", hist[i].code);
    }
    make_label(info, buf, &ui_font_xs, TEXT_SECONDARY);
  }

  // the one row: clear the history (OK)
  lv_obj_t *clr = make_card(info, CARD_BG_ALT);
  lv_obj_set_size(clr, LV_PCT(100), 38);
  lv_obj_set_style_pad_hor(clr, 12, 0);
  lv_obj_set_flex_flow(clr, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(clr, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  apply_focus_frame(clr, s_in_panel && s_panel_row == kAimRowClear);
  make_label(clr, tr("에러 이력 삭제", "Clear error history"), &ui_font_xs, TEXT_PRIMARY);
  if (s_acMsg) make_label(info, s_acMsg, &ui_font_xs, s_acMsgColor);
}

// ---- Placeholder sections (not yet designed) --------------------------

// ---- Engineer Mode (nested sub-area) -----------------------------------

void make_pin_boxes(lv_obj_t *parent, const int digits[4], int pos, bool reveal) {
  lv_obj_t *row = make_row(parent, LV_PCT(80), 80, 10);
  lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  for (int i = 0; i < 4; i++) {
    const bool on = reveal && pos == i;
    lv_obj_t *box = make_plain(row);
    lv_obj_set_size(box, 56, 72);
    lv_obj_set_style_radius(box, 12, 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(box, c(on ? PILL_BG : CARD_BG_ALT), 0);
    lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(box, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    apply_focus_frame(box, on);
    char d[2] = {reveal ? (char)('0' + digits[i]) : '*', 0};
    make_label(box, d, &ui_font_xxl, on ? PILL_TEXT : TEXT_PRIMARY);
  }
}

// Shown in the OUTER content panel when "기기 설정" is highlighted but not
// yet entered - OK drills into its own nested sidebar (see enter_engineer).
void build_engineer_portal_panel(lv_obj_t *parent) {
  lv_obj_t *card = make_card(parent, CARD_BG);
  lv_obj_set_size(card, LV_PCT(100), LV_PCT(100));
  lv_obj_set_flex_grow(card, 1);
  lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(card, 12, 0);

  ui_icons::lock(card, 28, c(TEXT_SECONDARY));
  make_label(card, tr("기기 설정", "Engineer Mode"), &ui_font_md, TEXT_PRIMARY);

  if (!s_pinOpen) {
    make_label(card, tr("OK = 4자리 PIN", "OK = 4-digit PIN"), &ui_font_xs, TEXT_DIM);
    return;
  }

  make_label(card, "PIN", &ui_font_md, TEXT_SECONDARY);
  make_pin_boxes(card, s_pinDigit, s_pinPos, true);
  if (s_pinWrong) make_label(card, tr("PIN 실패", "Wrong PIN"), &ui_font_sm, DANGER);
  else make_label(card, tr("* ▲▼ 변경  ◀▶ 이동  OK 확인", "* ▲▼ Change  ◀▶ Move  OK Confirm"),
                  &ui_font_xs, TEXT_DIM);
}

void build_engineer_pin_panel(lv_obj_t *parent) {
  lv_obj_t *card = make_card(parent, CARD_BG);
  lv_obj_set_size(card, LV_PCT(100), LV_PCT(100));
  lv_obj_set_flex_grow(card, 1);
  lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(card, 12, 0);

  ui_icons::lock(card, 28, c(TEXT_SECONDARY));
  make_label(card, tr("PIN 변경", "Change PIN"), &ui_font_md, TEXT_PRIMARY);

  int digits[4] = {};
  digits_from_pin(s_in_panel ? s_data.pin : s_savedPin, digits);
  make_pin_boxes(card, digits, s_panel_row, s_in_panel);

  if (s_in_panel) {
    make_label(card, tr("* ▲▼ 변경  ◀▶ 이동  OK 저장", "* ▲▼ Change  ◀▶ Move  OK Save"),
               &ui_font_xs, TEXT_DIM);
  } else {
    make_label(card, tr("OK = PIN 변경", "OK = Change PIN"), &ui_font_xs, TEXT_DIM);
  }
}

// ---- 기기 설정 > 기능 설정 ----
// Rows: 바이패스, 청정 (있음 / 없음). OK saves. A missing mode is dim and
// cannot be picked on 환기 설정 or the AC screen; 자동 ventilates instead of
// cleaning.
void build_engineer_caps_panel(lv_obj_t *parent) {
  static const char *rowKo[2] = {"바이패스", "청정"};
  static const char *rowEn[2] = {"Bypass", "Clean"};
  const int val[2] = {s_data.cap_bypass, s_data.cap_clean};
  for (int r = 0; r < 2; r++) {
    lv_obj_t *card = make_choice_card(parent, 52, tr(rowKo[r], rowEn[r]), s_in_panel && s_panel_row == r);
    make_choice(card, tr("있음", "Yes"), val[r] != 0, 0);
    make_choice(card, tr("없음", "No"), val[r] == 0, 0);
  }
  lv_obj_t *note = make_card(parent, CARD_BG);
  lv_obj_set_size(note, LV_PCT(100), LV_PCT(100));
  lv_obj_set_flex_grow(note, 1);
  lv_obj_set_style_pad_all(note, 14, 0);
  lv_obj_set_flex_flow(note, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(note, 6, 0);
  make_label(note, tr("이 기기에 없는 모드를 없음으로 설정하세요.", "Disable unsupported modes.(set to No)"),
             &ui_font_xs, TEXT_SECONDARY);
  make_label(note, tr("없는 모드는 흐리게 표시되고 선택할 수 없습니다.", "Disabled modes are dimmed and unselectable."),
             &ui_font_xs, TEXT_SECONDARY);
  make_label(note, tr("청정이 없으면 자동 모드는 청정 대신 전열로 동작합니다.",
                      "If Clean is set to No, Auto mode will run ventilation only (not cleaning)."),
             &ui_font_xs, TEXT_SECONDARY);
}

// Saves 기능 설정. A running mode the unit no longer has goes to 전열.
void caps_save() {
  rc_caps::set(s_data.cap_bypass != 0, s_data.cap_clean != 0);
  if (!rc_caps::modeAllowed(s_rc.uiMode()) && s_rc.isRunning())
    RcController::instance().setModeState("ventilation");
}

void build_engineer_id_panel(lv_obj_t *parent) {
  lv_obj_t *current = make_card(parent, CARD_BG);
  lv_obj_set_size(current, LV_PCT(100), 110);
  lv_obj_set_flex_grow(current, 0);
  lv_obj_set_flex_flow(current, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(current, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(current, 4, 0);
  char current_buf[40];
  const char *cur = tr("현재 ID", "Current ID");
  if (s_rc.deviceId == 0) {
    snprintf(current_buf, sizeof(current_buf), "%s : 00 (%s)", cur, tr("기본값", "Default"));
  } else {
    snprintf(current_buf, sizeof(current_buf), "%s : %d (0x%02X)", cur, s_rc.deviceId, s_rc.deviceId);
  }
  make_label(current, current_buf, &ui_font_xxl, TEXT_PRIMARY);

  lv_obj_t *stepper = make_card(parent, CARD_BG);
  lv_obj_set_size(stepper, LV_PCT(100), 110);
  lv_obj_set_flex_grow(stepper, 1);
  lv_obj_set_flex_flow(stepper, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(stepper, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(stepper, 6, 0);
  apply_focus_frame(stepper, true);

  lv_obj_t *row = make_row(stepper, LV_SIZE_CONTENT, LV_SIZE_CONTENT, 16);
  lv_obj_t *minus = make_card(row, CARD_BG_ALT);
  lv_obj_set_size(minus, 40, 40);
  lv_obj_set_flex_align(minus, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  make_label(minus, "-", &ui_font_md, TEXT_PRIMARY);

  lv_obj_t *idRow = make_row(row, LV_SIZE_CONTENT, LV_SIZE_CONTENT, 6);
  make_label(idRow, "ID", &ui_font_md, TEXT_SECONDARY);
  char id_buf[12];
  snprintf(id_buf, sizeof(id_buf), "[ %d ]", s_data.eng_id);
  make_label(idRow, id_buf, &ui_font_md, TEXT_PRIMARY);

  lv_obj_t *plus = make_card(row, CARD_BG_ALT);
  lv_obj_set_size(plus, 40, 40);
  lv_obj_set_flex_align(plus, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  make_label(plus, "+", &ui_font_md, TEXT_PRIMARY);

  make_label(stepper, tr("(설정 범위: 1 ~ 99, OK = 저장)", "(Range: 1 ~ 99, OK = Save)"), &ui_font_xs, TEXT_DIM);

  make_label(parent, "* PLC B5 ID byte = same number (98 -> 0x62). Must match MAIN.", &ui_font_xs, TEXT_DIM);
  make_label(parent, tr("* PC (RS-485) 도 같은 ID 사용 - PC 는 1~32 만 지원", "* PC (RS-485) uses the same ID - PC supports 1~32 only"),
             &ui_font_xs, s_data.eng_id > RS485_ID_DOC_MAX && s_in_panel ? WARN : TEXT_DIM);
}


// One "[ 강 : 4.8 V ]"-style option: selected gets a cyan glow border and
// a leading dot, unselected is a plain outlined box.
lv_obj_t *make_voltage_option(lv_obj_t *parent, const char *text, bool selected) {
  lv_obj_t *box = make_card(parent, CARD_BG_ALT);
  lv_obj_set_size(box, LV_PCT(100), 44);
  lv_obj_set_flex_grow(box, 1);
  lv_obj_set_style_border_color(box, c(selected ? ACCENT_CYAN : BORDER), 0);
  lv_obj_set_style_border_width(box, selected ? 2 : 1, 0);
  if (selected) {
    lv_obj_set_style_shadow_width(box, 12, 0);
    lv_obj_set_style_shadow_color(box, c(ACCENT_CYAN), 0);
    lv_obj_set_style_shadow_opa(box, LV_OPA_40, 0);
  }
  lv_obj_set_flex_align(box, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

  lv_obj_t *row = make_row(box, LV_SIZE_CONTENT, LV_SIZE_CONTENT, 4);
  if (selected) {
    lv_obj_t *dot = lv_obj_create(row);
    lv_obj_remove_style_all(dot);
    lv_obj_set_size(dot, 7, 7);
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(dot, c(ACCENT_CYAN), 0);
  }
  make_label(row, text, &ui_font_sm, selected ? ACCENT_CYAN : TEXT_PRIMARY);
  return box;
}

// VSP buffer in old RC order (see SettingsData::vsp).
void vsp_from_state(int out[12]) {
  const uint8_t v[12] = {s_rc.vspExhaustL,   s_rc.vspExhaustM,   s_rc.vspExhaustH,
                         s_rc.vspSupplyL,    s_rc.vspSupplyM,    s_rc.vspSupplyH,
                         s_rc.vspBpExhaustL, s_rc.vspBpExhaustM, s_rc.vspBpExhaustH,
                         s_rc.vspBpSupplyL,  s_rc.vspBpSupplyM,  s_rc.vspBpSupplyH};
  for (int i = 0; i < 12; i++) out[i] = v[i];
}

// Volts string for the controller ("2.45").
std::string vsp_volts(int units) {
  char b[24];
  const int cv = units * 5;
  snprintf(b, sizeof(b), "%d.%02d", cv / 100, cv % 100);
  return b;
}

// VSP setting (old RC SHR-L2 3.1), all 12 values in one table:
//              약      중      강
//   전열 배기    ...
//   전열 급기    ...
//   바이패스 배기 / 바이패스 급기
// Rows are in old RC order, so Left/Right reads the table left to right, top
// to bottom. Up/Down changes the selected value by 0.05 V, OK saves, Back cancels.
void build_engineer_vsp_panel(lv_obj_t *parent) {
  int v[12];
  if (s_in_panel) {
    for (int i = 0; i < 12; i++) v[i] = s_data.vsp[i];
  } else {
    vsp_from_state(v);
  }
  const int slot = s_in_panel ? s_data.vsp_slot : -1;

  lv_obj_t *card = make_card(parent, CARD_BG);
  lv_obj_set_size(card, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_flex_grow(card, 0);
  lv_obj_set_style_pad_all(card, 12, 0);
  lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(card, 6, 0);
  apply_focus_frame(card, s_in_panel);

  constexpr lv_coord_t kNameW = 120;
  lv_obj_t *head = make_row(card, LV_PCT(100), 22, 8);
  lv_obj_t *corner = make_label(head, "", &ui_font_xs, TEXT_DIM);
  lv_obj_set_width(corner, kNameW);
  const char *lvl[3] = {tr("약", "Low"), tr("중", "Mid"), tr("강", "High")};
  for (int i = 0; i < 3; i++) {
    lv_obj_t *l = make_label(head, lvl[i], &ui_font_sm, TEXT_SECONDARY);
    lv_obj_set_flex_grow(l, 1);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
  }

  // row r = group r of SettingsData::vsp (old RC order)
  const char *name[4] = {tr("전열 배기", "Vent exhaust"), tr("전열 급기", "Vent supply"),
                         tr("바이패스 배기", "BP exhaust"), tr("바이패스 급기", "BP supply")};
  for (int r = 0; r < 4; r++) {
    lv_obj_t *row = make_row(card, LV_PCT(100), 38, 8);
    lv_obj_t *n = make_label(row, name[r], &ui_font_sm, TEXT_PRIMARY);
    lv_obj_set_width(n, kNameW);
    for (int k = 0; k < 3; k++) {  // 약, 중, 강
      const int idx = r * 3 + k;
      char buf[16];
      ui_format::vsp(buf, sizeof(buf), v[idx]);
      lv_obj_t *box = make_voltage_option(row, buf, idx == slot);
      lv_obj_set_height(box, 38);
      if (!RC::vspInLevel(k, v[idx]))  // outside 약 / 중 / 강 range (e.g. 약 below 2.15 V: fan does not turn)
        lv_obj_set_style_text_color(lv_obj_get_child(lv_obj_get_child(box, 0), -1), c(WARN), 0);
    }
  }

  if (s_in_panel) {
    make_label(parent, tr("* ◀▶ 이동  ▲▼ 변경 (0.05 V)  OK 저장", "* ◀▶ Move  ▲▼ Change (0.05 V)  OK Save"),
               &ui_font_xs, TEXT_DIM);
  }
  make_label(parent, tr("* 범위: 약 2.15~3.20 V · 중 3.25~4.30 V · 강 4.35~5.45 V",
                        "* Range: Low 2.15~3.20 V · Mid 3.25~4.30 V · High 4.35~5.45 V"),
             &ui_font_xs, TEXT_DIM);
}

void restyle_eng_menu_item(int idx) {
  bool selected = (idx == s_engSelected);
  lv_obj_set_style_border_color(s_engMenuCards[idx], c(selected ? ACCENT_CYAN : 0xFFFFFF), 0);
  lv_obj_set_style_border_width(s_engMenuCards[idx], selected ? 2 : 1, 0);
  lv_obj_set_style_bg_opa(s_engMenuCards[idx], selected ? (lv_opa_t)LV_OPA_COVER : GLASS_OPA, 0);
  lv_obj_set_style_shadow_width(s_engMenuCards[idx], selected ? 12 : 0, 0);
  lv_obj_set_style_shadow_color(s_engMenuCards[idx], c(PILL_GLOW), 0);
  lv_obj_set_style_shadow_opa(s_engMenuCards[idx], LV_OPA_60, 0);
  lv_obj_set_style_text_color(s_engMenuTitles[idx], c(selected ? ACCENT_CYAN : TEXT_PRIMARY), 0);
  if (s_engMenuSubtitles[idx]) {
    lv_obj_set_style_text_color(s_engMenuSubtitles[idx], c(selected ? ACCENT_CYAN : TEXT_SECONDARY), 0);
  }
}

lv_obj_t *build_eng_menu_item(lv_obj_t *parent, int idx) {
  lv_obj_t *card = make_card(parent, CARD_BG);
  lv_obj_set_size(card, LV_PCT(100), LV_PCT(100));
  lv_obj_set_flex_grow(card, 1);
  lv_obj_set_style_pad_all(card, 14, 0);
  lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER);
  s_engMenuCards[idx] = card;

  s_engMenuTitles[idx] = make_label(card, eng_menu_title(idx), &ui_font_sm, TEXT_PRIMARY);
  s_engMenuSubtitles[idx] = nullptr;

  restyle_eng_menu_item(idx);
  return card;
}

void build_engineer_content_for(int idx) {
  if (!s_in_panel) seed_live();  // preview = what is saved / runs now
  lv_obj_clean(s_contentPanel);
  switch (idx) {
    case 0:
      build_engineer_id_panel(s_contentPanel);
      set_footer();
      break;
    case 1:
      build_engineer_vsp_panel(s_contentPanel);
      set_footer();
      break;
    case 2:
      build_engineer_pin_panel(s_contentPanel);
      set_footer();
      break;
    case 3:
      build_engineer_aim_panel(s_contentPanel);
      set_footer();
      break;
    case 4:
      build_engineer_caps_panel(s_contentPanel);
      set_footer();
      break;
    default:
      break;
  }
}

void build_content_for(int idx) {
  if (!s_in_panel) seed_live();  // preview = what runs now, not the last edit
  lv_obj_clean(s_contentPanel);
  switch (idx) {
    case 0:
      build_airflow_panel(s_contentPanel);
      set_footer();
      break;
    case 1:
      build_schedule_panel(s_contentPanel);
      set_footer();
      break;
    case 2:
      build_wifi_panel(s_contentPanel);
      set_footer();
      break;
    case 3:
      build_filter_panel(s_contentPanel);
      set_footer();
      break;
    case 4:
      build_clock_panel(s_contentPanel);
      set_footer();
      break;
    case 5:
      build_language_panel(s_contentPanel);
      set_footer();
      break;
    case 6:
      build_engineer_portal_panel(s_contentPanel);
      set_footer();
      break;
    case SEC_AC:
      build_ac_panel(s_contentPanel);
      set_footer();
      break;
    default:
      break;
  }
}

void restyle_menu_item(int idx) {
  bool selected = (idx == s_selected);
  const MenuItem &item = kMenu[order()[idx]];

  uint32_t titleColor = selected ? ACCENT_CYAN : (item.enabled ? TEXT_PRIMARY : TEXT_DIM);
  uint32_t subColor = selected ? ACCENT_CYAN : (item.enabled ? TEXT_SECONDARY : TEXT_DIM);

  // Picked item = solid white with the cyan glow (dashboard C lit button);
  // the others are frosted glass.
  lv_obj_set_style_border_color(s_menuCards[idx], c(selected ? ACCENT_CYAN : 0xFFFFFF), 0);
  lv_obj_set_style_border_width(s_menuCards[idx], selected ? 2 : 1, 0);
  lv_obj_set_style_bg_color(s_menuCards[idx], c(CARD_BG), 0);
  lv_obj_set_style_bg_opa(s_menuCards[idx], selected ? (lv_opa_t)LV_OPA_COVER : GLASS_OPA, 0);
  lv_obj_set_style_shadow_width(s_menuCards[idx], selected ? 12 : 0, 0);
  lv_obj_set_style_shadow_color(s_menuCards[idx], c(PILL_GLOW), 0);
  lv_obj_set_style_shadow_opa(s_menuCards[idx], LV_OPA_60, 0);

  lv_obj_set_style_text_color(s_menuTitles[idx], c(titleColor), 0);
  if (s_menuSubtitles[idx]) lv_obj_set_style_text_color(s_menuSubtitles[idx], c(subColor), 0);
}

lv_obj_t *build_menu_item(lv_obj_t *parent, int idx) {
  const MenuItem &item = kMenu[order()[idx]];

  lv_obj_t *card = make_card(parent, CARD_BG);
  lv_obj_set_size(card, LV_PCT(100), LV_PCT(100));
  lv_obj_set_flex_grow(card, 1);
  // 7 items share the sidebar height, so keep the vertical padding small.
  lv_obj_set_style_pad_hor(card, 14, 0);
  lv_obj_set_style_pad_ver(card, 2, 0);
  lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER);
  s_menuCards[idx] = card;

  lv_obj_t *titleRow = make_row(card, LV_SIZE_CONTENT, LV_SIZE_CONTENT, 6);
  s_menuTitles[idx] = make_label(titleRow, menu_title(order()[idx]), &ui_font_sm, TEXT_PRIMARY);
  if (item.locked) ui_icons::lock(titleRow, 16, c(TEXT_SECONDARY));
  s_menuSubtitles[idx] = nullptr;

  restyle_menu_item(idx);
  return card;
}

void build_sidebar_outer(lv_obj_t *parent) {
  lv_obj_set_flex_flow(parent, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(parent, 6, 0);
  for (int i = 0; i < s_slots; i++) build_menu_item(parent, i);
}

void build_sidebar_engineer(lv_obj_t *parent) {
  lv_obj_set_flex_flow(parent, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(parent, 10, 0);
  for (int i = 0; i < kEngMenuCount; i++) build_eng_menu_item(parent, i);
}

// Reflects the current mode/selection into the breadcrumb bar: which
// root label shows ("설정" vs "기기설정"), the trailing section name, and
// the lock/Wi-Fi icons (Engineer Mode shows a lock, not the Wi-Fi glyph).
void update_breadcrumb() {
  bool eng = (s_mode == Mode::Engineer);
  if (s_breadcrumbRoot) {
    lv_label_set_text(s_breadcrumbRoot, eng ? tr("기기설정", "ENGINEER MODE")
                                            : tr("설정", "SETTINGS"));
  }
  if (s_breadcrumbSection) {
    lv_label_set_text(s_breadcrumbSection, eng ? eng_menu_title(s_engSelected) : menu_title(sel()));
  }
  if (s_breadcrumbLock) {
    if (eng) lv_obj_clear_flag(s_breadcrumbLock, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_breadcrumbLock, LV_OBJ_FLAG_HIDDEN);
  }
  if (s_breadcrumbWifi) {
    if (eng) lv_obj_add_flag(s_breadcrumbWifi, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_clear_flag(s_breadcrumbWifi, LV_OBJ_FLAG_HIDDEN);
  }
}

void build_breadcrumb(lv_obj_t *parent) {
  lv_obj_t *bar = make_plain(parent);
  lv_obj_set_size(bar, LV_PCT(100), 52);
  glass(bar, 14);
  lv_obj_set_style_pad_hor(bar, 18, 0);
  lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

  lv_obj_t *left = make_row(bar, LV_SIZE_CONTENT, LV_PCT(100), 8);
  make_label(left, LV_SYMBOL_LEFT, &lv_font_montserrat_20, TEXT_SECONDARY);
  s_breadcrumbRoot = make_label(left, tr("설정", "SETTINGS"), &ui_font_md, TEXT_PRIMARY);
  make_label(left, LV_SYMBOL_RIGHT, &lv_font_montserrat_20, TEXT_DIM);
  s_breadcrumbSection = make_label(left, menu_title(sel()), &ui_font_sm, TEXT_SECONDARY);

  lv_obj_t *right = make_row(bar, LV_SIZE_CONTENT, LV_PCT(100), 8);
  s_breadcrumbLock = ui_icons::lock(right, 18, c(TEXT_SECONDARY));
  lv_obj_add_flag(s_breadcrumbLock, LV_OBJ_FLAG_HIDDEN); // shown only in Engineer Mode
  s_breadcrumbTime = make_label(right, "--", &ui_font_sm, TEXT_SECONDARY);
  s_breadcrumbWifi = ui_icons::wifi(right, 20, c(TEXT_PRIMARY));
  lv_obj_set_style_opa(s_breadcrumbWifi, s_wifi.connected() ? LV_OPA_COVER : LV_OPA_40, 0);
}

void build_footer(lv_obj_t *parent) {
  s_footerBar = make_plain(parent);
  lv_obj_set_size(s_footerBar, LV_PCT(100), 32);
  lv_obj_set_flex_flow(s_footerBar, LV_FLEX_FLOW_ROW);
  // Right-aligned rather than centered: keeps the legend under the main
  // content column instead of spanning/centering across the sidebar too.
  lv_obj_set_flex_align(s_footerBar, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(s_footerBar, 10, 0);
}

// Footer content is rebuilt from scratch each time set_footer() runs -
// simpler than juggling a persistent set of labels, and cheap since it
// only happens on section changes, not every frame.
void footer_add_sep() { make_label(s_footerBar, "|", &ui_font_xs, TEXT_DIM); }

// Footer key cap: a small bordered box around the key glyph (OK or an arrow).
lv_obj_t *footer_make_key(lv_obj_t *parent, const char *glyph, const lv_font_t *font) {
  lv_obj_t *key = make_card(parent, CARD_BG_ALT);
  lv_obj_set_size(key, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_style_pad_hor(key, 8, 0);
  lv_obj_set_style_pad_ver(key, 2, 0);
  make_label(key, glyph, font, TEXT_SECONDARY);
  return key;
}

void footer_add_ok(const char *text) {
  lv_obj_t *g = make_row(s_footerBar, LV_SIZE_CONTENT, LV_SIZE_CONTENT, 6);
  footer_make_key(g, "OK", &ui_font_xs);
  make_label(g, text, &ui_font_xs, TEXT_DIM);
}

void footer_add_icons(const char *icons, const char *text) {
  lv_obj_t *g = make_row(s_footerBar, LV_SIZE_CONTENT, LV_SIZE_CONTENT, 6);
  footer_make_key(g, icons, &lv_font_montserrat_14);
  make_label(g, text, &ui_font_xs, TEXT_DIM);
}

void set_footer() {
  if (!s_footerBar) return; // footer bar not built yet - see create()'s ordering note
  lv_obj_clean(s_footerBar);
  if (s_in_panel && s_mode == Mode::Outer && sel() == 0 && s_wiz.open) {
    footer_add_ok(s_wiz.step == 2 ? tr("적용", "Apply") : tr("다음", "Next"));
    footer_add_sep();
    footer_add_icons(LV_SYMBOL_LEFT LV_SYMBOL_RIGHT, tr("변경", "Change"));
    footer_add_sep();
    footer_add_icons(LV_SYMBOL_NEW_LINE, s_wiz.step == 0 ? tr("닫기", "Close") : tr("뒤로", "Back"));
  } else if (s_in_panel && s_mode == Mode::Outer && sel() == 1 && s_schedTab == 1) {
    footer_add_ok(s_weekEdit >= 0 ? tr("저장", "Save") : tr("편집", "Edit"));
    footer_add_sep();
    footer_add_icons(LV_SYMBOL_LEFT LV_SYMBOL_RIGHT, s_weekEdit >= 0 ? tr("변경", "Change") : tr("탭", "Tab"));
    footer_add_sep();
    footer_add_icons(LV_SYMBOL_UP LV_SYMBOL_DOWN, tr("이동", "Move"));
    footer_add_sep();
    footer_add_icons(LV_SYMBOL_NEW_LINE, s_weekEdit >= 0 ? tr("닫기", "Close") : tr("나가기", "Exit"));
  } else if (s_in_panel && s_mode == Mode::Outer && sel() == 1) {
    footer_add_ok(s_data.resv_type <= 1 ? tr("예약 시작", "Start")
                  : s_panel_row != 2    ? tr("선택", "Select")
                  : s_data.resv_type == 2 ? tr("취침 적용", "Apply sleep")
                                          : tr("예약 취소", "Cancel timer"));
    footer_add_sep();
    footer_add_icons(LV_SYMBOL_LEFT LV_SYMBOL_RIGHT, tr("변경", "Change"));
    footer_add_sep();
    footer_add_icons(LV_SYMBOL_UP LV_SYMBOL_DOWN, tr("이동", "Move"));
    footer_add_sep();
    footer_add_icons(LV_SYMBOL_NEW_LINE, tr("취소", "Cancel"));
  } else if (s_in_panel && s_mode == Mode::Outer && sel() == 2) {
    switch (s_wifiView) {
      case WifiView::Qr:
        footer_add_icons(LV_SYMBOL_NEW_LINE, tr("설정 종료", "Exit setup"));
        break;
      case WifiView::Scan:
        footer_add_ok(tr("선택", "Select"));
        footer_add_sep();
        footer_add_icons(LV_SYMBOL_UP LV_SYMBOL_DOWN, tr("이동", "Move"));
        footer_add_sep();
        footer_add_icons(LV_SYMBOL_NEW_LINE, tr("뒤로", "Back"));
        break;
      case WifiView::Keyboard:
        footer_add_ok(tr("입력", "Type"));
        footer_add_sep();
        footer_add_icons(LV_SYMBOL_LEFT LV_SYMBOL_UP LV_SYMBOL_DOWN LV_SYMBOL_RIGHT, tr("이동", "Move"));
        footer_add_sep();
        footer_add_icons(LV_SYMBOL_NEW_LINE, tr("뒤로", "Back"));
        break;
      default:
        footer_add_ok(tr("실행", "Run"));
        footer_add_sep();
        footer_add_icons(LV_SYMBOL_LEFT LV_SYMBOL_UP LV_SYMBOL_RIGHT, tr("선택", "Select"));
        footer_add_sep();
        footer_add_icons(LV_SYMBOL_NEW_LINE, tr("뒤로", "Back"));
        break;
    }
  } else if (s_in_panel && s_mode == Mode::Engineer && s_engSelected == 2) {
    footer_add_ok(tr("저장", "Save"));
    footer_add_sep();
    footer_add_icons(LV_SYMBOL_UP LV_SYMBOL_DOWN, tr("변경", "Change"));
    footer_add_sep();
    footer_add_icons(LV_SYMBOL_LEFT LV_SYMBOL_RIGHT, tr("이동", "Move"));
    footer_add_sep();
    footer_add_icons(LV_SYMBOL_NEW_LINE, tr("취소", "Cancel"));
  } else if (s_in_panel && s_mode == Mode::Engineer && s_engSelected == 3) {
    footer_add_ok(tr("이력 삭제", "Clear"));
    footer_add_sep();
    footer_add_icons(LV_SYMBOL_NEW_LINE, tr("나가기", "Exit"));
  } else if (s_in_panel && s_mode == Mode::Outer && sel() == SEC_FILTER && s_filterTab == 1) {
    footer_add_ok(tr("알림 해제", "Clear alarm"));
    footer_add_sep();
    footer_add_icons(LV_SYMBOL_LEFT LV_SYMBOL_RIGHT, tr("탭", "Tab"));
    footer_add_sep();
    footer_add_icons(LV_SYMBOL_NEW_LINE, tr("취소", "Cancel"));
  } else if (s_in_panel) {
    footer_add_ok(tr("저장", "Save"));
    footer_add_sep();
    footer_add_icons(LV_SYMBOL_LEFT LV_SYMBOL_UP LV_SYMBOL_RIGHT, tr("선택/이동", "Select/Move"));
    footer_add_sep();
    footer_add_icons(LV_SYMBOL_NEW_LINE, tr("취소", "Cancel"));
  } else if (s_mode == Mode::Outer && sel() == 6 && s_pinOpen) {
    footer_add_ok(tr("확인", "OK"));
    footer_add_sep();
    footer_add_icons(LV_SYMBOL_UP LV_SYMBOL_DOWN, tr("변경", "Change"));
    footer_add_sep();
    footer_add_icons(LV_SYMBOL_LEFT LV_SYMBOL_RIGHT, tr("이동", "Move"));
    footer_add_sep();
    footer_add_icons(LV_SYMBOL_NEW_LINE, tr("취소", "Cancel"));
  } else if (s_mode == Mode::Outer && sel() == 6) {
    footer_add_ok(tr("PIN 입력", "Enter PIN"));
    footer_add_sep();
    footer_add_icons(LV_SYMBOL_UP LV_SYMBOL_DOWN, tr("메뉴", "Menu"));
    footer_add_sep();
    footer_add_icons(LV_SYMBOL_NEW_LINE, tr("나가기", "Exit"));
  } else {
    footer_add_ok(tr("선택", "Enter"));
    footer_add_sep();
    footer_add_icons(LV_SYMBOL_UP LV_SYMBOL_DOWN, tr("메뉴", "Menu"));
    footer_add_sep();
    footer_add_icons(LV_SYMBOL_NEW_LINE, tr("나가기", "Exit"));
  }
}

// Sidebar with / without the AC items. Rebuilt only while browsing the
// sidebar; while a panel or the PIN entry is open it waits.
void sync_menu() {
  const bool want = AcController::instance().enabled();
  if (want == s_acMenu || s_in_panel || s_pinOpen) return;
  const int cur = sel();
  s_acMenu = want;
  s_slots = want ? 8 : 7;
  s_selected = 0;
  for (int i = 0; i < s_slots; i++)
    if (order()[i] == cur) s_selected = i;
  if (!want) s_filterTab = 0;
  if (s_mode == Mode::Outer && s_sidebarSlot) {
    lv_obj_clean(s_sidebarSlot);
    build_sidebar_outer(s_sidebarSlot);
    update_breadcrumb();
    build_content_for(sel());
  }
}

} // namespace

lv_obj_t *create() {
  load_pin();
  s_acMenu = AcController::instance().enabled();
  s_slots = s_acMenu ? 8 : 7;
  if (s_selected >= s_slots) s_selected = 0;
  lv_obj_t *scr = lv_obj_create(NULL);
  lv_obj_remove_style_all(scr);
  // Dashboard C's soft colour patches, scattered (no airflow artwork).
  lv_obj_set_style_bg_color(scr, c(BG), 0);
  lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
  if (const lv_img_dsc_t *bg = ui_soft_bg::get()) lv_obj_set_style_bg_img_src(scr, bg, 0);
  lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_flex_flow(scr, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_all(scr, 14, 0);
  lv_obj_set_style_pad_row(scr, 10, 0);

  build_breadcrumb(scr);

  lv_obj_t *body = make_row(scr, LV_PCT(100), 342, 12);

  s_sidebarSlot = make_plain(body);
  lv_obj_set_size(s_sidebarSlot, 232, LV_PCT(100));
  build_sidebar_outer(s_sidebarSlot);

  s_contentPanel = make_plain(body);
  lv_obj_set_size(s_contentPanel, LV_PCT(100), LV_PCT(100));
  lv_obj_set_flex_grow(s_contentPanel, 1);
  lv_obj_set_flex_flow(s_contentPanel, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(s_contentPanel, 10, 0);

  // build_footer() must run before build_content_for(): the latter calls
  // set_footer(), which populates s_footerBar - it has to exist first.
  // It's still created here (after body) so it lands last in scr's
  // flex-column order, i.e. visually at the bottom.
  build_footer(scr);
  snapshot_data();
  build_content_for(sel());

  s_screen = scr;
  return scr;
}

void set_state(const RcDto &state) {
  // PLC D5 arrives ~every 725 ms. Rebuilding the whole panel each time
  // flickers the LCD. Skip when nothing the page shows has changed.
  const bool same = s_rc.sameSettings(state) && s_rc.linkLost == state.linkLost;
  s_rc = state;
  if (same) return;
  sync_menu();
  const bool wifiPage = s_mode == Mode::Outer && sel() == 2;
  if (s_screen && lv_scr_act() == s_screen && !wifiPage && !s_in_panel) refresh_content();
}

// Settings opened from a dashboard: state changes made meanwhile (dashboard
// keys, the AC screen, the ERV) were not drawn here, so draw them now.
void on_show() {
  sync_menu();
  if (!(s_mode == Mode::Outer && sel() == 2)) refresh_content();  // Wi-Fi page keeps its own view
}

int reservation_type() { return s_data.resv_type; }

void select_menu(int idx) {
  if (s_mode != Mode::Outer || s_in_panel) return;
  if (idx < 0 || idx >= s_slots || idx == s_selected) return;
  if (s_pinOpen) pin_reset();
  s_selected = idx;
  for (int i = 0; i < s_slots; i++) restyle_menu_item(i);
  update_breadcrumb();
  build_content_for(sel());
}

void select_next() {
  if (s_mode != Mode::Outer || s_in_panel) return;
  int idx = s_selected;
  for (int step = 0; step < s_slots; step++) {
    idx = (idx + 1) % s_slots;
    if (kMenu[order()[idx]].enabled) {
      select_menu(idx);
      return;
    }
  }
}

void select_prev() {
  if (s_mode != Mode::Outer || s_in_panel) return;
  int idx = s_selected;
  for (int step = 0; step < s_slots; step++) {
    idx = (idx - 1 + s_slots) % s_slots;
    if (kMenu[order()[idx]].enabled) {
      select_menu(idx);
      return;
    }
  }
}

void enter_engineer() {
  if (s_mode != Mode::Outer || sel() != 6) return; // only from the Engineer Mode portal
  pin_reset();
  s_mode = Mode::Engineer;
  s_engSelected = 0;
  s_in_panel = false;
  s_panel_row = 0;

  lv_obj_clean(s_sidebarSlot);
  build_sidebar_engineer(s_sidebarSlot);
  update_breadcrumb();
  build_engineer_content_for(s_engSelected);
}

void exit_engineer() {
  if (s_mode != Mode::Engineer) return;
  s_in_panel = false;
  s_panel_row = 0;
  s_mode = Mode::Outer;
  pin_reset();

  lv_obj_clean(s_sidebarSlot);
  build_sidebar_outer(s_sidebarSlot);
  update_breadcrumb();
  build_content_for(sel());
}

void engineer_select_next() {
  if (s_mode != Mode::Engineer || s_in_panel) return;
  int idx = (s_engSelected + 1) % kEngMenuCount;
  s_engSelected = idx;
  for (int i = 0; i < kEngMenuCount; i++) restyle_eng_menu_item(i);
  update_breadcrumb();
  build_engineer_content_for(idx);
}

void engineer_select_prev() {
  if (s_mode != Mode::Engineer || s_in_panel) return;
  int idx = (s_engSelected - 1 + kEngMenuCount) % kEngMenuCount;
  s_engSelected = idx;
  for (int i = 0; i < kEngMenuCount; i++) restyle_eng_menu_item(i);
  update_breadcrumb();
  build_engineer_content_for(idx);
}

void refresh_content() {
  if (s_mode == Mode::Engineer) {
    build_engineer_content_for(s_engSelected);
  } else {
    build_content_for(sel());
  }
}

// Copies the live state (RC, clock, language, AC, settings) into s_data for
// the page shown. Outside a page the right side is a preview of what runs
// now, so every redraw calls this; entering a page starts editing from it.
void seed_live() {
  if (s_mode == Mode::Outer && sel() == 1) {
    reset_schedule_picks();
  }
  if (s_mode == Mode::Outer && sel() == 0) {
    // 양압 / 음압 are 전열 / 바이패스 sub-types on this page.
    const RC::UiMode um = s_rc.uiMode();
    if (um == RC::UI_POSITIVE || um == RC::UI_NEGATIVE) s_data.ahu_mode = RC::UI_VENTILATION;
    else if (um == RC::UI_BP_POSITIVE || um == RC::UI_BP_NEGATIVE) s_data.ahu_mode = RC::UI_BYPASS;
    else s_data.ahu_mode = um;
    s_data.vent_sub = (um == RC::UI_POSITIVE || um == RC::UI_BP_POSITIVE) ? 1
                      : ((um == RC::UI_NEGATIVE || um == RC::UI_BP_NEGATIVE) ? 2 : 0);
    s_data.ahu_volume = s_rc.volume == 0 ? 1 : s_rc.volume;
    s_data.press_kind = s_rc.pressure == RC::PRESS_NEGATIVE ? RC::PRESS_NEGATIVE : RC::PRESS_POSITIVE;
  }
  if (s_mode == Mode::Outer && sel() == 3) {
    s_data.filter_init = s_rc.filterInit;
  }
  if (s_mode == Mode::Outer && sel() == 4) {
    if (sensors::hasRtc()) {
      s_data.clock_y = sensors::getYear();
      s_data.clock_mo = sensors::getMonth();
      s_data.clock_d = sensors::getDay();
      s_data.clock_h = sensors::getHour24();
      s_data.clock_mi = sensors::getMinute();
    }
    if (s_data.clock_y < 2020 || s_data.clock_y > 2099) s_data.clock_y = 2026;
    if (s_data.clock_mo < 1 || s_data.clock_mo > 12) s_data.clock_mo = 1;
    clamp_clock_day();
  }
  if (s_mode == Mode::Outer && sel() == 5) {
    s_data.lang = (int)ui_lang::get();
  }
  if (s_mode == Mode::Engineer && s_engSelected == 0) {
    s_data.eng_id = s_rc.deviceId == 0 ? 1 : s_rc.deviceId;
  }
  if (s_mode == Mode::Engineer && s_engSelected == 1) vsp_from_state(s_data.vsp);
  if (s_mode == Mode::Engineer && s_engSelected == 2) s_data.pin = s_savedPin;
  if (s_mode == Mode::Outer && sel() == SEC_AC) ac_seed();
  if (s_mode == Mode::Engineer && s_engSelected == 4) {
    s_data.cap_bypass = rc_caps::bypass();
    s_data.cap_clean = rc_caps::clean();
  }
}

void enter_panel() {
  if (s_in_panel) return;
  s_wifiView = WifiView::Main;
  seed_live();  // edit from what runs now
  if (s_mode == Mode::Outer && sel() == 0) s_wiz.open = false;
  if (s_mode == Mode::Outer && sel() == 1) {
    s_weekEdit = -1;
    reset_schedule_picks();
  }
  if (s_mode == Mode::Engineer && s_engSelected == 1) s_data.vsp_slot = 0;
  s_acMsg = nullptr;
  s_ahuResultMsg = nullptr;
  snapshot_data();
  // VSP: a value outside its 약 / 중 / 강 range moves into it (after the snapshot, so
  // it counts as a change and OK saves it)
  if (s_mode == Mode::Engineer && s_engSelected == 1)
    for (int i = 0; i < 12; i++) s_data.vsp[i] = RC::clampVspLevel(i % 3, s_data.vsp[i]);
  s_in_panel = true;
  s_panel_row = 0;
  refresh_content();
}

void leave_panel(bool save) {
  if (!s_in_panel) return;
  if (save) {
    if (s_mode == Mode::Outer && sel() == 4) {
      sensors::setRtcTime(s_data.clock_y, s_data.clock_mo, s_data.clock_d, s_data.clock_h,
                          s_data.clock_mi, 0);
    }
    if (s_mode == Mode::Outer && sel() == 5) {
      if (ui_lang::set((ui_lang::Lang)s_data.lang)) s_langChanged = true;
    }
    if (s_mode == Mode::Engineer && s_engSelected == 0) {
      RcController::instance().setDeviceId(s_data.eng_id);
    }
    if (s_mode == Mode::Engineer && s_engSelected == 1) {
      const int *v = s_data.vsp;
      RcController &rc = RcController::instance();
      rc.setVspSetting(vsp_volts(v[2]), vsp_volts(v[1]), vsp_volts(v[0]), vsp_volts(v[5]), vsp_volts(v[4]),
                       vsp_volts(v[3]));
      rc.setVspBypassSetting(vsp_volts(v[8]), vsp_volts(v[7]), vsp_volts(v[6]), vsp_volts(v[11]),
                             vsp_volts(v[10]), vsp_volts(v[9]));
    }
    if (s_mode == Mode::Engineer && s_engSelected == 2) {
      save_pin(s_data.pin);
    }
    if (s_mode == Mode::Engineer && s_engSelected == 4) caps_save();
    if (s_mode == Mode::Outer && sel() == SEC_AC) ac_send();
    if (s_mode == Mode::Outer && sel() == 3 && !(s_acMenu && s_filterTab == 1)) {
      RcController::instance().setFilterInitial(s_data.filter_init);
    }
    snapshot_data();
  } else {
    restore_data();
  }
  s_in_panel = false;
  s_panel_row = 0;
  s_wiz.open = false;
  s_weekEdit = -1;
  refresh_content();
  sync_menu();  // a link change while the panel was open
}

int panel_row_count() {
  if (s_mode == Mode::Engineer) {
    if (s_engSelected == 0) return 1;
    if (s_engSelected == 2) return 4;
    if (s_engSelected == 3) return kAimRows;
    if (s_engSelected == 4) return 2;  // 기능 설정: bypass / clean
    return 2;
  }
  switch (sel()) {
    case 0: return airflow_row_count(); // mode [/ 전열 방식] / fan [/ re-run pressure setup]
    case 1:  // reservation: tab + timer type / time, or tab + 4 entries, or the entry editor
      if (s_schedTab == 0) return 3;  // tabs / type / time (취침 / 취소: the apply button)
      return s_weekEdit >= 0 ? kWeekFields : 1 + sched::kEntries;
    case 2: return 3; // wifi: pair / scan / disconnect
    case 3: return s_acMenu ? 2 : 1; // filter: [tabs /] reset
    case SEC_AC: return ac_row_count();
    case 4: return 5; // clock: y/m/d/h/min
    case 5: return 1; // language
    default: return 1;
  }
}

void change_id(int delta) { s_data.eng_id = wrap(s_data.eng_id - 1 + delta, 99) + 1; }

// Mode/volume/clean (case 0) fire their backend call immediately here -
// "cycled by button", not an edit deferred to OK. Reservation hour
// pickers (case 1, rows 0/1) are the one spot left that's still a plain
// local value; rows 2/3 there have nothing to adjust via Left/Right,
// they're one-shot actions fired from handle_ok() instead.
void panel_adjust(int delta) {
  if (s_mode == Mode::Engineer) {
    if (s_engSelected == 0) {
      change_id(delta);
    } else if (s_engSelected == 3) {
      // nothing to adjust (삼성 연동: OK clears the error history)
    } else if (s_engSelected == 4) {
      int &v = s_panel_row == 0 ? s_data.cap_bypass : s_data.cap_clean;
      v = !v;
    } else if (s_engSelected == 2) {
      int d[4] = {};
      digits_from_pin(s_data.pin, d);
      d[s_panel_row] = wrap(d[s_panel_row] + delta, 10);
      s_data.pin = pin_from_digits(d);
    } else {
      s_data.vsp_slot = wrap(s_data.vsp_slot + delta, 12);
    }
    refresh_content();
    return;
  }

  switch (sel()) {
    case 0:
      // Local pick only - nothing is sent until OK (see handle_ok()).
      switch (airflow_row(s_panel_row)) {
        case AIR_MODE: {  // modes this unit does not have are skipped
          int m = s_data.ahu_mode;
          for (int i = 0; i < 5; i++) {
            m = wrap(m + delta, 5);
            if (rc_caps::modeAllowed((RC::UiMode)m)) break;
          }
          s_data.ahu_mode = m;
          break;
        }
        case AIR_VENT:
          s_data.vent_sub = wrap(s_data.vent_sub + delta, 3);
          if (s_data.vent_sub) s_data.press_kind = s_data.vent_sub;  // re-run row follows the pick
          break;
        case AIR_FAN: s_data.ahu_volume = wrap(s_data.ahu_volume - 1 + delta, 3) + 1; break;
        case AIR_RERUN:
          s_data.press_kind = s_data.press_kind == RC::PRESS_POSITIVE ? RC::PRESS_NEGATIVE : RC::PRESS_POSITIVE;
          break;
      }
      break;
    case 1: {
      const int steps = RC_RESERVE_MAX_MIN / RC_RESERVE_STEP_MIN;
      if (s_schedTab == 1 && s_weekEdit >= 0) {
        week_adjust(delta);
      } else if (s_panel_row == 0) {
        s_schedTab = wrap(s_schedTab + delta, 2);
      } else if (s_schedTab == 1) {
        // entry rows: Left/Right do nothing, OK edits
      } else if (s_panel_row == 1) {
        s_data.resv_type = wrap(s_data.resv_type + delta, 4);
      } else if (s_panel_row == 2 && s_data.resv_type <= 1) {
        const int idx = wrap(s_data.resv_min / RC_RESERVE_STEP_MIN - 1 + delta, steps);
        s_data.resv_min = (idx + 1) * RC_RESERVE_STEP_MIN;
      }
      break;
    }
    case SEC_AC:
      ac_adjust(delta);
      break;
    case 3:
      if (s_acMenu && s_panel_row == 0) {  // tab row
        s_filterTab = wrap(s_filterTab + delta, 2);
        s_acMsg = nullptr;
        break;
      }
      // Initial value fixed at 2,000 h for now (RC_FILTER_INIT_FIXED): OK only resets.
      if (!RC_FILTER_INIT_FIXED && s_filterTab == 0) {
        s_data.filter_init = wrap(s_data.filter_init - RC_FILTER_INIT_MIN + delta,
                                  RC_FILTER_INIT_MAX - RC_FILTER_INIT_MIN + 1) + RC_FILTER_INIT_MIN;
      }
      break;
    case 2:
      s_panel_row = wrap(s_panel_row + delta, 3);
      break;
    case 4:
      if (s_panel_row == 0) s_data.clock_y = wrap(s_data.clock_y - 2020 + delta, 80) + 2020;
      else if (s_panel_row == 1) s_data.clock_mo = wrap(s_data.clock_mo - 1 + delta, 12) + 1;
      else if (s_panel_row == 2) {
        s_data.clock_d = wrap(s_data.clock_d - 1 + delta, days_in_month(s_data.clock_y, s_data.clock_mo)) + 1;
      } else if (s_panel_row == 3) s_data.clock_h = wrap(s_data.clock_h + delta, 24);
      else s_data.clock_mi = wrap(s_data.clock_mi + delta, 60);
      clamp_clock_day();
      break;
    case 5:
      s_data.lang = wrap(s_data.lang + delta, 2);
      break;
    default:
      break;
  }
  refresh_content();
}

void panel_move_row(int delta) {
  if (s_mode == Mode::Engineer && s_engSelected == 0) {
    change_id(delta);
    refresh_content();
    return;
  }
  if (s_mode == Mode::Engineer && s_engSelected == 1) {
    // Up raises the value (delta -1 = Up key), 0.05 V per press, kept inside 0.5..5.5 V
    int &val = s_data.vsp[s_data.vsp_slot];
    val -= delta;
    val = RC::clampVspLevel(s_data.vsp_slot % 3, val);  // slot % 3: 0 약, 1 중, 2 강
    refresh_content();
    return;
  }
  s_panel_row = wrap(s_panel_row + delta, panel_row_count());
  refresh_content();
}

void ac_changed() {
  sync_menu();
  if (!s_screen || lv_scr_act() != s_screen) return;
  const bool acPage = (s_mode == Mode::Outer && (sel() == SEC_AC || (sel() == SEC_FILTER && s_filterTab == 1))) ||
                      (s_mode == Mode::Engineer && s_engSelected == 3);
  if (acPage) refresh_content();
}

bool take_go_home() {
  const bool go = s_goHome;
  s_goHome = false;
  return go;
}

bool take_language_changed() {
  const bool changed = s_langChanged;
  s_langChanged = false;
  return changed;
}

void set_time(int year, int month, int day, int hour24, int minute) {
  s_clockValid = true;
  s_clockY = year;
  s_clockMo = month;
  s_clockD = day;
  s_clockH = hour24;
  s_clockM = minute;
  if (!s_breadcrumbTime) return;
  char buf[32];
  ui_format::datetime(buf, sizeof(buf), year, month, day, hour24, minute);
  lv_label_set_text(s_breadcrumbTime, buf);
}

void set_wifi_state(const WifiDto &state) {
  const bool wasSetup = s_wifi.setup;
  s_wifi = state;
  // Setup mode ended (connected, timed out): back to the status page.
  if (s_wifiView == WifiView::Qr && wasSetup && !state.setup) s_wifiView = WifiView::Main;
  if (s_breadcrumbWifi) lv_obj_set_style_opa(s_breadcrumbWifi, state.connected() ? LV_OPA_COVER : LV_OPA_40, 0);
  if (s_screen && lv_scr_act() == s_screen && s_mode == Mode::Outer && sel() == 2) refresh_content();
}

bool key_repeats(int dir) {
  if (!s_in_panel) return false;
  const bool upDown = dir == 0 || dir == 1;
  if (s_mode == Mode::Engineer) {
    if (s_engSelected == 0) return true;      // ID: every arrow steps it
    if (s_engSelected == 1) return upDown;    // VSP value (Left/Right picks the slot)
    return false;
  }
  if (sel() == 4) return upDown;              // clock
  if (sel() == 1 && !upDown) {                // schedule
    if (s_schedTab == 1) return s_weekEdit >= 0 && (s_panel_row == 2 || s_panel_row == 3);  // hour / minute
    return s_panel_row == 2 && s_data.resv_type <= 1;  // timer minutes
  }
  return false;
}

void handle_up() {
  if (wifi_key(Key::Up)) return;
  if (wizard_key(Key::Up)) return;
  if (s_pinOpen && s_mode == Mode::Outer && sel() == 6) {
    s_pinDigit[s_pinPos] = wrap(s_pinDigit[s_pinPos] + 1, 10);
    s_pinWrong = false;
    refresh_content();
    return;
  }
  if (s_in_panel && s_mode == Mode::Engineer && s_engSelected == 2) {
    panel_adjust(1);
    return;
  }
  if (s_in_panel && s_mode == Mode::Outer && sel() == 4) {
    panel_adjust(1);
    return;
  }
  if (s_in_panel) {
    panel_move_row(-1);
    return;
  }
  if (s_mode == Mode::Engineer) engineer_select_prev();
  else select_prev();
}

void handle_down() {
  if (wifi_key(Key::Down)) return;
  if (wizard_key(Key::Down)) return;
  if (s_pinOpen && s_mode == Mode::Outer && sel() == 6) {
    s_pinDigit[s_pinPos] = wrap(s_pinDigit[s_pinPos] - 1, 10);
    s_pinWrong = false;
    refresh_content();
    return;
  }
  if (s_in_panel && s_mode == Mode::Engineer && s_engSelected == 2) {
    panel_adjust(-1);
    return;
  }
  if (s_in_panel && s_mode == Mode::Outer && sel() == 4) {
    panel_adjust(-1);
    return;
  }
  if (s_in_panel) {
    panel_move_row(1);
    return;
  }
  if (s_mode == Mode::Engineer) engineer_select_next();
  else select_next();
}

void handle_left() {
  if (wifi_key(Key::Left)) return;
  if (wizard_key(Key::Left)) return;
  if (s_pinOpen && s_mode == Mode::Outer && sel() == 6) {
    s_pinPos = wrap(s_pinPos - 1, 4);
    refresh_content();
    return;
  }
  if (s_in_panel && s_mode == Mode::Engineer && s_engSelected == 2) {
    panel_move_row(-1);
    return;
  }
  if (s_in_panel && s_mode == Mode::Outer && sel() == 4) {
    panel_move_row(-1);
    return;
  }
  if (s_in_panel) panel_adjust(-1);
}

void handle_right() {
  if (wifi_key(Key::Right)) return;
  if (wizard_key(Key::Right)) return;
  if (s_pinOpen && s_mode == Mode::Outer && sel() == 6) {
    s_pinPos = wrap(s_pinPos + 1, 4);
    refresh_content();
    return;
  }
  if (s_in_panel && s_mode == Mode::Engineer && s_engSelected == 2) {
    panel_move_row(1);
    return;
  }
  if (s_in_panel && s_mode == Mode::Outer && sel() == 4) {
    panel_move_row(1);
    return;
  }
  if (s_in_panel) panel_adjust(1);
  else handle_ok();  // sidebar: ▶ enters the page like OK
}

void handle_ok() {
  if (wifi_key(Key::Ok)) return;
  if (wizard_key(Key::Ok)) return;
  if (s_in_panel) {
    if (s_mode == Mode::Outer && sel() == 0) {
      // AHU control: Left/Right only edit local picks; OK on any row sends
      // all changed rows together (fire_airflow). The 다시 설정 row opens
      // the pressure wizard instead. Stays in the panel afterward; Back
      // leaves and drops picks that were not sent.
      if (airflow_row(s_panel_row) == AIR_RERUN) open_wizard((uint8_t)s_data.press_kind);
      else fire_airflow();
      return;
    }
    if (s_mode == Mode::Outer && sel() == 1 && s_schedTab == 1) {
      if (s_weekEdit >= 0) week_close(true);
      else if (s_panel_row >= 1) week_open(s_panel_row - 1);
      refresh_content();
      return;
    }
    if (s_mode == Mode::Outer && sel() == 1) {
      // Timer: 가동 / 정지 예약 send from any row. 취침 / 취소 only from their
      // button (row 2); OK on another row moves to it.
      if (s_data.resv_type >= 2 && s_panel_row != 2) {
        s_panel_row = 2;
        refresh_content();
        return;
      }
      fire_reservation();
      return;
    }
    if (s_mode == Mode::Engineer && s_engSelected == 3 && s_panel_row == kAimRowClear) {
      AcController::instance().clearErrorHistory();
      ac_msg(tr("에러 이력 삭제됨", "Error history cleared"), GOOD);
      refresh_content();
      return;
    }
    if (s_mode == Mode::Outer && sel() == 3 && s_acMenu && s_filterTab == 1) {
      const aim::Result r = AcController::instance().clearFilterAlarm();
      ac_msg(r == aim::Result::Ok || r == aim::Result::Unchanged ? tr("알림 해제 전송함", "Clear sent")
                                                                  : tr("에어컨 제어 불가 · 통신 확인", "A/C not controllable"),
             r == aim::Result::Ok || r == aim::Result::Unchanged ? GOOD : WARN);
      s_in_panel = false;
      s_panel_row = 0;
      refresh_content();
      return;
    }
    leave_panel(true);
    return;
  }
  if (s_mode == Mode::Outer && sel() == 6) {
    if (!s_pinOpen) {
      pin_reset();
      s_pinOpen = true;
      refresh_content();
      return;
    }
    if (pin_matches()) {
      enter_engineer();
    } else {
      s_pinWrong = true;
      refresh_content();
    }
    return;
  }
  if (s_mode == Mode::Outer && sel() == SEC_AC && !AcController::instance().snapshot().dataShown()) return;
  enter_panel();
}

void open_timer() {
  s_wiz.open = false;
  if (s_in_panel) leave_panel(false);
  if (s_mode == Mode::Engineer) exit_engineer();
  if (s_pinOpen) pin_reset();
  for (int i = 0; i < s_slots; i++)
    if (order()[i] == SEC_SCHED) select_menu(i);
  if (sel() != SEC_SCHED) return;
  s_schedTab = 0;
  enter_panel();
}

bool handle_back() {
  if (wifi_key(Key::Back)) return true;
  if (wizard_key(Key::Back)) return true;
  if (s_in_panel && s_mode == Mode::Outer && sel() == 1 && s_weekEdit >= 0) {
    week_close(false);
    refresh_content();
    return true;
  }
  if (s_in_panel) {
    // AHU control (sel() == 0) needs no special case here anymore:
    // the generic restore_data() below correctly discards only whatever
    // local pick was never sent - fire_airflow() already locks
    // a sent field into s_snap the moment it's confirmed, so Back can't
    // undo a row that already reached the controller.
    leave_panel(false);
    return true;
  }
  if (s_pinOpen && s_mode == Mode::Outer && sel() == 6) {
    pin_reset();
    refresh_content();
    return true;
  }
  if (s_mode == Mode::Engineer) {
    exit_engineer();
    return true;
  }
  return false;
}

} // namespace ui_settings_screen
