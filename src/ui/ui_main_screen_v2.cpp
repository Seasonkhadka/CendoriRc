#include "ui_main_screen_v2.h"
#include "ui_dashboard_chrome.h"
#include "ui_theme.h"
#include "ui_widgets.h"
#include "ui_icons.h"
#include "fonts/ui_fonts.h"
#include "ui_lang.h"
#include "ui_fan_fill.h"
#include "ui_format.h"
#include "ui_ai_panel.h"

#include <math.h>
#include <stdio.h>

using namespace ui_theme;
using ui_lang::tr;

namespace ui_main_screen_v2 {

namespace {

lv_obj_t *s_reservation_label = nullptr;
lv_obj_t *s_resv_row = nullptr;  // invisible while no timer is set

// ---- widgets the setter API below needs to reach again later ----------
lv_obj_t *s_tooltip_temp_label = nullptr;
lv_obj_t *s_tooltip_rh_label = nullptr;
lv_obj_t *s_mode_badge_label = nullptr;
ui_ai_panel::Panel s_ai;  // AI mode: forecast panel beside the fan meters
lv_obj_t *s_aqi_num_label = nullptr;
lv_obj_t *s_aqi_status_label = nullptr;
lv_obj_t *s_trend_dot = nullptr;

lv_obj_t *s_fan_zone[2][3] = {};  // [급기, 배기][약, 중, 강] vertical bars, 약 at the bottom
int s_fan_level = 0;              // 0-3
int s_fan_vsp[2] = {};            // 급기, 배기 in 0.05 V units (0 = fan not running)
lv_obj_t *s_fan_level_labels[3] = {};  // 0 약, 1 중, 2 강
lv_obj_t *s_lock_icon = nullptr;  // under the 급기 / 배기 labels, visible while locked
lv_obj_t *s_fan_diag = nullptr;   // English: 2 mm left, but not while the AI table is shown

// ---- style helpers (plain / row / label shared: ui_widgets.h) ----

using ui_widgets::make_plain;
using ui_widgets::make_row;
using ui_widgets::make_label;

lv_obj_t *make_card(lv_obj_t *parent, uint32_t bg) {
  lv_obj_t *card = make_plain(parent);
  lv_obj_set_style_bg_color(card, c(bg), 0);
  lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(card, 16, 0);
  lv_obj_set_style_border_width(card, 1, 0);
  lv_obj_set_style_border_color(card, c(BORDER), 0);
  elevate(card);
  return card;
}

// ---- AQI trend-chart card ------------------------------------------

constexpr int kSamples = 49; // one AQI average per 30 min over 24 h + now (rc/AqiTrend)
constexpr lv_coord_t kPlotW = 350;
lv_obj_t *s_trend_fill[kSamples] = {};      // fill columns, recoloured by AQI level
lv_obj_t *s_trend_line[kSamples - 1] = {};  // stroke segments
constexpr lv_coord_t kPlotH = 206; // fits the 300px card (shared with
                                    // design 1) alongside the header and
                                    // axis-label rows - see build_trend_card

int s_trend_val[kSamples];        // AQI per point, -1 = no reading (set_trend)
bool s_trend_init = false;
lv_obj_t *s_axis_label[5] = {};   // x axis: 24 h ago ... now

lv_obj_t *s_trend_card = nullptr;
lv_obj_t *s_home_row = nullptr;   // dashboard B's middle row
lv_obj_t *s_trend_bubble = nullptr;
lv_point_t *s_trend_pts[kSamples - 1] = {};

// Places the curve, fill, marker and tooltip for a plot of width plotW
// (350 at home on dashboard B, narrower when docked in the AC dashboard).
void layout_trend(lv_coord_t plotW) {
  if (!s_trend_init) {
    for (int i = 0; i < kSamples; i++) s_trend_val[i] = -1;
    s_trend_init = true;
  }
  // y scale: 0 .. the highest reading rounded up to 50 (at least 100)
  int top = 100;
  for (int v : s_trend_val)
    if (v > top) top = v;
  top = (top + 49) / 50 * 50;

  lv_coord_t xs[kSamples], ys[kSamples];
  for (int i = 0; i < kSamples; i++) {
    xs[i] = (lv_coord_t)((float)i * plotW / (kSamples - 1));
    const int v = s_trend_val[i] < 0 ? 0 : s_trend_val[i];
    ys[i] = kPlotH - (lv_coord_t)((int32_t)v * (kPlotH - 4) / top);
  }
  const lv_coord_t col_w = plotW / (kSamples - 1) + 2;
  for (int i = 0; i < kSamples; i++) {
    lv_obj_t *col = s_trend_fill[i];
    if (!col) continue;
    if (s_trend_val[i] < 0) {
      lv_obj_add_flag(col, LV_OBJ_FLAG_HIDDEN);
      continue;
    }
    lv_obj_clear_flag(col, LV_OBJ_FLAG_HIDDEN);
    lv_coord_t h = kPlotH - ys[i];
    if (h < 2) h = 2;
    lv_obj_set_size(col, col_w, h);
    lv_obj_set_pos(col, xs[i] - col_w / 2, kPlotH - h);
  }
  for (int i = 1; i < kSamples; i++) {
    lv_obj_t *seg = s_trend_line[i - 1];
    if (!seg || !s_trend_pts[i - 1]) continue;
    if (s_trend_val[i - 1] < 0 || s_trend_val[i] < 0) {  // a gap: no line across it
      lv_obj_add_flag(seg, LV_OBJ_FLAG_HIDDEN);
      continue;
    }
    lv_obj_clear_flag(seg, LV_OBJ_FLAG_HIDDEN);
    s_trend_pts[i - 1][0] = {xs[i - 1], ys[i - 1]};
    s_trend_pts[i - 1][1] = {xs[i], ys[i]};
    lv_line_set_points(seg, s_trend_pts[i - 1], 2);
  }
  // marker + bubble on the newest point that has a reading
  int last = kSamples - 1;
  while (last >= 0 && s_trend_val[last] < 0) last--;
  const bool any = last >= 0;
  if (s_trend_dot) {
    if (any) lv_obj_clear_flag(s_trend_dot, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_trend_dot, LV_OBJ_FLAG_HIDDEN);
  }
  const lv_coord_t ex = any ? xs[last] : plotW, ey = any ? ys[last] : kPlotH;
  if (s_trend_dot) lv_obj_set_pos(s_trend_dot, ex - 5, ey - 5);
  if (s_trend_bubble) {
    lv_coord_t by = ey - 62, bx = ex - 95;
    if (by < 0) by = 0;
    if (bx < 0) bx = 0;
    lv_obj_set_pos(s_trend_bubble, bx, by);
  }
  if (s_trend_dot) lv_obj_set_width(lv_obj_get_parent(s_trend_dot), plotW);
}

lv_coord_t s_plot_w = kPlotW;  // current plot width (narrower when docked)

void build_trend_card(lv_obj_t *parent) {
  lv_obj_t *card = make_card(parent, CARD_BG);
  s_trend_card = card;
  s_home_row = parent;
  lv_obj_set_size(card, LV_PCT(100), LV_PCT(100));
  lv_obj_set_flex_grow(card, 1);
  lv_obj_set_style_pad_all(card, 14, 0);
  lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(card, 8, 0);

  lv_obj_t *header = make_row(card, LV_PCT(100), 30, 6);
  lv_obj_set_flex_grow(header, 0);
  make_label(header, "AQI", &ui_font_md, TEXT_SECONDARY);
  s_aqi_num_label = make_label(header, "--", &ui_font_md, TEXT_PRIMARY);
  make_label(header, "/", &ui_font_md, TEXT_DIM);
  s_aqi_status_label = make_label(header, "-", &ui_font_md, AQI_NONE);

  lv_obj_t *plot = make_plain(card);
  lv_obj_set_size(plot, kPlotW, kPlotH);
  lv_obj_add_flag(plot, LV_OBJ_FLAG_OVERFLOW_VISIBLE); // tooltip may sit right at the top edge

  // Gradient-filled area under the curve: one thin column per sample,
  // fading from accent cyan at the curve down to the card's own
  // background colour - LVGL gradients only interpolate colour (not
  // opacity), so blending to the card's bg colour is what makes the
  // bottom read as "fading away" instead of a hard-edged rectangle.
  for (int i = 0; i < kSamples; i++) {
    lv_obj_t *col = lv_obj_create(plot);
    s_trend_fill[i] = col;
    lv_obj_remove_style_all(col);
    lv_obj_set_style_radius(col, 0, 0);
    lv_obj_set_style_bg_opa(col, LV_OPA_60, 0);
    lv_obj_set_style_bg_color(col, c(AQI_NONE), 0);
    lv_obj_set_style_bg_grad_color(col, c(CARD_BG), 0);
    lv_obj_set_style_bg_grad_dir(col, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_dither_mode(col, LV_DITHER_ORDERED, 0);  // no RGB565 banding
  }

  // The stroke line itself, drawn as short segments on top of the fill.
  for (int i = 1; i < kSamples; i++) {
    if (!s_trend_pts[i - 1]) s_trend_pts[i - 1] = new lv_point_t[2]();  // kept for the program's life
    lv_obj_t *seg = lv_line_create(plot);
    s_trend_line[i - 1] = seg;
    lv_obj_set_style_line_width(seg, 3, 0);
    lv_obj_set_style_line_color(seg, c(AQI_NONE), 0);
    lv_obj_set_style_line_rounded(seg, true, 0);
  }

  // Current-reading marker at the last sample.
  lv_obj_t *dot = lv_obj_create(plot);
  s_trend_dot = dot;
  lv_obj_remove_style_all(dot);
  lv_obj_set_size(dot, 10, 10);
  lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(dot, c(TEXT_PRIMARY), 0);
  lv_obj_set_style_border_width(dot, 2, 0);
  lv_obj_set_style_border_color(dot, c(AQI_NONE), 0);

  // Tooltip bubble showing the current reading.
  lv_obj_t *bubble = make_card(plot, CARD_BG_ALT);
  s_trend_bubble = bubble;
  lv_obj_set_size(bubble, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_style_pad_hor(bubble, 10, 0);
  lv_obj_set_style_pad_ver(bubble, 6, 0);
  lv_obj_set_flex_flow(bubble, LV_FLEX_FLOW_COLUMN);
  s_tooltip_temp_label = make_label(bubble, "--", &ui_font_sm, TEXT_PRIMARY);
  s_tooltip_rh_label = make_label(bubble, "--", &ui_font_xs, TEXT_SECONDARY);

  layout_trend(kPlotW);

  // X-axis hour labels.
  lv_obj_t *axis = make_row(card, LV_PCT(100), 18, 0);
  lv_obj_set_flex_grow(axis, 0);
  lv_obj_set_flex_align(axis, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  static const char *const kAgo[5] = {"-24h", "-18h", "-12h", "-6h", "Now"};
  for (int i = 0; i < 5; i++) s_axis_label[i] = make_label(axis, kAgo[i], &ui_font_xs, TEXT_DIM);
}

// ---- ventilation card with the fan zone meters ------------------------

constexpr lv_coord_t kBarW = 28;  // one fan's zone bar width

// Fills each fan's 약 / 중 / 강 bars (ui_fan_fill::zone) and highlights
// the current level label.
void style_fan_meter() {
  for (int f = 0; f < 2; f++) {
    for (int z = 0; z < 3; z++) {
      lv_obj_t *bar = s_fan_zone[f][z];
      if (!bar) continue;
      const int v = ui_fan_fill::zone(s_fan_level, s_fan_vsp[f], s_fan_vsp[1 - f], z);
      lv_bar_set_value(bar, v, LV_ANIM_OFF);
      lv_obj_set_style_bg_opa(bar, v > 0 ? LV_OPA_COVER : LV_OPA_TRANSP, LV_PART_INDICATOR);
    }
  }
  for (int i = 0; i < 3; i++) {
    lv_obj_t *l = s_fan_level_labels[i];
    if (!l) continue;
    const bool cur = (i + 1) == s_fan_level;
    lv_obj_set_style_text_color(l, c(cur ? ACCENT_CYAN : TEXT_SECONDARY), 0);
    lv_obj_set_style_text_font(l, cur ? &ui_font_sm : &ui_font_xs, 0);
  }
}

// One fan: 강 / 중 / 약 bars stacked (약 at the bottom), its name below.
void build_zone_stack(lv_obj_t *parent, int f, const char *tag, lv_coord_t h) {
  lv_obj_t *col = make_plain(parent);
  lv_obj_set_size(col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(col, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(col, 4, 0);
  lv_obj_t *stack = make_plain(col);
  lv_obj_set_size(stack, kBarW, h);
  lv_obj_set_flex_flow(stack, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(stack, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  for (int z = 2; z >= 0; z--) {
    lv_obj_t *bar = lv_bar_create(stack);
    lv_obj_remove_style_all(bar);
    lv_obj_set_size(bar, kBarW, (h - 2 * 6) / 3);  // taller than wide: fills bottom-up
    lv_bar_set_range(bar, 0, 100);
    lv_bar_set_value(bar, 0, LV_ANIM_OFF);
    lv_obj_set_style_radius(bar, 4, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(bar, c(TRACK), LV_PART_MAIN);
    lv_obj_set_style_radius(bar, 4, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(bar, c(ACCENT_CYAN), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(bar, LV_OPA_TRANSP, LV_PART_INDICATOR);
    s_fan_zone[f][z] = bar;
  }
  make_label(col, tag, &ui_font_xs, TEXT_SECONDARY);
}

lv_obj_t *build_fan_diagram(lv_obj_t *parent) {
  // meters, then the lock icon centred under the 급기 / 배기 names
  lv_obj_t *row = make_plain(parent);
  lv_obj_set_size(row, LV_PCT(100), LV_PCT(100));
  lv_obj_set_flex_grow(row, 1);
  lv_obj_set_flex_flow(row, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(row, 4, 0);

  lv_obj_t *meterRow = make_row(row, LV_SIZE_CONTENT, LV_SIZE_CONTENT, 8);
  lv_obj_set_flex_align(meterRow, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

  const lv_coord_t meterH = 156; // + the fan name below, fits the 300px card
                                  // alongside the badge pill and timer rows

  lv_obj_t *labels = make_plain(meterRow);
  lv_obj_set_size(labels, LV_SIZE_CONTENT, meterH);
  lv_obj_set_flex_flow(labels, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(labels, LV_FLEX_ALIGN_SPACE_AROUND, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER);
  s_fan_level_labels[2] = make_label(labels, tr("강", "High"), &ui_font_xs, TEXT_SECONDARY);
  s_fan_level_labels[1] = make_label(labels, tr("중", "Mid"), &ui_font_xs, TEXT_SECONDARY);
  s_fan_level_labels[0] = make_label(labels, tr("약", "Low"), &ui_font_xs, TEXT_SECONDARY);

  // The lock's parent is only as wide as the two fans: centred over the whole
  // meter row it would sit too far left, by half the 강 / 중 / 약 column.
  lv_obj_t *fans = make_plain(meterRow);
  lv_obj_set_size(fans, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(fans, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(fans, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(fans, 4, 0);
  lv_obj_t *stacks = make_row(fans, LV_SIZE_CONTENT, LV_SIZE_CONTENT, 8);
  lv_obj_set_flex_align(stacks, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
  build_zone_stack(stacks, 0, tr("급기", "Supply"), meterH);
  build_zone_stack(stacks, 1, tr("배기", "Exhaust"), meterH);
  style_fan_meter();

  s_lock_icon = ui_icons::lock(fans, 22, c(WARN));
  lv_obj_set_style_opa(s_lock_icon, LV_OPA_TRANSP, 0);  // set_lock()
  return row;
}

void build_ventilation_card(lv_obj_t *parent) {
  lv_obj_t *card = make_card(parent, CARD_BG);
  lv_obj_set_size(card, LV_PCT(100), LV_PCT(100));
  lv_obj_set_flex_grow(card, 1);
  lv_obj_set_style_pad_all(card, 14, 0);
  lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(card, 8, 0);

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

  // fan meters, and in AI mode the forecast panel beside them
  lv_obj_t *mid = make_row(card, LV_PCT(100), LV_PCT(100), 10);
  lv_obj_set_flex_grow(mid, 1);
  s_fan_diag = build_fan_diagram(mid);
  // English: High / Mid / Low push the bars right; 2 mm left (user 2026-12-22).
  // 5.0" 800x480: 2 mm = 15 px. Off while the AI table is beside the meters
  // (High / Low would clip into the card).
  if (ui_lang::en()) lv_obj_set_style_translate_x(s_fan_diag, -15, 0);

  lv_obj_t *resv = make_row(card, LV_PCT(100), 24, 6);
  lv_obj_set_flex_grow(resv, 0);
  lv_obj_set_flex_align(resv, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  ui_icons::clock(resv, 16, c(TEXT_SECONDARY));
  s_reservation_label = make_label(resv, "", &ui_font_sm, TEXT_SECONDARY);
  lv_obj_set_style_opa(resv, LV_OPA_TRANSP, 0);  // shown only while a timer is set
  s_resv_row = resv;

  ui_ai_panel::build(s_ai, mid, 190, LV_PCT(100));  // meters need ~145 px (English) of the 352
}

} // namespace

lv_obj_t *create(lv_obj_t *parent) {
  s_fan_diag = nullptr;
  lv_obj_t *root = make_plain(parent);
  lv_obj_set_size(root, LV_PCT(100), LV_PCT(100));
  lv_obj_set_style_bg_color(root, c(BG), 0);
  lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
  lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_all(root, 14, 0);
  lv_obj_set_style_pad_row(root, 10, 0);

  ui_dashboard_chrome::build_top_bar(root);

  lv_obj_t *mid_row = make_row(root, LV_PCT(100), 300, 12);
  build_trend_card(mid_row);
  build_ventilation_card(mid_row);

  ui_dashboard_chrome::build_bottom_bar(root);

  return root;
}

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
  // Graph follows the AQI level colour, same as the dashboard A ring.
  for (lv_obj_t *o : s_trend_fill)
    if (o) lv_obj_set_style_bg_color(o, c(color), 0);
  for (lv_obj_t *o : s_trend_line)
    if (o) lv_obj_set_style_line_color(o, c(color), 0);
  if (s_trend_dot) lv_obj_set_style_border_color(s_trend_dot, c(color), 0);
}

void set_indoor(float temp_c, int humidity_pct) {
  if (s_tooltip_temp_label) {
    char buf[16];
    snprintf(buf, sizeof(buf), "%.1f°C", temp_c);
    lv_label_set_text(s_tooltip_temp_label, buf);
  }
  if (s_tooltip_rh_label) {
    char buf[16];
    snprintf(buf, sizeof(buf), "%d%% RH", humidity_pct);
    lv_label_set_text(s_tooltip_rh_label, buf);
  }
}

void dock_trend_card(lv_obj_t *row, lv_coord_t width) {
  if (!s_trend_card || !s_home_row) return;
  lv_obj_t *const target = row ? row : s_home_row;
  if (lv_obj_get_parent(s_trend_card) != target) {
    lv_obj_set_parent(s_trend_card, target);
    lv_obj_move_to_index(s_trend_card, 0);
  }
  if (row) {
    lv_obj_set_flex_grow(s_trend_card, 0);
    lv_obj_set_size(s_trend_card, width, LV_PCT(100));
    s_plot_w = width - 28;  // card padding 14 + 14
    layout_trend(s_plot_w);
  } else {
    lv_obj_set_size(s_trend_card, LV_PCT(100), LV_PCT(100));
    lv_obj_set_flex_grow(s_trend_card, 1);
    s_plot_w = kPlotW;
    layout_trend(s_plot_w);
  }
}

void set_mode_badge(const char *text) {
  if (s_mode_badge_label) lv_label_set_text(s_mode_badge_label, text);
}

void set_fan_level(int level) {
  if (level < 0 || level > 3) return;
  s_fan_level = level;
  style_fan_meter();
}

void set_fan_vsp(int supply_units, int exhaust_units) {
  s_fan_vsp[0] = supply_units;
  s_fan_vsp[1] = exhaust_units;
  style_fan_meter();  // the meters only - no VSP text on the dashboard
}

void set_reservation(int type, int minutes) {
  ui_format::timer_row(s_resv_row, s_reservation_label, type, minutes);
}

void set_trend(const int values[], int count, int now_min_of_day) {
  for (int i = 0; i < kSamples; i++) {
    const int j = count - kSamples + i;  // right-align: the last value is now
    s_trend_val[i] = j >= 0 && j < count ? values[j] : -1;
  }
  s_trend_init = true;
  layout_trend(s_plot_w);
  // x axis: clock times when the clock is set, else hours ago
  static const char *const kAgo[5] = {"-24h", "-18h", "-12h", "-6h", "Now"};
  for (int i = 0; i < 5; i++) {
    if (!s_axis_label[i]) continue;
    if (now_min_of_day < 0) {
      lv_label_set_text(s_axis_label[i], kAgo[i]);
      continue;
    }
    const int m = ((now_min_of_day - (4 - i) * 360) % 1440 + 1440) % 1440;
    char buf[12];
    ui_format::clock(buf, sizeof(buf), m / 60, m % 60);
    lv_label_set_text(s_axis_label[i], buf);
  }
}

void set_ai_forecast(bool show, const bool valid[6], const float value[6], int accuracy_pct, bool ready) {
  ui_ai_panel::set(s_ai, show, valid, value, accuracy_pct, ready);
  if (s_fan_diag && ui_lang::en()) lv_obj_set_style_translate_x(s_fan_diag, show ? 0 : -15, 0);
}

// Lock icon under the 급기 / 배기 labels while the ERV is locked (잠금).
void set_lock(bool locked) {
  if (s_lock_icon) lv_obj_set_style_opa(s_lock_icon, locked ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
}

} // namespace ui_main_screen_v2
