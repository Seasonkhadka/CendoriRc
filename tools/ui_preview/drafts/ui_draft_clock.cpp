/*
 * Clock draft (simulator only, see ui_draft_clock.h).
 *
 * Same frame as 화면 4: top bar, left card, 냉난방 + 환기 cards on the right,
 * five sensor cards at the bottom. The left card holds the clock:
 *   - AQI chip on top (the AQI stays visible)
 *   - analog face: 60 ticks, 12 hour marks, hour + minute hands, no second hand
 *   - digits HH:MM:SS and the date below it
 * Values on the right / bottom are fixed sample values (like the other drafts).
 */
#include "ui_draft_clock.h"

#include <math.h>
#include <stdio.h>
#include <time.h>

#include "ui/fonts/ui_fonts.h"
#include "ui/ui_icons.h"
#include "ui/ui_lang.h"
#include "ui/ui_theme.h"

using namespace ui_theme;
using ui_lang::tr;

namespace ui_draft_clock {

namespace {

constexpr lv_coord_t W = 800;
constexpr lv_coord_t H = 480;
constexpr lv_coord_t kFace = 184;  // analog face diameter (digits fit under it)

lv_obj_t *s_scr = nullptr;
lv_obj_t *s_meter = nullptr;
lv_meter_indicator_t *s_hourHand = nullptr;
lv_meter_indicator_t *s_minHand = nullptr;
lv_obj_t *s_digits = nullptr;
lv_obj_t *s_date = nullptr;
int s_lastSec = -1;
int s_lastMin = -1;

lv_obj_t *box(lv_obj_t *p, lv_coord_t w, lv_coord_t h, uint32_t bg, lv_coord_t r, uint32_t bd, lv_coord_t bw) {
  lv_obj_t *o = lv_obj_create(p);
  lv_obj_remove_style_all(o);
  lv_obj_set_size(o, w, h);
  lv_obj_set_style_bg_color(o, c(bg), 0);
  lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(o, r, 0);
  if (bw > 0) {
    lv_obj_set_style_border_width(o, bw, 0);
    lv_obj_set_style_border_color(o, c(bd), 0);
  }
  lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
  return o;
}

lv_obj_t *lab(lv_obj_t *p, const char *t, const lv_font_t *f, uint32_t col) {
  lv_obj_t *l = lv_label_create(p);
  lv_label_set_text(l, t);
  lv_obj_set_style_text_font(l, f, 0);
  lv_obj_set_style_text_color(l, c(col), 0);
  return l;
}

lv_obj_t *card(lv_obj_t *p, lv_coord_t x, lv_coord_t y, lv_coord_t w, lv_coord_t h) {
  lv_obj_t *o = box(p, w, h, CARD_BG, 16, BORDER, 1);
  lv_obj_set_pos(o, x, y);
  return o;
}

void build_clock_card(lv_obj_t *root) {
  lv_obj_t *cd = card(root, 14, 76, 380, 300);

  // AQI chip: the AQI stays on screen
  lv_obj_t *aqi = lab(cd, "AQI 72", &ui_font_md, TEXT_PRIMARY);
  lv_obj_set_pos(aqi, 16, 12);
  lv_obj_t *lvl = lab(cd, tr("보통", "Moderate"), &ui_font_md, AQI_NORMAL);
  lv_obj_align_to(lvl, aqi, LV_ALIGN_OUT_RIGHT_MID, 8, 0);
  lv_obj_t *room = lab(cd, tr("실내 23.5°C · 44%", "Indoor 23.5°C · 44%"), &ui_font_xs, TEXT_SECONDARY);
  lv_obj_align(room, LV_ALIGN_TOP_RIGHT, -16, 18);

  // analog face (reference style): dark round face, 60 dash ticks at the rim
  // (grey, every 5th white and longer), numbers 1-12 inside them, thick white
  // hands with round ends, a red centre dot. No second hand.
  constexpr uint32_t kFaceBg = 0x1E2228;
  constexpr uint32_t kTickGrey = 0x5A6270;   // 1-minute ticks
  constexpr uint32_t kTickMajor = 0x9AA3AF;  // 5-minute ticks: softer than white
  constexpr uint32_t kHand = 0xB4BCC8;       // hands: softer than white (white hurt the eyes)
  constexpr uint32_t kRed = 0xE53935;
  // Layers: face (background + numbers) under the meter (ticks + hands), so
  // the hands pass over the numbers.
  lv_obj_t *face = box(cd, kFace, kFace, kFaceBg, LV_RADIUS_CIRCLE, 0, 0);
  lv_obj_align(face, LV_ALIGN_TOP_MID, 0, 40);
  s_meter = lv_meter_create(cd);
  lv_obj_remove_style(s_meter, nullptr, LV_PART_MAIN);
  lv_obj_set_size(s_meter, kFace, kFace);
  lv_obj_align(s_meter, LV_ALIGN_TOP_MID, 0, 40);
  lv_obj_set_style_bg_opa(s_meter, LV_OPA_TRANSP, 0);
  lv_obj_set_style_pad_all(s_meter, 6, 0);
  lv_obj_set_style_text_opa(s_meter, LV_OPA_TRANSP, LV_PART_TICKS);  // numbers are own labels
  lv_obj_set_style_line_rounded(s_meter, true, LV_PART_ITEMS);         // round hand ends

  lv_meter_scale_t *sc = lv_meter_add_scale(s_meter);
  lv_meter_set_scale_ticks(s_meter, sc, 61, 3, 9, c(kTickGrey));
  lv_meter_set_scale_major_ticks(s_meter, sc, 5, 4, 13, c(kTickMajor), 0);
  lv_meter_set_scale_range(s_meter, sc, 0, 60, 360, 270);

  // 1-12 inside the ticks
  const float r = kFace / 2.0f - 6 - 13 - 15;
  for (int h = 1; h <= 12; h++) {
    const float a = h * 30.0f * 3.14159265f / 180.0f;  // 0 = 12 o'clock, clockwise
    char t[4];
    snprintf(t, sizeof(t), "%d", h);
    lv_obj_t *n = lab(face, t, &ui_font_sm, TEXT_PRIMARY);
    lv_obj_align(n, LV_ALIGN_CENTER, (lv_coord_t)lroundf(r * sinf(a)), (lv_coord_t)lroundf(-r * cosf(a)));
  }

  s_hourHand = lv_meter_add_needle_line(s_meter, sc, 8, c(kHand), -36);
  s_minHand = lv_meter_add_needle_line(s_meter, sc, 6, c(kHand), -10);

  lv_obj_t *cap = box(s_meter, 14, 14, kRed, LV_RADIUS_CIRCLE, 0, 0);
  lv_obj_center(cap);
  lv_obj_t *dot = box(cap, 6, 6, kFaceBg, LV_RADIUS_CIRCLE, 0, 0);
  lv_obj_center(dot);

  // digits under the face
  s_digits = lab(cd, "--:--:--", &ui_font_xxl, TEXT_PRIMARY);
  lv_obj_align(s_digits, LV_ALIGN_BOTTOM_MID, 0, -26);
  s_date = lab(cd, "----/--/--", &ui_font_xs, TEXT_SECONDARY);
  lv_obj_align(s_date, LV_ALIGN_BOTTOM_MID, 0, -8);
}

void build_right(lv_obj_t *root) {
  // 냉난방 (sample values, same items as 화면 4)
  lv_obj_t *ac = card(root, 404, 76, 382, 146);
  lv_obj_t *t = lab(ac, tr("냉난방", "A/C"), &ui_font_xs, TEXT_DIM);
  lv_obj_set_pos(t, 16, 12);
  lv_obj_t *m = lab(ac, tr("<  자동 (AUTO)  >", "<  AUTO  >"), &ui_font_sm, TEXT_PRIMARY);
  lv_obj_align_to(m, t, LV_ALIGN_OUT_RIGHT_MID, 14, 0);
  lv_obj_t *set = lab(ac, "24.0", &ui_font_xxl, TEXT_PRIMARY);
  lv_obj_set_pos(set, 16, 44);
  lv_obj_t *u = lab(ac, "°C", &ui_font_sm, TEXT_SECONDARY);
  lv_obj_align_to(u, set, LV_ALIGN_OUT_RIGHT_BOTTOM, 6, -4);
  lv_obj_t *fanT = lab(ac, tr("바람세기  자동", "Fan speed  Auto"), &ui_font_xs, TEXT_SECONDARY);
  lv_obj_set_pos(fanT, 230, 56);
  lv_obj_t *in = lab(ac, tr("실내 23.2°C (에어컨 센서)", "Indoor 23.2°C (AC sensor)"), &ui_font_xs, TEXT_SECONDARY);
  lv_obj_set_pos(in, 16, 116);
  lv_obj_t *st = lab(ac, tr("운전 중", "Running"), &ui_font_xs, GOOD);
  lv_obj_align(st, LV_ALIGN_BOTTOM_RIGHT, -16, -10);

  // 환기
  lv_obj_t *v = card(root, 404, 230, 382, 146);
  lv_obj_t *vt = lab(v, tr("환기", "Vent"), &ui_font_xs, TEXT_DIM);
  lv_obj_set_pos(vt, 16, 12);
  lv_obj_t *vm = lab(v, tr("<  전열 모드  >", "<  Ventilation  >"), &ui_font_sm, TEXT_PRIMARY);
  lv_obj_align_to(vm, vt, LV_ALIGN_OUT_RIGHT_MID, 14, 0);
  lv_obj_t *ft = lab(v, tr("풍량", "Fan"), &ui_font_sm, TEXT_PRIMARY);
  lv_obj_set_pos(ft, 16, 56);
  for (int i = 0; i < 3; i++) {
    lv_obj_t *seg = box(v, 40, 10, i == 0 ? 0xE6F7FA : 0x3A4A62, 5, 0, 0);
    lv_obj_set_pos(seg, 70 + i * 46, 62);
  }
  lv_obj_t *lv = lab(v, tr("약", "Low"), &ui_font_sm, TEXT_PRIMARY);
  lv_obj_set_pos(lv, 214, 56);
  lv_obj_t *fl = lab(v, tr("필터 95%", "Filter 95%"), &ui_font_xs, GOOD);
  lv_obj_align(fl, LV_ALIGN_TOP_RIGHT, -16, 60);
}

void build_top(lv_obj_t *root) {
  lv_obj_t *bar = box(root, W - 28, 52, CARD_BG, 14, BORDER, 1);
  lv_obj_set_pos(bar, 14, 14);
  lv_obj_t *w = ui_icons::wifi(bar, 18, c(TEXT_PRIMARY));
  lv_obj_align(w, LV_ALIGN_LEFT_MID, 18, 0);
  lv_obj_t *s = lab(bar, tr("자동 24.0°C · 전열 모드", "Auto 24.0°C · Ventilation"), &ui_font_sm, TEXT_PRIMARY);
  lv_obj_align(s, LV_ALIGN_LEFT_MID, 46, 0);
  lv_obj_t *o = lab(bar, tr("외기 27°C", "Outdoor 27°C"), &ui_font_sm, TEXT_SECONDARY);
  lv_obj_align(o, LV_ALIGN_CENTER, 60, 0);
  lv_obj_t *f = lab(bar, tr("필터 정상", "Filter OK"), &ui_font_sm, GOOD);
  lv_obj_align(f, LV_ALIGN_RIGHT_MID, -18, 0);
}

void build_bottom(lv_obj_t *root) {
  static const char *const kName[5] = {"PM2.5:", "PM10:", "CO₂:", "TVOC:", "CO:"};
  static const char *const kVal[5] = {"14", "18", "620", "95", "2"};
  static const char *const kUnit[5] = {"µg/m³", "µg/m³", "ppm", "ppb", "ppm"};
  const lv_coord_t gap = 8, w = (W - 28 - 4 * gap) / 5;
  for (int i = 0; i < 5; i++) {
    lv_obj_t *cd = box(root, w, 80, 0x243246, 12, BORDER, 1);
    lv_obj_set_pos(cd, 14 + i * (w + gap), 386);
    lv_obj_t *n = lab(cd, kName[i], &ui_font_xs, TEXT_SECONDARY);
    lv_obj_align(n, LV_ALIGN_TOP_MID, 0, 12);
    lv_obj_t *v = lab(cd, kVal[i], &ui_font_md, TEXT_PRIMARY);
    lv_obj_align(v, LV_ALIGN_BOTTOM_MID, -14, -12);
    lv_obj_t *u = lab(cd, kUnit[i], &ui_font_xs, TEXT_DIM);
    lv_obj_align_to(u, v, LV_ALIGN_OUT_RIGHT_BOTTOM, 4, -2);
  }
}

}  // namespace

lv_obj_t *create(lv_obj_t *) {
  s_lastSec = s_lastMin = -1;
  s_scr = lv_obj_create(nullptr);
  lv_obj_remove_style_all(s_scr);
  lv_obj_set_size(s_scr, W, H);
  lv_obj_set_style_bg_color(s_scr, c(BG), 0);
  lv_obj_set_style_bg_opa(s_scr, LV_OPA_COVER, 0);
  lv_obj_clear_flag(s_scr, LV_OBJ_FLAG_SCROLLABLE);
  build_top(s_scr);
  build_clock_card(s_scr);
  build_right(s_scr);
  build_bottom(s_scr);
  tick();
  return s_scr;
}

void tick() {
  if (!s_scr || !s_meter) return;
  const time_t now = time(nullptr);
  const struct tm *t = localtime(&now);
  if (!t) return;
  if (t->tm_sec != s_lastSec) {  // digits: once a second, a small area
    s_lastSec = t->tm_sec;
    lv_label_set_text_fmt(s_digits, "%02d:%02d:%02d", t->tm_hour, t->tm_min, t->tm_sec);
  }
  if (t->tm_min != s_lastMin) {  // hands + date: once a minute
    s_lastMin = t->tm_min;
    lv_meter_set_indicator_value(s_meter, s_minHand, t->tm_min);
    lv_meter_set_indicator_value(s_meter, s_hourHand, (t->tm_hour % 12) * 5 + t->tm_min / 12);
    lv_label_set_text_fmt(s_date, "%04d/%02d/%02d", t->tm_year + 1900, t->tm_mon + 1, t->tm_mday);
  }
}

}  // namespace ui_draft_clock
