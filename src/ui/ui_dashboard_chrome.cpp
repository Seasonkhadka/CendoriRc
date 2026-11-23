#include "ui_dashboard_chrome.h"
#include "ui_theme.h"
#include "ui_widgets.h"
#include "ui_icons.h"
#include "fonts/ui_fonts.h"
#include "ui_lang.h"
#include "ui_format.h"

#include <stdio.h>

using namespace ui_theme;
using ui_lang::tr;

namespace ui_dashboard_chrome {

namespace {

// ---- widgets the setter API below needs to reach again later -------------
// build_top_bar()/build_bottom_bar() are each called ONCE PER DASHBOARD
// DESIGN (main.cpp builds both design 1 and design 2 at boot, so they can
// be swapped live with LEFT/RIGHT). Each call creates its own fresh set of
// label objects, so a single static pointer here would just get
// overwritten by the second call, silently orphaning the first design's
// widgets (they'd stay on screen but never update again). Small fixed
// arrays - one slot per design - so every setter below updates all of them.
constexpr int kMaxInstances = 3;  // dash A, dash B, dash A AC split

lv_obj_t *s_wifi_label[kMaxInstances] = {};
lv_obj_t *s_wifi_icon[kMaxInstances] = {};
lv_obj_t *s_heater_icon[kMaxInstances] = {};  // shown while heater use is on
lv_obj_t *s_weather_label[kMaxInstances] = {};
lv_obj_t *s_time_label[kMaxInstances] = {};
lv_obj_t *s_filter_label[kMaxInstances] = {};
int s_topBarCount = 0;

lv_obj_t *s_pm25_val[kMaxInstances] = {};
lv_obj_t *s_pm10_val[kMaxInstances] = {};
lv_obj_t *s_co2_val[kMaxInstances] = {};
lv_obj_t *s_tvoc_val[kMaxInstances] = {};
lv_obj_t *s_co_val[kMaxInstances] = {};
lv_obj_t *s_temp_val[kMaxInstances] = {};
lv_obj_t *s_hum_val[kMaxInstances] = {};
int s_bottomBarCount = 0;

// ---- style helpers (plain / row / label shared: ui_widgets.h) ----

using ui_widgets::make_plain;
using ui_widgets::make_row;
using ui_widgets::make_label;

// ---- bottom sensor strip -------------------------------------------------

lv_obj_t *build_stat_card(lv_obj_t *parent, lv_obj_t *(*icon_fn)(lv_obj_t *, lv_coord_t, lv_color_t),
                           const char *label, const char *value, const char *unit, lv_obj_t **out_value,
                           lv_obj_t **out_unit = nullptr, bool compact_value = false) {
  lv_obj_t *card = make_plain(parent);
  lv_obj_set_size(card, LV_PCT(100), LV_PCT(100));
  lv_obj_set_flex_grow(card, 1);
  lv_obj_set_style_bg_color(card, c(CARD_BG_ALT), 0);
  lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(card, 12, 0);
  lv_obj_set_style_clip_corner(card, true, 0);
  lv_obj_set_style_border_width(card, 1, 0);
  lv_obj_set_style_border_color(card, c(BORDER), 0);
  elevate(card);
  lv_obj_set_style_pad_all(card, 6, 0);
  lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(card, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(card, 4, 0);

  lv_obj_t *top = make_row(card, LV_PCT(100), LV_SIZE_CONTENT, 4);
  lv_obj_set_flex_align(top, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  if (icon_fn) icon_fn(top, 15, c(TEXT_SECONDARY));
  make_label(top, label, &ui_font_xs, TEXT_SECONDARY);

  lv_obj_t *values = make_plain(card);
  lv_obj_set_width(values, LV_PCT(100));
  lv_obj_set_height(values, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(values, compact_value ? LV_FLEX_FLOW_COLUMN : LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(values, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(values, 0, 0);
  lv_obj_set_style_pad_column(values, 3, 0);

  const lv_font_t *value_font = compact_value ? &ui_font_sm : &ui_font_md;
  lv_obj_t *val = make_label(values, value, value_font, TEXT_PRIMARY);
  lv_label_set_long_mode(val, LV_LABEL_LONG_CLIP);
  if (unit && unit[0]) {
    const lv_font_t *unit_font = compact_value ? value_font : &ui_font_xs;
    uint32_t unit_color = compact_value ? TEXT_PRIMARY : TEXT_DIM;
    lv_obj_t *unit_lbl = make_label(values, unit, unit_font, unit_color);
    if (out_unit) *out_unit = unit_lbl;
  }
  if (out_value) *out_value = val;

  return card;
}

// Temp / Hum card: "24.5" with a small raised "°C", "48%" below it.
void build_temp_card(lv_obj_t *parent, lv_obj_t **out_temp, lv_obj_t **out_hum) {
  lv_obj_t *card = build_stat_card(parent, ui_icons::thermo, "Temp / Hum:", "", nullptr, nullptr, nullptr, true);
  lv_obj_t *values = lv_obj_get_child(card, 1);
  lv_obj_clean(values);
  lv_obj_t *tRow = make_row(values, LV_SIZE_CONTENT, LV_SIZE_CONTENT, 1);
  lv_obj_set_flex_align(tRow, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
  *out_temp = make_label(tRow, "--", &ui_font_sm, TEXT_PRIMARY);
  make_label(tRow, "°C", &ui_font_tiny, TEXT_PRIMARY);  // on the top of the value
  *out_hum = make_label(values, "--", &ui_font_sm, TEXT_PRIMARY);
}

} // namespace

void reset() {
  s_topBarCount = 0;
  s_bottomBarCount = 0;
}

lv_obj_t *build_top_bar(lv_obj_t *parent) {
  int idx = (s_topBarCount < kMaxInstances) ? s_topBarCount++ : kMaxInstances - 1;

  lv_obj_t *bar = make_plain(parent);
  lv_obj_set_size(bar, LV_PCT(100), 52);
  lv_obj_set_style_bg_color(bar, c(CARD_BG), 0);
  lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(bar, 14, 0);
  lv_obj_set_style_border_width(bar, 1, 0);
  lv_obj_set_style_border_color(bar, c(BORDER), 0);
  elevate(bar);
  lv_obj_set_style_pad_hor(bar, 18, 0);
  lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

  // Wi-Fi state
  lv_obj_t *g1 = make_row(bar, LV_SIZE_CONTENT, LV_PCT(100), 6);
  s_wifi_icon[idx] = ui_icons::wifi(g1, 20, c(TEXT_PRIMARY));
  s_wifi_label[idx] = make_label(g1, tr("미연결", "Not connected"), &ui_font_sm, TEXT_SECONDARY);
  s_heater_icon[idx] = ui_icons::thermo(g1, 20, c(HEATER_ON));
  lv_obj_add_flag(s_heater_icon[idx], LV_OBJ_FLAG_HIDDEN);

  // Weather
  lv_obj_t *g2 = make_row(bar, LV_SIZE_CONTENT, LV_PCT(100), 6);
  ui_icons::sun(g2, 20, c(WARN));
  s_weather_label[idx] = make_label(g2, "--", &ui_font_sm, TEXT_SECONDARY);

  // Clock (date + time text only — no icon)
  s_time_label[idx] = make_label(bar, "--", &ui_font_sm, TEXT_SECONDARY);

  // Filter status
  s_filter_label[idx] = make_label(bar, tr("필터 정상", "Filter OK"), &ui_font_sm, GOOD);

  return bar;
}

lv_obj_t *build_bottom_bar(lv_obj_t *parent) {
  int idx = (s_bottomBarCount < kMaxInstances) ? s_bottomBarCount++ : kMaxInstances - 1;

  lv_obj_t *bar = make_row(parent, LV_PCT(100), 110, 8);

  build_stat_card(bar, ui_icons::dust, "PM2.5:", "--", "µg/m³", &s_pm25_val[idx]);
  build_stat_card(bar, ui_icons::dust, "PM10:", "--", "µg/m³", &s_pm10_val[idx]);
  build_stat_card(bar, ui_icons::cloud, "CO₂:", "--", "ppm", &s_co2_val[idx]);
  build_stat_card(bar, nullptr, "TVOC:", "--", "ppb", &s_tvoc_val[idx]);
  build_stat_card(bar, ui_icons::gasring, "CO:", "--", "ppm", &s_co_val[idx]);
  build_temp_card(bar, &s_temp_val[idx], &s_hum_val[idx]);

  return bar;
}

// ---- live-data setters (main.cpp) ----

void set_heater(bool on, bool running) {
  for (int i = 0; i < s_topBarCount; i++) {
    if (!s_heater_icon[i]) continue;
    if (on || running) lv_obj_clear_flag(s_heater_icon[i], LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_heater_icon[i], LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_opa(s_heater_icon[i], running ? LV_OPA_COVER : LV_OPA_40, 0);
  }
}

void set_wifi_connected(bool connected) {
  for (int i = 0; i < s_topBarCount; i++) {
    if (s_wifi_icon[i]) lv_obj_set_style_opa(s_wifi_icon[i], connected ? LV_OPA_COVER : LV_OPA_40, 0);
    if (s_wifi_label[i]) {
      lv_label_set_text(s_wifi_label[i], connected ? tr("연결됨", "Connected") : tr("미연결", "Not connected"));
      lv_obj_set_style_text_color(s_wifi_label[i], c(connected ? TEXT_PRIMARY : TEXT_SECONDARY), 0);
    }
  }
}

void set_weather(const char *summary, float outdoor_c) {
  char buf[32];
  snprintf(buf, sizeof(buf), "%s %.0f°C", summary, outdoor_c);
  for (int i = 0; i < s_topBarCount; i++) {
    if (s_weather_label[i]) lv_label_set_text(s_weather_label[i], buf);
  }
}

void set_time(int year, int month, int day, int hour24, int minute) {
  char buf[32];
  ui_format::datetime(buf, sizeof(buf), year, month, day, hour24, minute);
  for (int i = 0; i < s_topBarCount; i++) {
    if (s_time_label[i]) lv_label_set_text(s_time_label[i], buf);
  }
}

void set_filter_status(const char *text, bool ok) {
  for (int i = 0; i < s_topBarCount; i++) {
    if (!s_filter_label[i]) continue;
    lv_label_set_text(s_filter_label[i], text);
    lv_obj_set_style_text_color(s_filter_label[i], c(ok ? GOOD : DANGER), 0);
  }
}

void set_pm25(float ug_m3) {
  char buf[12];
  snprintf(buf, sizeof(buf), "%.0f", ug_m3);
  for (int i = 0; i < s_bottomBarCount; i++) {
    if (s_pm25_val[i]) lv_label_set_text(s_pm25_val[i], buf);
  }
}

void set_pm10(float ug_m3) {
  char buf[12];
  snprintf(buf, sizeof(buf), "%.0f", ug_m3);
  for (int i = 0; i < s_bottomBarCount; i++) {
    if (s_pm10_val[i]) lv_label_set_text(s_pm10_val[i], buf);
  }
}

void set_co2(int ppm) {
  char buf[12];
  snprintf(buf, sizeof(buf), "%d", ppm);
  for (int i = 0; i < s_bottomBarCount; i++) {
    if (s_co2_val[i]) lv_label_set_text(s_co2_val[i], buf);
  }
}

void set_tvoc(int ppb) {
  char buf[12];
  if (ppb < 0) snprintf(buf, sizeof(buf), "--");
  else snprintf(buf, sizeof(buf), "%d", ppb);
  for (int i = 0; i < s_bottomBarCount; i++) {
    if (s_tvoc_val[i]) lv_label_set_text(s_tvoc_val[i], buf);
  }
}

void set_co(int ppm) {
  char buf[12];
  if (ppm < 0) snprintf(buf, sizeof(buf), "--");
  else snprintf(buf, sizeof(buf), "%d", ppm);
  for (int i = 0; i < s_bottomBarCount; i++) {
    if (s_co_val[i]) lv_label_set_text(s_co_val[i], buf);
  }
}

void set_temp_humidity(float temp_c, int humidity_pct) {
  char tbuf[12];
  snprintf(tbuf, sizeof(tbuf), "%.1f", temp_c);  // "°C" is its own raised label
  char hbuf[8];
  snprintf(hbuf, sizeof(hbuf), "%d%%", humidity_pct);
  for (int i = 0; i < s_bottomBarCount; i++) {
    if (s_temp_val[i]) lv_label_set_text(s_temp_val[i], tbuf);
    if (s_hum_val[i]) lv_label_set_text(s_hum_val[i], hbuf);
  }
}

} // namespace ui_dashboard_chrome
