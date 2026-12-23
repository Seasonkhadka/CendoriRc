#include "ui_main_screen.h"
#include "ui_dashboard_chrome.h"
#include "ui_theme.h"
#include "ui_widgets.h"
#include "ui_icons.h"
#include "fonts/ui_fonts.h"
#include "ui_lang.h"
#include "ui_fan_fill.h"
#include "ui_format.h"
#include "ui_ai_panel.h"
#include "ui_erv_pick.h"

#include <string>

#include <stdio.h>

using namespace ui_theme;
using ui_lang::tr;

namespace ui_main_screen {

namespace {

// ---- widgets the setter API below needs to reach again later -------------
lv_obj_t *s_aqi_num_label = nullptr;
lv_obj_t *s_aqi_status_label = nullptr;
lv_obj_t *s_aqi_arc = nullptr;
lv_obj_t *s_aqi_temp_label = nullptr;
lv_obj_t *s_aqi_rh_label = nullptr;

lv_obj_t *s_fan_zone[2][3] = {};  // [급기, 배기][약, 중, 강] ring zones
lv_obj_t *s_fan_lvl[2][3] = {};   // 약 / 중 / 강 markers around each ring, current one lit
lv_obj_t *s_fan_lvl_halo[2][3][8] = {};  // CARD_BG glyph halo so the arc can run under the letters
int s_fan_level = 0;              // 0-3
int s_fan_vsp[2] = {};            // 급기, 배기 in 0.05 V units (0 = fan not running)
lv_obj_t *s_lock_icon = nullptr;  // under the 급기 / 배기 labels, visible while locked
lv_obj_t *s_reservation_label = nullptr;
lv_obj_t *s_resv_row = nullptr;  // invisible while no timer is set
lv_obj_t *s_mode_badge_label = nullptr;
ui_ai_panel::Panel s_ai;  // AI mode: forecast table under the fan rings (timer row hidden)

// ▲ / ▼ frame (handle_key): -1 none, 0 모드 badge, 1 fan rings.
lv_obj_t *s_mode_pill = nullptr;
lv_obj_t *s_fan_box = nullptr;
int s_pick = -1;
uint32_t s_pickKeyMs = 0;
lv_timer_t *s_pickTimer = nullptr;
constexpr uint32_t kPickIdleMs = 30000;
std::string s_badge_real;  // main.cpp's values, shown again after a ◀ ▶ pick
int s_fan_real = 0;

// ---- style helpers (plain / row / label shared: ui_widgets.h) ----

using ui_widgets::make_plain;
using ui_widgets::make_row;
using ui_widgets::make_label;

lv_obj_t *make_card(lv_obj_t *parent) {
  lv_obj_t *card = make_plain(parent);
  lv_obj_set_style_bg_color(card, c(CARD_BG), 0);
  lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(card, 16, 0);
  lv_obj_set_style_border_width(card, 1, 0);
  lv_obj_set_style_border_color(card, c(BORDER), 0);
  elevate(card);
  lv_obj_set_style_pad_all(card, 14, 0);
  lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(card, 8, 0);
  return card;
}

// AQI gauge: outer tick scale only; the value is the smaller arc inside it.
lv_obj_t *make_tick_ring(lv_obj_t *parent, lv_coord_t size) {
  lv_obj_t *meter = lv_meter_create(parent);
  lv_obj_remove_style_all(meter);
  lv_obj_set_size(meter, size, size);
  lv_obj_set_style_bg_opa(meter, LV_OPA_TRANSP, 0);
  lv_obj_clear_flag(meter, LV_OBJ_FLAG_CLICKABLE);
  lv_meter_scale_t *scale = lv_meter_add_scale(meter);
  lv_meter_set_scale_range(meter, scale, 0, 100, 270, 135);
  lv_meter_set_scale_ticks(meter, scale, 33, 2, 8, c(TEXT_DIM));
  lv_meter_set_scale_major_ticks(meter, scale, 4, 3, 16, c(TEXT_PRIMARY), 0);
  lv_obj_set_style_text_opa(meter, LV_OPA_TRANSP, LV_PART_TICKS);
  return meter;
}

// Fan ring: 3 zones (약 / 중 / 강) over the 270deg sweep, gap at the
// bottom. Each zone is an arc filled 0-100 (ui_fan_fill::zone).
constexpr int kZoneGapDeg = 10;

void make_zone_ring(lv_obj_t *parent, lv_coord_t size, lv_coord_t width, lv_obj_t *out[3]) {
  const int span = 90 - kZoneGapDeg;
  for (int i = 0; i < 3; i++) {
    const int start = 135 + i * 90 + kZoneGapDeg / 2;
    lv_obj_t *z = lv_arc_create(parent);
    lv_obj_remove_style_all(z);
    lv_obj_set_size(z, size, size);
    lv_obj_center(z);
    lv_obj_clear_flag(z, LV_OBJ_FLAG_CLICKABLE);
    lv_arc_set_bg_angles(z, start % 360, (start + span) % 360);
    lv_arc_set_range(z, 0, 100);
    lv_arc_set_value(z, 0);
    lv_obj_remove_style(z, NULL, LV_PART_KNOB);
    lv_obj_set_style_arc_width(z, width, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(z, true, LV_PART_MAIN);
    lv_obj_set_style_arc_color(z, c(TRACK), LV_PART_MAIN);
    lv_obj_set_style_arc_width(z, width, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(z, true, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(z, c(ACCENT_CYAN), LV_PART_INDICATOR);
    lv_obj_set_style_arc_opa(z, LV_OPA_TRANSP, LV_PART_INDICATOR);
    out[i] = z;
  }
}

void redraw_fans() {
  for (int f = 0; f < 2; f++) {
    for (int z = 0; z < 3; z++) {
      lv_obj_t *arc = s_fan_zone[f][z];
      if (arc) {
        const int v = ui_fan_fill::zone(s_fan_level, s_fan_vsp[f], s_fan_vsp[1 - f], z);
        lv_arc_set_value(arc, v);
        lv_obj_set_style_arc_opa(arc, v > 0 ? LV_OPA_COVER : LV_OPA_TRANSP, LV_PART_INDICATOR);
      }
      lv_obj_t *l = s_fan_lvl[f][z];
      if (!l) continue;
      const bool lit = s_fan_level == z + 1;
      const lv_font_t *font = lit ? &ui_font_sm : &ui_font_xs;
      lv_obj_set_style_text_color(l, c(lit ? ACCENT_CYAN : TEXT_DIM), 0);
      lv_obj_set_style_text_font(l, font, 0);
      for (int i = 0; i < 8; i++) {
        if (s_fan_lvl_halo[f][z][i]) lv_obj_set_style_text_font(s_fan_lvl_halo[f][z][i], font, 0);
      }
    }
  }
}

// Same spot as the level label, 1 px CARD_BG copies around it. The zone arc
// keeps its colour; the letters stay readable where the fill runs through them.
void place_fan_lvl(lv_obj_t *parent, int f, int z, const char *text, lv_align_t align, lv_coord_t x, lv_coord_t y) {
  static const lv_coord_t ox[8] = {-1, 1, 0, 0, -1, -1, 1, 1};
  static const lv_coord_t oy[8] = {0, 0, -1, 1, -1, 1, -1, 1};
  for (int i = 0; i < 8; i++) {
    lv_obj_t *h = make_label(parent, text, &ui_font_xs, CARD_BG);
    lv_obj_set_style_bg_opa(h, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(h, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_align(h, align, x + ox[i], y + oy[i]);
    s_fan_lvl_halo[f][z][i] = h;
  }
  s_fan_lvl[f][z] = make_label(parent, text, &ui_font_xs, TEXT_DIM);
  lv_obj_align(s_fan_lvl[f][z], align, x, y);
}

// Value arc 0-100 over 270deg (gap at the bottom): track + rounded indicator.
lv_obj_t *make_value_arc(lv_obj_t *parent, lv_coord_t size, lv_coord_t width, int value) {
  lv_obj_t *arc = lv_arc_create(parent);
  lv_obj_remove_style_all(arc);
  lv_obj_set_size(arc, size, size);
  lv_obj_clear_flag(arc, LV_OBJ_FLAG_CLICKABLE);
  lv_arc_set_bg_angles(arc, 135, 45);
  lv_arc_set_range(arc, 0, 100);
  lv_arc_set_value(arc, value);
  lv_obj_remove_style(arc, NULL, LV_PART_KNOB);

  lv_obj_set_style_arc_width(arc, width, LV_PART_MAIN);
  lv_obj_set_style_arc_color(arc, c(TRACK), LV_PART_MAIN);
  lv_obj_set_style_arc_rounded(arc, true, LV_PART_MAIN);

  lv_obj_set_style_arc_width(arc, width, LV_PART_INDICATOR);
  lv_obj_set_style_arc_color(arc, c(ACCENT_CYAN), LV_PART_INDICATOR);
  lv_obj_set_style_arc_rounded(arc, true, LV_PART_INDICATOR);
  return arc;
}

// ---- AQI / comfort card -------------------------------------------------

void build_card_aqi(lv_obj_t *parent) {
  lv_obj_t *card = make_card(parent);
  lv_obj_set_size(card, LV_PCT(100), LV_PCT(100));
  lv_obj_set_flex_grow(card, 1);
  lv_obj_add_flag(card, LV_OBJ_FLAG_OVERFLOW_VISIBLE);

  lv_obj_t *header = make_row(card, LV_PCT(100), 26, 6);
  make_label(header, "AQI", &ui_font_md, TEXT_SECONDARY);
  s_aqi_num_label = make_label(header, "--", &ui_font_md, TEXT_PRIMARY);
  make_label(header, "/", &ui_font_md, TEXT_DIM);
  s_aqi_status_label = make_label(header, "-", &ui_font_md, AQI_NONE);

  lv_obj_t *wrapper = make_plain(card);
  lv_obj_set_size(wrapper, LV_PCT(100), 238);
  lv_obj_add_flag(wrapper, LV_OBJ_FLAG_OVERFLOW_VISIBLE);

  // Outer decorative tick ring, and a distinctly smaller glowing arc
  // nested well inside it (clear gap between the two - two rings, not a
  // single thick donut band).
  lv_obj_center(make_tick_ring(wrapper, 190));  // 176 -> 210, arc 124 -> 160: gap around the text (user 2026-12-22)

  s_aqi_arc = make_value_arc(wrapper, 140, 7, 72);
  lv_obj_center(s_aqi_arc);

  s_aqi_temp_label = make_label(wrapper, "--", &ui_font_xxl, TEXT_PRIMARY);
  lv_obj_align(s_aqi_temp_label, LV_ALIGN_CENTER, 0, -14);

  s_aqi_rh_label = make_label(wrapper, "--", &ui_font_sm, TEXT_SECONDARY);
  lv_obj_align(s_aqi_rh_label, LV_ALIGN_CENTER, 0, 20);
}

// ---- ventilation card -----------------------------------------------------

// One fan: zone ring with the fan icon inside and 약 / 중 / 강 around it,
// then its name ("급기") below.
void build_fan_gauge(lv_obj_t *parent, int f, const char *tag) {
  lv_obj_t *col = make_plain(parent);
  lv_obj_set_size(col, 150, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(col, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(col, 6, 0);
  lv_obj_add_flag(col, LV_OBJ_FLAG_OVERFLOW_VISIBLE);

  lv_obj_t *wrapper = make_plain(col);
  lv_obj_set_size(wrapper, 108, 108);
  lv_obj_add_flag(wrapper, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
  make_zone_ring(wrapper, 104, 8, s_fan_zone[f]);
  ui_icons::fan(wrapper, 32, c(TEXT_PRIMARY));
  lv_obj_t *icon = lv_obj_get_child(wrapper, lv_obj_get_child_cnt(wrapper) - 1);
  lv_obj_center(icon);

  // markers just outside each zone: 약 left, 중 top, 강 right
  place_fan_lvl(wrapper, f, 0, tr("약", "Low"), LV_ALIGN_LEFT_MID, -16, 0);
  place_fan_lvl(wrapper, f, 1, tr("중", "Mid"), LV_ALIGN_TOP_MID, 0, -18);
  place_fan_lvl(wrapper, f, 2, tr("강", "High"), LV_ALIGN_RIGHT_MID, 16, 0);

  make_label(col, tag, &ui_font_sm, TEXT_SECONDARY);
}

// Both fan gauges, then the lock icon centred under their names.
lv_obj_t *build_fan_diagram(lv_obj_t *parent) {
  lv_obj_t *box = make_plain(parent);
  lv_obj_set_size(box, LV_PCT(100), 170);
  lv_obj_set_flex_flow(box, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(box, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(box, 4, 0);
  lv_obj_add_flag(box, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
  lv_obj_t *row = make_row(box, LV_PCT(100), LV_SIZE_CONTENT, 24);
  lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
  lv_obj_add_flag(row, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
  build_fan_gauge(row, 0, tr("급기", "Supply"));
  build_fan_gauge(row, 1, tr("배기", "Exhaust"));
  s_lock_icon = ui_icons::lock(box, 22, c(WARN));
  lv_obj_set_style_opa(s_lock_icon, LV_OPA_TRANSP, 0);  // set_lock()
  redraw_fans();
  return box;
}

void build_card_climate(lv_obj_t *parent) {
  lv_obj_t *card = make_card(parent);
  lv_obj_set_size(card, LV_PCT(100), LV_PCT(100));
  lv_obj_set_flex_grow(card, 1);
  lv_obj_set_flex_align(card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

  // mode badge pill (e.g. "전열 모드")
  lv_obj_t *pill = make_plain(card);
  lv_obj_set_size(pill, LV_SIZE_CONTENT, 32);
  lv_obj_set_style_bg_color(pill, c(BADGE_BG), 0);
  lv_obj_set_style_bg_opa(pill, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(pill, 16, 0);
  lv_obj_set_style_border_width(pill, 1, 0);
  lv_obj_set_style_border_color(pill, c(BADGE_BORDER), 0);
  lv_obj_set_style_pad_hor(pill, 12, 0);
  lv_obj_set_flex_flow(pill, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(pill, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(pill, 6, 0);
  ui_icons::refresh(pill, 18, c(BADGE_TEXT));
  s_mode_badge_label = make_label(pill, tr("전열 모드", "VENTILATION"), &ui_font_sm, BADGE_TEXT);
  s_mode_pill = pill;

  s_fan_box = build_fan_diagram(card);
  // English: the rings sit 1.5 mm high vs the AQI gauge (user 2026-12-22).
  // 5.0" 800x480: 1.5 mm = 11 px (same 2 mm = 15 px as dash C lock).
  // Korean too: the mode pill covered the "중" marks (user 2026-12-22).
  lv_obj_set_style_translate_y(s_fan_box, 11, 0);

  // Timer row: shown only while a start / stop timer is set (set_reservation)
  lv_obj_t *resv = make_row(card, LV_PCT(100), 24, 6);
  lv_obj_set_flex_align(resv, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  ui_icons::clock(resv, 16, c(TEXT_SECONDARY));
  s_reservation_label = make_label(resv, "", &ui_font_sm, TEXT_SECONDARY);
  lv_obj_set_style_opa(resv, LV_OPA_TRANSP, 0);
  s_resv_row = resv;

  // pill 32 + 8 + fans 170 + 8 + table 52 = 270 of the card's 272 px
  ui_ai_panel::build_compact(s_ai, card, resv);
}

void frame(lv_obj_t *o, bool on) {
  if (!o) return;
  lv_obj_set_style_outline_width(o, on ? 2 : 0, 0);
  lv_obj_set_style_outline_color(o, c(ACCENT_CYAN), 0);
  lv_obj_set_style_outline_opa(o, LV_OPA_COVER, 0);
  lv_obj_set_style_outline_pad(o, 3, 0);
  lv_obj_set_style_radius(o, 16, 0);
}

void show_real() {
  if (s_mode_badge_label) {
    lv_label_set_text(s_mode_badge_label, s_badge_real.c_str());
    lv_obj_set_style_text_color(s_mode_badge_label, c(BADGE_TEXT), 0);
  }
  s_fan_level = s_fan_real;
  redraw_fans();
}

void set_pick(int p) {  // moving the frame keeps what was picked: OK sends it all
  s_pick = p;
  frame(s_mode_pill, p == 0);
  frame(s_fan_box, p == 1);
}

void pick_tick(lv_timer_t *) {
  // 30 s without a key: what was not sent with OK is dropped, like Back
  if (s_pick >= 0 && lv_tick_elaps(s_pickKeyMs) >= kPickIdleMs) {
    ui_erv_pick::cancel();
    show_real();
    set_pick(-1);
  }
}

void on_root_delete(lv_event_t *) {
  if (s_pickTimer) lv_timer_del(s_pickTimer);
  s_pickTimer = nullptr;
  s_pick = -1;
  ui_erv_pick::cancel();
}

} // namespace

bool handle_key(touch::Button b) {
  using touch::Button;
  s_pickKeyMs = lv_tick_get();
  switch (b) {
    case Button::Up:
      set_pick(0);
      return true;
    case Button::Down:
      set_pick(1);
      return true;
    case Button::Left:
    case Button::Right: {
      if (s_pick < 0) return false;  // change the dashboard
      const int dir = b == Button::Right ? +1 : -1;
      if (s_pick == 0) {
        lv_label_set_text(s_mode_badge_label, ui_erv_pick::mode_name(ui_erv_pick::step_mode(dir)));
        lv_obj_set_style_text_color(s_mode_badge_label, c(WARN), 0);  // picked, not sent: OK applies
      } else {
        const int v = ui_erv_pick::step_fan(dir);  // -1: 자동 / AI / 양압·음압 pick the fan
        if (v > 0) {
          s_fan_level = v;
          redraw_fans();
        }
      }
      return true;
    }
    case Button::Ok:
      if (s_pick < 0) return false;  // OK: main.cpp short = enter_default, 2 s = main dashboard
      if (ui_erv_pick::has_pending()) {
        ui_erv_pick::send();
        show_real();
      }
      return true;
    case Button::Back:
      if (s_pick < 0) return false;
      ui_erv_pick::cancel();
      show_real();
      set_pick(-1);
      return true;
    default:
      return false;
  }
}

void enter_default() {
  if (s_pick >= 0) return;
  s_pickKeyMs = lv_tick_get();
  set_pick(0);
}

bool has_pick() {
  if (s_pick < 0) return false;
  s_pickKeyMs = lv_tick_get();  // the power key counts as a key: the frame stays
  return true;
}

lv_obj_t *create(lv_obj_t *parent) {
  lv_obj_t *root = make_plain(parent);
  lv_obj_set_size(root, LV_PCT(100), LV_PCT(100));
  lv_obj_set_style_bg_color(root, c(BG), 0);
  lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
  lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_all(root, 14, 0);
  lv_obj_set_style_pad_row(root, 10, 0);

  ui_dashboard_chrome::build_top_bar(root);

  lv_obj_t *mid_row = make_row(root, LV_PCT(100), 300, 12);
  build_card_aqi(mid_row);
  build_card_climate(mid_row);

  ui_dashboard_chrome::build_bottom_bar(root);

  s_pick = -1;
  if (s_pickTimer) lv_timer_del(s_pickTimer);
  s_pickTimer = lv_timer_create(pick_tick, 100, nullptr);
  lv_obj_add_event_cb(root, on_root_delete, LV_EVENT_DELETE, nullptr);
  return root;
}

// ---- live-data setters (main.cpp) ----

void set_aqi(int aqi, const char *label, uint32_t color) {
  if (s_aqi_num_label) {
    char buf[16];
    if (aqi < 0) snprintf(buf, sizeof(buf), "--");
    else snprintf(buf, sizeof(buf), "%d", aqi);
    lv_label_set_text(s_aqi_num_label, buf);
  }
  if (s_aqi_status_label) {
    lv_label_set_text(s_aqi_status_label, label);
    lv_obj_set_style_text_color(s_aqi_status_label, c(color), 0);
  }
  if (s_aqi_arc) {
    // θ = 135° + (AQI / 500) × 270°. Arc range is 0~100 over that sweep.
    int fill = aqi < 0 ? 0 : (aqi * 100) / 500;
    if (fill < 0) fill = 0;
    if (fill > 100) fill = 100;
    lv_arc_set_value(s_aqi_arc, fill);
    lv_obj_set_style_arc_color(s_aqi_arc, c(color), LV_PART_INDICATOR);
  }
}

void set_indoor(float temp_c, int humidity_pct) {
  if (s_aqi_temp_label) {
    char buf[16];
    snprintf(buf, sizeof(buf), "%.1f°C", temp_c);
    lv_label_set_text(s_aqi_temp_label, buf);
  }
  if (s_aqi_rh_label) {
    char buf[16];
    snprintf(buf, sizeof(buf), "%d%% RH", humidity_pct);
    lv_label_set_text(s_aqi_rh_label, buf);
  }
}

void set_mode_badge(const char *text) {
  s_badge_real = text ? text : "";
  if (s_mode_badge_label && ui_erv_pick::pending_mode() < 0) lv_label_set_text(s_mode_badge_label, text);
}

void set_fan_level(int level) {
  if (level < 0 || level > 3) return;
  s_fan_real = level;
  if (ui_erv_pick::pending_fan() >= 0) return;  // a ◀ ▶ pick waits to be sent
  s_fan_level = level;
  redraw_fans();
}

void set_fan_vsp(int supply_units, int exhaust_units) {
  s_fan_vsp[0] = supply_units;
  s_fan_vsp[1] = exhaust_units;
  redraw_fans();  // the gauges only - no VSP text on the dashboard
}

void set_reservation(int type, int minutes) {
  ui_format::timer_row(s_resv_row, s_reservation_label, type, minutes);
}

void set_ai_forecast(bool show, const bool valid[6], const float value[6], int accuracy_pct, bool ready) {
  ui_ai_panel::set(s_ai, show, valid, value, accuracy_pct, ready);
}

// Lock icon under the 급기 / 배기 labels while the ERV is locked (잠금).
void set_lock(bool locked) {
  if (s_lock_icon) lv_obj_set_style_opa(s_lock_icon, locked ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
}

} // namespace ui_main_screen
