/*
 * Simulator-only bright remodeled-home drafts for the current main screens.
 * Palette: warm paper / ceramic white / charcoal type, restrained AQI green.
 * Motion: rotating AQI ring ticks, drifting airflow dots, pulsing fan bars.
 */
#include "ui_draft_home.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "ui/fonts/ui_fonts.h"
#include "ui/ui_icons.h"

namespace ui_draft_home {

namespace {

constexpr uint32_t C_BG     = 0xF4F1EA;  // warm paper wall
constexpr uint32_t C_CARD   = 0xFFFcf7;  // ceramic card
constexpr uint32_t C_INSET  = 0xEFEAE1;
constexpr uint32_t C_LINE   = 0xDDD6C8;
constexpr uint32_t C_TXT    = 0x2C2A26;
constexpr uint32_t C_TXT2   = 0x6B665C;
constexpr uint32_t C_TXT3   = 0x9A9488;
constexpr uint32_t C_TEAL   = 0x2F8F86;
constexpr uint32_t C_TEAL2  = 0xD7EFEA;
constexpr uint32_t C_AQI    = 0x2FBF8A;  // 보통
constexpr uint32_t C_GOLD   = 0xD4A017;
constexpr uint32_t C_FOCUS  = 0x2F8F86;

constexpr lv_coord_t W = 800;
constexpr lv_coord_t H = 480;

inline lv_color_t col(uint32_t hex) { return lv_color_hex(hex); }

lv_obj_t *box(lv_obj_t *p, lv_coord_t w, lv_coord_t h, uint32_t bg, lv_coord_t r = 18,
              uint32_t border = C_LINE, lv_coord_t bw = 1) {
  lv_obj_t *o = lv_obj_create(p);
  lv_obj_remove_style_all(o);
  lv_obj_set_size(o, w, h);
  lv_obj_set_style_bg_color(o, col(bg), 0);
  lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(o, r, 0);
  if (bw > 0) {
    lv_obj_set_style_border_width(o, bw, 0);
    lv_obj_set_style_border_color(o, col(border), 0);
  }
  lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
  return o;
}

lv_obj_t *lbl(lv_obj_t *p, const char *t, const lv_font_t *f, uint32_t c) {
  lv_obj_t *l = lv_label_create(p);
  lv_label_set_text(l, t);
  lv_obj_set_style_text_font(l, f, 0);
  lv_obj_set_style_text_color(l, col(c), 0);
  return l;
}

lv_obj_t *screen() {
  lv_obj_t *s = lv_obj_create(nullptr);
  lv_obj_remove_style_all(s);
  lv_obj_set_size(s, W, H);
  lv_obj_set_style_bg_color(s, col(C_BG), 0);
  lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);
  lv_obj_clear_flag(s, LV_OBJ_FLAG_SCROLLABLE);
  return s;
}

void top_bar(lv_obj_t *scr, const char *left_txt) {
  lv_obj_t *bar = box(scr, W - 28, 44, C_CARD, 14, C_LINE, 1);
  lv_obj_set_pos(bar, 14, 10);

  lv_obj_t *wf = box(bar, 118, 28, C_INSET, 14, 0, 0);
  lv_obj_set_pos(wf, 10, 8);
  lv_obj_t *wic = ui_icons::wifi(wf, 14, col(C_TXT));
  lv_obj_set_pos(wic, 10, 7);
  lv_obj_t *wl = lbl(wf, left_txt, &ui_font_xs, C_TXT);
  lv_obj_set_pos(wl, 30, 6);

  lv_obj_t *od = box(bar, 118, 28, C_INSET, 14, 0, 0);
  lv_obj_set_pos(od, 138, 8);
  lv_obj_t *sic = ui_icons::sun(od, 14, col(C_GOLD));
  lv_obj_set_pos(sic, 10, 7);
  lv_obj_t *ol = lbl(od, "맑음 22°C", &ui_font_xs, C_TXT);
  lv_obj_set_pos(ol, 30, 6);

  lv_obj_t *dt = lbl(bar, "2026/12/16  03:30 PM", &ui_font_xs, C_TXT2);
  lv_obj_align(dt, LV_ALIGN_CENTER, 20, 0);

  lv_obj_t *st = box(bar, 96, 28, C_TEAL2, 14, 0, 0);
  lv_obj_align(st, LV_ALIGN_RIGHT_MID, -10, 0);
  lv_obj_t *sl = lbl(st, "필터 정상", &ui_font_xs, C_TEAL);
  lv_obj_center(sl);
}

void sensors(lv_obj_t *scr, lv_coord_t y) {
  struct S { const char *k; const char *v; const char *u; };
  const S ss[5] = {
      {"PM2.5", "14", "µg/m³"}, {"PM10", "18", "µg/m³"},
      {"CO₂", "620", "ppm"},    {"TVOC", "95", "ppb"},
      {"CO", "2", "ppm"},
  };
  const lv_coord_t cw = 148, gap = 8;
  for (int i = 0; i < 5; i++) {
    lv_obj_t *c = box(scr, cw, 78, C_CARD, 16, C_LINE, 1);
    lv_obj_set_pos(c, 14 + i * (cw + gap), y);
    lv_obj_t *k = lbl(c, ss[i].k, &ui_font_tiny, C_TXT3);
    lv_obj_set_pos(k, 14, 10);
    lv_obj_t *v = lbl(c, ss[i].v, &ui_font_md, C_TXT);
    lv_obj_set_pos(v, 14, 34);
    lv_obj_t *u = lbl(c, ss[i].u, &ui_font_tiny, C_TXT3);
    lv_obj_align(u, LV_ALIGN_BOTTOM_RIGHT, -12, -12);
  }
}

lv_obj_t *arc_ring(lv_obj_t *p, lv_coord_t sz, uint16_t start, uint16_t end, uint32_t color, lv_coord_t w) {
  lv_obj_t *a = lv_arc_create(p);
  lv_obj_set_size(a, sz, sz);
  lv_arc_set_rotation(a, 135);
  lv_arc_set_bg_angles(a, 0, 270);
  lv_arc_set_angles(a, start, end);
  lv_obj_remove_style(a, nullptr, LV_PART_KNOB);
  lv_obj_clear_flag(a, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_arc_width(a, w, LV_PART_MAIN);
  lv_obj_set_style_arc_color(a, col(C_INSET), LV_PART_MAIN);
  lv_obj_set_style_arc_width(a, w, LV_PART_INDICATOR);
  lv_obj_set_style_arc_color(a, col(color), LV_PART_INDICATOR);
  lv_obj_set_style_arc_rounded(a, true, LV_PART_INDICATOR);
  return a;
}

// ---- motion particles -------------------------------------------------------
struct Dot {
  lv_obj_t *o = nullptr;
  int path = 0;  // 0 supply, 1 exhaust
  int phase = 0;
};
constexpr int kMaxDot = 18;
Dot s_dots[kMaxDot];
int s_ndot = 0;
int s_tick = 0;

lv_obj_t *s_keepRing = nullptr;
lv_obj_t *s_keepTick = nullptr;
lv_obj_t *s_flowRing = nullptr;
lv_obj_t *s_ventRing = nullptr;
lv_obj_t *s_keepFan[3] = {};
lv_obj_t *s_flowFan[3] = {};
lv_obj_t *s_ventSup[3] = {};
lv_obj_t *s_ventExh[3] = {};
lv_obj_t *s_keepAcFill = nullptr;
lv_obj_t *s_spark[8] = {};
int s_sparkN = 0;
int s_sparkCx = 0, s_sparkCy = 0, s_sparkR = 0;
lv_obj_t *s_sparkParent = nullptr;

void add_spark(lv_obj_t *parent, int cx, int cy, int r) {
  s_sparkParent = parent;
  s_sparkCx = cx;
  s_sparkCy = cy;
  s_sparkR = r;
  s_sparkN = 0;
  for (int i = 0; i < 8; i++) {
    s_spark[i] = box(parent, 8, 8, C_AQI, LV_RADIUS_CIRCLE, 0, 0);
    s_sparkN++;
  }
}

void add_dot(lv_obj_t *parent, int path, int phase, uint32_t color, int sz) {
  if (s_ndot >= kMaxDot) return;
  lv_obj_t *d = box(parent, sz, sz, color, LV_RADIUS_CIRCLE, 0, 0);
  s_dots[s_ndot++] = {d, path, phase};
}

void path_point(int path, int t, int *x, int *y) {
  static const int sup[][2] = {{28, 86}, {70, 70}, {118, 78}, {168, 108}, {214, 148}};
  static const int exh[][2] = {{228, 168}, {186, 188}, {140, 196}, {92, 214}, {48, 236}};
  const int (*p)[2] = path == 0 ? sup : exh;
  const int n = 4;
  if (t < 0) t = 0;
  if (t > 48) t = 48;
  const int seg = t * n / 48;
  const int local = (t * n) % 48;
  const int i = seg >= n ? n - 1 : seg;
  *x = p[i][0] + (p[i + 1][0] - p[i][0]) * local / 48;
  *y = p[i][1] + (p[i + 1][1] - p[i][1]) * local / 48;
}

void pulse_bars(lv_obj_t **bars, int n, int lit, int tick) {
  for (int i = 0; i < n; i++) {
    if (!bars[i]) continue;
    const bool on = i < lit;
    const lv_opa_t opa = on ? (lv_opa_t)(180 + ((tick / 3 + i * 8) % 40)) : LV_OPA_40;
    lv_obj_set_style_bg_color(bars[i], col(on ? C_TEAL : C_LINE), 0);
    lv_obj_set_style_bg_opa(bars[i], opa, 0);
  }
}

// ============================================================================
//  KEEP: current 화면 4 structure, bright remodeled-home skin + motion
// ============================================================================
lv_obj_t *s_keep = nullptr;

void build_keep() {
  s_keep = screen();
  top_bar(s_keep, "자동 24.0°C");

  lv_obj_t *left = box(s_keep, 292, 286, C_CARD, 20, C_LINE, 1);
  lv_obj_set_pos(left, 14, 64);

  lv_obj_t *aq = lbl(left, "AQI 72", &ui_font_md, C_TXT);
  lv_obj_set_pos(aq, 18, 16);
  lv_obj_t *st = lbl(left, "보통", &ui_font_sm, C_AQI);
  lv_obj_set_pos(st, 108, 20);

  s_keepRing = arc_ring(left, 196, 0, 150, C_AQI, 10);
  lv_obj_align(s_keepRing, LV_ALIGN_TOP_MID, 0, 52);

  s_keepTick = arc_ring(left, 214, 0, 22, C_TEAL, 4);
  lv_obj_align(s_keepTick, LV_ALIGN_TOP_MID, 0, 43);
  lv_obj_set_style_arc_opa(s_keepTick, LV_OPA_0, LV_PART_MAIN);
  add_spark(left, 146, 150, 93);

  lv_obj_t *tv = lbl(left, "23.5", &ui_font_hero, C_TXT);
  lv_obj_align(tv, LV_ALIGN_TOP_MID, -10, 112);
  lv_obj_t *tu = lbl(left, "°C", &ui_font_md, C_TXT2);
  lv_obj_align(tu, LV_ALIGN_TOP_MID, 48, 132);

  lv_obj_t *rh = box(left, 92, 26, C_INSET, 13, 0, 0);
  lv_obj_align(rh, LV_ALIGN_BOTTOM_MID, 0, -16);
  lv_obj_t *rl = lbl(rh, "습도 44%", &ui_font_xs, C_TXT2);
  lv_obj_center(rl);

  // Right AC card
  lv_obj_t *ac = box(s_keep, 472, 138, C_CARD, 20, C_LINE, 1);
  lv_obj_set_pos(ac, 314, 64);
  lv_obj_t *ah = lbl(ac, "냉난방", &ui_font_xs, C_TXT3);
  lv_obj_set_pos(ah, 18, 14);
  lv_obj_t *am = lbl(ac, "자동", &ui_font_sm, C_TEAL);
  lv_obj_set_pos(am, 72, 12);
  lv_obj_t *at = lbl(ac, "24.0", &ui_font_xxl, C_TXT);
  lv_obj_set_pos(at, 18, 48);
  lv_obj_t *au = lbl(ac, "°C", &ui_font_md, C_TXT2);
  lv_obj_set_pos(au, 108, 60);

  lv_obj_t *fn = lbl(ac, "바람세기", &ui_font_tiny, C_TXT3);
  lv_obj_set_pos(fn, 250, 18);
  lv_obj_t *track = box(ac, 198, 10, C_INSET, 5, 0, 0);
  lv_obj_set_pos(track, 250, 48);
  s_keepAcFill = box(track, 132, 10, C_TEAL, 5, 0, 0);
  lv_obj_set_pos(s_keepAcFill, 0, 0);
  lv_obj_t *fv = lbl(ac, "자동", &ui_font_xs, C_TXT2);
  lv_obj_set_pos(fv, 250, 66);

  lv_obj_t *as = lbl(ac, "실내 23.2°C", &ui_font_tiny, C_TXT3);
  lv_obj_set_pos(as, 18, 108);
  lv_obj_t *ar = lbl(ac, "운전 중", &ui_font_tiny, C_TEAL);
  lv_obj_align(ar, LV_ALIGN_BOTTOM_RIGHT, -18, -12);

  // Right vent card
  lv_obj_t *vt = box(s_keep, 472, 138, C_CARD, 20, C_LINE, 1);
  lv_obj_set_pos(vt, 314, 212);
  lv_obj_t *vh = lbl(vt, "환기", &ui_font_xs, C_TXT3);
  lv_obj_set_pos(vh, 18, 14);
  lv_obj_t *vm = lbl(vt, "전열", &ui_font_sm, C_TEAL);
  lv_obj_set_pos(vm, 64, 12);
  lv_obj_t *vf = lbl(vt, "풍량", &ui_font_xs, C_TXT2);
  lv_obj_set_pos(vf, 18, 62);
  for (int i = 0; i < 3; i++) {
    s_keepFan[i] = box(vt, 52, 12, C_TEAL, 6, 0, 0);
    lv_obj_set_pos(s_keepFan[i], 70 + i * 60, 66);
  }
  lv_obj_t *vl = lbl(vt, "약", &ui_font_sm, C_TXT);
  lv_obj_set_pos(vl, 256, 58);
  lv_obj_t *fp = lbl(vt, "필터 95%", &ui_font_xs, C_TEAL);
  lv_obj_align(fp, LV_ALIGN_BOTTOM_RIGHT, -18, -16);

  sensors(s_keep, 388);
}

// ============================================================================
//  FLOW: new layout — indoor hero + airflow motion stage + controls
// ============================================================================
lv_obj_t *s_flow = nullptr;

void build_flow() {
  s_flow = screen();
  top_bar(s_flow, "연결됨");

  // Left indoor hero
  lv_obj_t *hero = box(s_flow, 248, 292, C_CARD, 22, C_LINE, 1);
  lv_obj_set_pos(hero, 14, 64);
  lv_obj_t *aq = lbl(hero, "AQI 72   보통", &ui_font_sm, C_AQI);
  lv_obj_set_pos(aq, 18, 16);

  s_flowRing = arc_ring(hero, 176, 0, 150, C_AQI, 9);
  lv_obj_align(s_flowRing, LV_ALIGN_TOP_MID, 0, 48);
  if (s_sparkN == 0) add_spark(hero, 124, 136, 83);

  lv_obj_t *tv = lbl(hero, "23.5", &ui_font_hero, C_TXT);
  lv_obj_align(tv, LV_ALIGN_TOP_MID, -8, 96);
  lv_obj_t *tu = lbl(hero, "°C", &ui_font_sm, C_TXT2);
  lv_obj_align(tu, LV_ALIGN_TOP_MID, 46, 118);
  lv_obj_t *rh = lbl(hero, "습도 44%", &ui_font_xs, C_TXT2);
  lv_obj_align(rh, LV_ALIGN_TOP_MID, 0, 168);

  lv_obj_t *out = lbl(hero, "실내", &ui_font_tiny, C_TXT3);
  lv_obj_align(out, LV_ALIGN_BOTTOM_MID, 0, -16);

  // Center airflow stage
  lv_obj_t *stage = box(s_flow, 268, 292, C_CARD, 22, C_LINE, 1);
  lv_obj_set_pos(stage, 272, 64);
  lv_obj_t *sh = lbl(stage, "전열", &ui_font_sm, C_TEAL);
  lv_obj_set_pos(sh, 18, 14);
  lv_obj_t *ss = lbl(stage, "급기", &ui_font_xs, C_TEAL);
  lv_obj_set_pos(ss, 18, 52);
  lv_obj_t *se = lbl(stage, "배기", &ui_font_xs, C_GOLD);
  lv_obj_set_pos(se, 214, 228);

  static lv_point_t kSup[] = {{28, 86}, {70, 70}, {118, 78}, {168, 108}, {214, 148}};
  static lv_point_t kExh[] = {{228, 168}, {186, 188}, {140, 196}, {92, 214}, {48, 236}};
  lv_obj_t *ls = lv_line_create(stage);
  lv_line_set_points(ls, kSup, 5);
  lv_obj_set_style_line_width(ls, 3, 0);
  lv_obj_set_style_line_color(ls, col(C_TEAL), 0);
  lv_obj_set_style_line_rounded(ls, true, 0);
  lv_obj_set_style_line_opa(ls, LV_OPA_50, 0);
  lv_obj_t *le = lv_line_create(stage);
  lv_line_set_points(le, kExh, 5);
  lv_obj_set_style_line_width(le, 3, 0);
  lv_obj_set_style_line_color(le, col(C_GOLD), 0);
  lv_obj_set_style_line_rounded(le, true, 0);
  lv_obj_set_style_line_opa(le, LV_OPA_50, 0);

  for (int i = 0; i < 6; i++) add_dot(stage, 0, i * 8, C_TEAL, 8);
  for (int i = 0; i < 6; i++) add_dot(stage, 1, 20 + i * 8, C_GOLD, 8);
  lv_obj_t *fanl = lbl(stage, "풍량  약", &ui_font_xs, C_TXT);
  lv_obj_align(fanl, LV_ALIGN_BOTTOM_MID, 0, -18);

  // Right stacked controls (same firmware text)
  lv_obj_t *ac = box(s_flow, 232, 140, C_CARD, 20, C_LINE, 1);
  lv_obj_set_pos(ac, 550, 64);
  lv_obj_t *ah = lbl(ac, "냉난방", &ui_font_xs, C_TXT3);
  lv_obj_set_pos(ah, 16, 12);
  lv_obj_t *am = lbl(ac, "자동", &ui_font_sm, C_TEAL);
  lv_obj_align(am, LV_ALIGN_TOP_RIGHT, -16, 10);
  lv_obj_t *at = lbl(ac, "24.0°C", &ui_font_xxl, C_TXT);
  lv_obj_set_pos(at, 16, 46);
  lv_obj_t *af = lbl(ac, "바람  자동", &ui_font_xs, C_TXT2);
  lv_obj_set_pos(af, 16, 100);
  lv_obj_t *ar = lbl(ac, "운전 중", &ui_font_tiny, C_TEAL);
  lv_obj_align(ar, LV_ALIGN_BOTTOM_RIGHT, -16, -12);

  lv_obj_t *vt = box(s_flow, 232, 140, C_CARD, 20, C_LINE, 1);
  lv_obj_set_pos(vt, 550, 216);
  lv_obj_t *vh = lbl(vt, "환기", &ui_font_xs, C_TXT3);
  lv_obj_set_pos(vh, 16, 12);
  lv_obj_t *vm = lbl(vt, "전열", &ui_font_sm, C_TEAL);
  lv_obj_align(vm, LV_ALIGN_TOP_RIGHT, -16, 10);
  lv_obj_t *vf = lbl(vt, "풍량", &ui_font_xs, C_TXT2);
  lv_obj_set_pos(vf, 16, 58);
  for (int i = 0; i < 3; i++) {
    s_flowFan[i] = box(vt, 40, 10, C_TEAL, 5, 0, 0);
    lv_obj_set_pos(s_flowFan[i], 58 + i * 46, 64);
  }
  lv_obj_t *vl = lbl(vt, "약", &ui_font_sm, C_TXT);
  lv_obj_set_pos(vl, 16, 96);
  lv_obj_t *fp = lbl(vt, "필터 95%", &ui_font_xs, C_TEAL);
  lv_obj_align(fp, LV_ALIGN_BOTTOM_RIGHT, -16, -14);

  sensors(s_flow, 388);
}

// ============================================================================
//  VENT: new layout for AC-off 화면 1 text (급기 / 배기 rings)
// ============================================================================
lv_obj_t *s_vent = nullptr;

void fan_col(lv_obj_t *card, const char *name, lv_obj_t **bars, int x) {
  lv_obj_t *n = lbl(card, name, &ui_font_sm, C_TXT);
  lv_obj_set_pos(n, x + 22, 52);
  static const char *lvls[3] = {"약", "중", "강"};
  for (int i = 0; i < 3; i++) {
    bars[2 - i] = box(card, 88, 22, C_INSET, 8, 0, 0);
    lv_obj_set_pos(bars[2 - i], x, 78 + i * 40);
    lv_obj_t *lb = lbl(card, lvls[2 - i], &ui_font_xs, C_TXT3);
    lv_obj_set_pos(lb, x + 98, 80 + i * 40);
  }
}

void build_vent() {
  s_vent = screen();
  top_bar(s_vent, "연결됨");

  lv_obj_t *left = box(s_vent, 292, 286, C_CARD, 20, C_LINE, 1);
  lv_obj_set_pos(left, 14, 64);
  lv_obj_t *aq = lbl(left, "AQI 72", &ui_font_md, C_TXT);
  lv_obj_set_pos(aq, 18, 16);
  lv_obj_t *st = lbl(left, "보통", &ui_font_sm, C_AQI);
  lv_obj_set_pos(st, 108, 20);
  s_ventRing = arc_ring(left, 176, 0, 150, C_AQI, 10);
  lv_obj_align(s_ventRing, LV_ALIGN_TOP_MID, 0, 50);
  lv_obj_t *tv = lbl(left, "23.5", &ui_font_hero, C_TXT);
  lv_obj_align(tv, LV_ALIGN_TOP_MID, -10, 112);
  lv_obj_t *tu = lbl(left, "°C", &ui_font_md, C_TXT2);
  lv_obj_align(tu, LV_ALIGN_TOP_MID, 48, 132);
  lv_obj_t *rhBox = box(left, 92, 26, C_INSET, 13, 0, 0);
  lv_obj_align(rhBox, LV_ALIGN_BOTTOM_MID, 0, -14);
  lv_obj_t *rh = lbl(rhBox, "습도 44%", &ui_font_xs, C_TXT2);
  lv_obj_center(rh);

  lv_obj_t *right = box(s_vent, 472, 286, C_CARD, 20, C_LINE, 1);
  lv_obj_set_pos(right, 314, 64);
  lv_obj_t *badge = box(right, 88, 28, C_TEAL2, 14, 0, 0);
  lv_obj_align(badge, LV_ALIGN_TOP_MID, 0, 16);
  lv_obj_t *bl = lbl(badge, "전열", &ui_font_xs, C_TEAL);
  lv_obj_center(bl);

  fan_col(right, "급기", s_ventSup, 56);
  fan_col(right, "배기", s_ventExh, 292);

  sensors(s_vent, 388);
}

bool eat(touch::Button b) {
  switch (b) {
    case touch::Button::Up:
    case touch::Button::Down:
    case touch::Button::Left:
    case touch::Button::Right:
    case touch::Button::Ok:
    case touch::Button::Back:
      return true;
    default:
      return false;
  }
}

}  // namespace

lv_obj_t *create_keep(lv_obj_t *) {
  s_sparkN = 0;
  s_ndot = 0;
  build_keep();
  return s_keep;
}
lv_obj_t *create_flow(lv_obj_t *) {
  s_ndot = 0;
  for (int i = 0; i < kMaxDot; i++) s_dots[i] = {};
  build_flow();
  return s_flow;
}
lv_obj_t *create_vent(lv_obj_t *) {
  build_vent();
  return s_vent;
}

bool handle_key_keep(touch::Button b) { return eat(b); }
bool handle_key_flow(touch::Button b) { return eat(b); }
bool handle_key_vent(touch::Button b) { return eat(b); }

void tick() {
  s_tick++;

  // AQI value ring stays put; a highlight travels the arc like a live scan.
  if (s_keepTick) lv_arc_set_rotation(s_keepTick, 135 + (s_tick * 4) % 150);
  if (s_keepRing) {
    const lv_opa_t glow = (lv_opa_t)(210 + (int)(30 * sinf(s_tick * 0.12f)));
    lv_obj_set_style_arc_opa(s_keepRing, glow, LV_PART_INDICATOR);
  }
  if (s_flowRing) {
    const lv_opa_t glow = (lv_opa_t)(210 + (int)(30 * sinf(s_tick * 0.12f)));
    lv_obj_set_style_arc_opa(s_flowRing, glow, LV_PART_INDICATOR);
  }
  if (s_ventRing) {
    const lv_opa_t glow = (lv_opa_t)(210 + (int)(30 * sinf(s_tick * 0.12f)));
    lv_obj_set_style_arc_opa(s_ventRing, glow, LV_PART_INDICATOR);
  }

  pulse_bars(s_keepFan, 3, 1, s_tick);
  pulse_bars(s_flowFan, 3, 1, s_tick);
  pulse_bars(s_ventSup, 3, 1, s_tick);
  pulse_bars(s_ventExh, 3, 1, s_tick);

  if (s_keepAcFill) {
    const lv_opa_t a = (lv_opa_t)(190 + (int)(50 * sinf(s_tick * 0.18f)));
    lv_obj_set_style_bg_opa(s_keepAcFill, a, 0);
  }

  for (int i = 0; i < s_sparkN; i++) {
    if (!s_spark[i]) continue;
    // LVGL arc: 0° at 3 o'clock, clockwise. Our AQI starts at 135° and spans 150°.
    const int t = (s_tick * 3 + i * 18) % 150;
    const float deg = (135.f + (float)t) * 3.14159265f / 180.f;
    const int x = s_sparkCx + (int)(s_sparkR * cosf(deg)) - 4;
    const int y = s_sparkCy + (int)(s_sparkR * sinf(deg)) - 4;
    lv_obj_set_pos(s_spark[i], x, y);
    const lv_opa_t opa = (lv_opa_t)(40 + (i % 3) * 50);
    lv_obj_set_style_bg_opa(s_spark[i], opa, 0);
  }

  for (int i = 0; i < s_ndot; i++) {
    Dot &d = s_dots[i];
    if (!d.o) continue;
    const int t = (s_tick + d.phase) % 48;
    int x = 0, y = 0;
    path_point(d.path, t, &x, &y);
    lv_obj_set_pos(d.o, x, y);
    lv_obj_set_style_bg_opa(d.o, (lv_opa_t)(90 + (t < 24 ? t * 5 : (48 - t) * 5)), 0);
  }
}

}  // namespace ui_draft_home
