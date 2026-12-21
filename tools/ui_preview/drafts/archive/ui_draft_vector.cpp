/*
 * Fine-stepped vector motion on the current firmware 화면 4 layout.
 *
 * Layout matches the example dashboard (dark navy, AQI 72 / 보통, AUTO EQ).
 * Motion is discrete — never interpolated:
 *   - AQI: 66 radial ticks, comet walks 1 tick with 3 opacity sub-steps
 *   - 냉난방: 16 equalizer bars, height snaps 2 px and chases ±1 level
 *   - 팬: 3-blade vector icon, 15° steps
 *   - 환기: shine walks 2 px along the lit segments
 *   - CO: 8-arm sparkle, 8 discrete radius/opacity steps
 */
#include "ui_draft_vector.h"

#include <math.h>
#include <stdio.h>

#include "ui/fonts/ui_fonts.h"
#include "ui/ui_icons.h"
#include "ui/ui_theme.h"

using namespace ui_theme;

namespace ui_draft_vector {

namespace {

constexpr lv_coord_t W = 800;
constexpr lv_coord_t H = 480;
constexpr float PI = 3.14159265f;

constexpr int kTicks = 66;       // 2× firmware 33-tick meter
constexpr int kMajorEvery = 4;
constexpr int kAqiFill = 26;     // visual match to example (~40% of 270°)
constexpr int kComet = 8;
constexpr int kSub = 3;          // opacity steps before the comet advances 1 tick

constexpr int kEq = 16;
constexpr int kEqStep = 2;       // px per height level
constexpr int kEqLevels = 18;    // max 36 px
constexpr int kEqW = 7;
constexpr int kEqGap = 3;
// Example mountain (화면 4 이퀄라이저), used as the rest envelope.
constexpr int kEnv[kEq] = {4, 6, 8, 10, 12, 14, 13, 11, 10, 13, 16, 14, 12, 10, 8, 6};

constexpr int kFanBlades = 3;
constexpr int kFanSteps = 24;    // 15°
constexpr int kFanR = 16;

constexpr int kSparkArms = 4;
constexpr int kSpSteps = 6;

lv_obj_t *s_scr = nullptr;
int s_frame = 0;

lv_point_t s_tickPts[kTicks][2];
lv_obj_t *s_tickLine[kTicks] = {};

lv_obj_t *s_eq[kEq] = {};
int s_eqLvl[kEq] = {};
lv_coord_t s_eqX0 = 0;
lv_coord_t s_eqY0 = 0;

lv_point_t s_fanPts[kFanBlades][2];
lv_obj_t *s_fanLine[kFanBlades] = {};
lv_coord_t s_fanCx = 0;
lv_coord_t s_fanCy = 0;

lv_obj_t *s_ventSeg[3] = {};
lv_obj_t *s_ventShine = nullptr;
lv_coord_t s_ventX0 = 0;
lv_coord_t s_ventY0 = 0;
lv_coord_t s_ventTrack = 0;

lv_point_t s_sparkPts[kSparkArms][2];
lv_obj_t *s_sparkArm[kSparkArms] = {};
lv_coord_t s_spCx = 0;
lv_coord_t s_spCy = 0;

lv_obj_t *box(lv_obj_t *p, lv_coord_t w, lv_coord_t h, uint32_t bg, lv_coord_t r, uint32_t bd,
              lv_coord_t bw) {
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

lv_obj_t *mkline(lv_obj_t *p, lv_point_t *pts, lv_coord_t w, uint32_t col) {
  lv_obj_t *o = lv_line_create(p);
  lv_line_set_points(o, pts, 2);
  lv_obj_set_style_line_width(o, w, 0);
  lv_obj_set_style_line_color(o, c(col), 0);
  lv_obj_set_style_line_rounded(o, true, 0);
  return o;
}

void set_fan_angle(int step) {
  const float a0 = (float)step * (2.f * PI / (float)kFanSteps);
  const float r0 = 5.f;
  for (int b = 0; b < kFanBlades; b++) {
    const float a = a0 + (float)b * (2.f * PI / (float)kFanBlades);
    s_fanPts[b][0].x = (lv_coord_t)(s_fanCx + (int)(r0 * cosf(a)));
    s_fanPts[b][0].y = (lv_coord_t)(s_fanCy + (int)(r0 * sinf(a)));
    s_fanPts[b][1].x = (lv_coord_t)(s_fanCx + (int)(kFanR * cosf(a)));
    s_fanPts[b][1].y = (lv_coord_t)(s_fanCy + (int)(kFanR * sinf(a)));
    if (s_fanLine[b]) lv_line_set_points(s_fanLine[b], s_fanPts[b], 2);
  }
}

void set_spark(int r) {
  for (int a = 0; a < kSparkArms; a++) {
    const float ang = (float)a * (PI / 4.f) + PI / 8.f;
    const float inner = 1.5f;
    const float outer = (float)r;
    s_sparkPts[a][0].x = (lv_coord_t)(s_spCx + (int)(inner * cosf(ang)));
    s_sparkPts[a][0].y = (lv_coord_t)(s_spCy + (int)(inner * sinf(ang)));
    s_sparkPts[a][1].x = (lv_coord_t)(s_spCx + (int)(outer * cosf(ang)));
    s_sparkPts[a][1].y = (lv_coord_t)(s_spCy + (int)(outer * sinf(ang)));
    if (s_sparkArm[a]) lv_line_set_points(s_sparkArm[a], s_sparkPts[a], 2);
  }
}

void build() {
  for (int i = 0; i < kTicks; i++) s_tickLine[i] = nullptr;
  for (int i = 0; i < kEq; i++) {
    s_eq[i] = nullptr;
    s_eqLvl[i] = kEnv[i];
  }
  for (int i = 0; i < kFanBlades; i++) s_fanLine[i] = nullptr;
  for (int i = 0; i < 3; i++) s_ventSeg[i] = nullptr;
  for (int i = 0; i < kSparkArms; i++) s_sparkArm[i] = nullptr;
  s_ventShine = nullptr;
  s_frame = 12 * kSub;  // comet starts mid-fill so the still is not wrapped at both ends

  s_scr = lv_obj_create(nullptr);
  lv_obj_remove_style_all(s_scr);
  lv_obj_set_size(s_scr, W, H);
  lv_obj_set_style_bg_color(s_scr, c(BG), 0);
  lv_obj_set_style_bg_opa(s_scr, LV_OPA_COVER, 0);
  lv_obj_clear_flag(s_scr, LV_OBJ_FLAG_SCROLLABLE);

  // ---- top bar ----------------------------------------------------------
  lv_obj_t *bar = box(s_scr, W - 24, 44, CARD_BG, 14, BORDER, 1);
  lv_obj_set_pos(bar, 12, 10);
  lv_obj_t *wic = ui_icons::wifi(bar, 16, c(TEXT_PRIMARY));
  lv_obj_set_pos(wic, 14, 14);
  lv_obj_t *wl = lab(bar, "자동 24.0°C · 전열 모드", &ui_font_xs, TEXT_PRIMARY);
  lv_obj_set_pos(wl, 36, 13);
  lv_obj_t *sic = ui_icons::sun(bar, 16, c(WARN));
  lv_obj_set_pos(sic, 268, 14);
  lv_obj_t *ol = lab(bar, "맑음 22°C", &ui_font_xs, TEXT_PRIMARY);
  lv_obj_set_pos(ol, 290, 13);
  lv_obj_t *tm = lab(bar, "2026/12/16 03:30 PM", &ui_font_xs, TEXT_PRIMARY);
  lv_obj_align(tm, LV_ALIGN_CENTER, 70, 0);
  lv_obj_t *fl = lab(bar, "필터 정상", &ui_font_xs, GOOD);
  lv_obj_align(fl, LV_ALIGN_RIGHT_MID, -16, 0);

  // ---- left AQI card ----------------------------------------------------
  lv_obj_t *left = box(s_scr, 320, 316, CARD_BG, 14, BORDER, 1);
  lv_obj_set_pos(left, 12, 62);
  lv_obj_set_style_clip_corner(left, false, 0);

  lv_obj_t *aq = lab(left, "AQI  72  /", &ui_font_md, TEXT_SECONDARY);
  lv_obj_set_pos(aq, 16, 12);
  lv_obj_t *st = lab(left, "보통", &ui_font_md, AQI_NORMAL);
  lv_obj_set_pos(st, 148, 12);

  const int cx = 160, cy = 168;
  const int rOuter = 88, rMin = 80, rMaj = 72;
  for (int i = 0; i < kTicks; i++) {
    const float deg = 135.f + 270.f * (float)i / (float)(kTicks - 1);
    const float rad = deg * PI / 180.f;
    const float cs = cosf(rad);
    const float sn = sinf(rad);
    const bool major = (i % kMajorEvery) == 0;
    const int r1 = major ? rMaj : rMin;
    s_tickPts[i][0].x = (lv_coord_t)(cx + (int)(r1 * cs));
    s_tickPts[i][0].y = (lv_coord_t)(cy + (int)(r1 * sn));
    s_tickPts[i][1].x = (lv_coord_t)(cx + (int)(rOuter * cs));
    s_tickPts[i][1].y = (lv_coord_t)(cy + (int)(rOuter * sn));
    s_tickLine[i] = mkline(left, s_tickPts[i], major ? 3 : 2, TEXT_DIM);
  }

  lv_obj_t *arc = lv_arc_create(left);
  lv_obj_remove_style_all(arc);
  lv_obj_set_size(arc, 124, 124);
  lv_obj_set_pos(arc, cx - 62, cy - 62);
  lv_obj_clear_flag(arc, LV_OBJ_FLAG_CLICKABLE);
  lv_arc_set_bg_angles(arc, 135, 45);
  lv_arc_set_range(arc, 0, 100);
  lv_arc_set_value(arc, (kAqiFill * 100) / (kTicks - 1));
  lv_obj_remove_style(arc, nullptr, LV_PART_KNOB);
  lv_obj_set_style_arc_width(arc, 7, LV_PART_MAIN);
  lv_obj_set_style_arc_color(arc, c(TRACK), LV_PART_MAIN);
  lv_obj_set_style_arc_rounded(arc, true, LV_PART_MAIN);
  lv_obj_set_style_arc_width(arc, 7, LV_PART_INDICATOR);
  lv_obj_set_style_arc_color(arc, c(AQI_NORMAL), LV_PART_INDICATOR);
  lv_obj_set_style_arc_rounded(arc, true, LV_PART_INDICATOR);

  lv_obj_t *tv = lab(left, "23.5°C", &ui_font_xxl, TEXT_PRIMARY);
  lv_obj_align(tv, LV_ALIGN_CENTER, 0, 8);
  lv_obj_t *rh = lab(left, "44% RH", &ui_font_sm, TEXT_SECONDARY);
  lv_obj_align(rh, LV_ALIGN_CENTER, 0, 42);

  // ---- right AC card ----------------------------------------------------
  lv_obj_t *ac = box(s_scr, 448, 152, CARD_BG, 14, BORDER, 1);
  lv_obj_set_pos(ac, 340, 62);
  lv_obj_t *ah = lab(ac, "냉난방", &ui_font_xs, TEXT_DIM);
  lv_obj_set_pos(ah, 14, 10);
  lv_obj_t *dot = box(ac, 8, 8, ACCENT_CYAN, 4, 0, 0);
  lv_obj_set_pos(dot, 72, 16);
  lv_obj_t *am = lab(ac, "<  자동 (AUTO)  >", &ui_font_sm, TEXT_PRIMARY);
  lv_obj_set_pos(am, 86, 10);
  lv_obj_t *at = lab(ac, "24.0", &ui_font_xxl, TEXT_PRIMARY);
  lv_obj_set_pos(at, 18, 48);
  lv_obj_t *au = lab(ac, "°C", &ui_font_sm, TEXT_PRIMARY);
  lv_obj_set_pos(au, 112, 62);
  lv_obj_t *wn = lab(ac, "바람세기", &ui_font_xs, TEXT_SECONDARY);
  lv_obj_set_pos(wn, 338, 12);
  lv_obj_t *wv = lab(ac, "자동", &ui_font_xs, TEXT_DIM);
  lv_obj_set_pos(wv, 360, 30);

  s_eqX0 = 168;
  s_eqY0 = 118;
  for (int i = 0; i < kEq; i++) {
    const lv_coord_t h = (lv_coord_t)(s_eqLvl[i] * kEqStep);
    s_eq[i] = box(ac, kEqW, h, ACCENT_CYAN, 2, 0, 0);
    lv_obj_set_pos(s_eq[i], s_eqX0 + i * (kEqW + kEqGap), s_eqY0 - h);
  }

  s_fanCx = 20;
  s_fanCy = 20;
  lv_obj_t *fanBox = box(ac, 40, 40, CARD_BG, 0, 0, 0);
  lv_obj_set_pos(fanBox, 350, 50);
  lv_obj_t *fanRing = box(fanBox, 36, 36, CARD_BG, 18, TEXT_DIM, 2);
  lv_obj_set_pos(fanRing, 2, 2);
  lv_obj_set_style_bg_opa(fanRing, LV_OPA_TRANSP, 0);
  for (int b = 0; b < kFanBlades; b++) {
    s_fanLine[b] = mkline(fanBox, s_fanPts[b], 3, ACCENT_CYAN);
  }
  lv_obj_t *hub = box(fanBox, 8, 8, ACCENT_CYAN, 4, 0, 0);
  lv_obj_set_pos(hub, 16, 16);
  set_fan_angle(0);

  lv_obj_t *ar = lab(ac, "운전 중", &ui_font_tiny, GOOD);
  lv_obj_align(ar, LV_ALIGN_BOTTOM_RIGHT, -16, -12);

  // ---- right vent card --------------------------------------------------
  lv_obj_t *vt = box(s_scr, 448, 152, CARD_BG, 14, BORDER, 1);
  lv_obj_set_pos(vt, 340, 226);
  lv_obj_t *vh = lab(vt, "환기", &ui_font_xs, TEXT_DIM);
  lv_obj_set_pos(vh, 14, 10);
  lv_obj_t *vm = lab(vt, "<  전열 모드  >", &ui_font_sm, TEXT_PRIMARY);
  lv_obj_set_pos(vm, 54, 8);
  lv_obj_t *vf = lab(vt, "풍량", &ui_font_sm, TEXT_SECONDARY);
  lv_obj_set_pos(vf, 18, 64);
  s_ventX0 = 78;
  s_ventY0 = 68;
  for (int i = 0; i < 3; i++) {
    s_ventSeg[i] = box(vt, 56, 14, i < 2 ? ACCENT_CYAN : TRACK, 7, 0, 0);
    lv_obj_set_pos(s_ventSeg[i], s_ventX0 + i * 64, s_ventY0);
  }
  s_ventTrack = 56 + 8 + 56;  // shine walks the two lit segments
  s_ventShine = box(vt, 10, 14, 0xD4F6FF, 7, 0, 0);
  lv_obj_set_pos(s_ventShine, s_ventX0, s_ventY0);
  lv_obj_t *vl = lab(vt, "약", &ui_font_sm, TEXT_PRIMARY);
  lv_obj_set_pos(vl, 278, 64);
  lv_obj_t *fp = lab(vt, "필터 65%", &ui_font_xs, GOOD);
  lv_obj_align(fp, LV_ALIGN_BOTTOM_RIGHT, -16, -16);

  // ---- bottom sensors ---------------------------------------------------
  struct S {
    const char *k;
    const char *v;
    const char *u;
  };
  const S ss[5] = {
      {"PM2.5", "14", "µg/m³"}, {"PM10", "18", "µg/m³"}, {"CO2", "620", "ppm"},
      {"TVOC", "95", "ppb"},    {"CO", "2", "ppm"},
  };
  const lv_coord_t cw = 148;
  for (int i = 0; i < 5; i++) {
    lv_obj_t *card = box(s_scr, cw, 80, CARD_BG_ALT, 12, BORDER, 1);
    lv_obj_set_pos(card, 12 + i * (cw + 8), 388);
    lv_obj_t *ic = (i < 2) ? ui_icons::dust(card, 14, c(TEXT_SECONDARY))
                           : ui_icons::gasring(card, 14, c(TEXT_SECONDARY));
    lv_obj_set_pos(ic, 12, 10);
    lv_obj_t *k = lab(card, ss[i].k, &ui_font_xs, TEXT_SECONDARY);
    lv_obj_set_pos(k, 30, 10);
    lv_obj_t *v = lab(card, ss[i].v, &ui_font_md, TEXT_PRIMARY);
    lv_obj_set_pos(v, 14, 36);
    lv_obj_t *u = lab(card, ss[i].u, &ui_font_tiny, TEXT_DIM);
    lv_obj_align(u, LV_ALIGN_BOTTOM_RIGHT, -12, -10);

    if (i == 4) {
      s_spCx = 122;
      s_spCy = 20;
      for (int a = 0; a < kSparkArms; a++) {
        s_sparkArm[a] = mkline(card, s_sparkPts[a], 2, ACCENT_CYAN);
      }
      set_spark(6);
    }
  }
}

int wrap_dist(int pos, int at, int span) {
  int d = pos - at;
  if (d < 0) d += span;
  return d;
}

}  // namespace

lv_obj_t *create(lv_obj_t *) {
  build();
  return s_scr;
}

bool handle_key(touch::Button b) {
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

void tick() {
  if (!s_scr) return;
  s_frame++;

  const int fillN = kAqiFill + 1;
  const int span = fillN * kSub;
  const int pos = s_frame % span;
  const int cometLen = kComet * kSub;
  for (int i = 0; i < kTicks; i++) {
    if (!s_tickLine[i]) continue;
    const bool major = (i % kMajorEvery) == 0;
    const bool filled = i <= kAqiFill;
    uint32_t col = filled ? AQI_NORMAL : TEXT_DIM;
    lv_opa_t opa = filled ? LV_OPA_COVER : LV_OPA_40;
    lv_coord_t width = major ? 3 : 2;
    if (filled) {
      const int dist = wrap_dist(pos, i * kSub, span);
      if (dist < cometLen) {
        col = dist < kSub ? 0xD4F6FF : ACCENT_CYAN;
        const int fade = 255 - (dist * 180) / cometLen;
        opa = (lv_opa_t)(fade < 80 ? 80 : fade);
        width = major ? 4 : 3;
      }
    }
    lv_obj_set_style_line_width(s_tickLine[i], width, 0);
    lv_obj_set_style_line_color(s_tickLine[i], c(col), 0);
    lv_obj_set_style_line_opa(s_tickLine[i], opa, 0);
  }

  const int ripPhase = s_frame / 2;  // ripple advances every 2 ticks
  for (int i = 0; i < kEq; i++) {
    if (!s_eq[i]) continue;
    const float rip = 2.4f * sinf(ripPhase * 0.18f + i * 0.42f);
    int target = kEnv[i] + (int)(rip + (rip >= 0 ? 0.5f : -0.5f));
    if (target < 2) target = 2;
    if (target > kEqLevels - 1) target = kEqLevels - 1;
    if (s_eqLvl[i] < target) s_eqLvl[i]++;
    else if (s_eqLvl[i] > target) s_eqLvl[i]--;
    const lv_coord_t h = (lv_coord_t)(s_eqLvl[i] * kEqStep);
    lv_obj_set_size(s_eq[i], kEqW, h);
    lv_obj_set_pos(s_eq[i], s_eqX0 + i * (kEqW + kEqGap), s_eqY0 - h);
    const bool isPeak = (i == (ripPhase % kEq));
    lv_obj_set_style_bg_color(s_eq[i], c(isPeak ? 0xD4F6FF : ACCENT_CYAN), 0);
    lv_obj_set_style_bg_opa(s_eq[i], (lv_opa_t)(150 + s_eqLvl[i] * 5), 0);
  }

  set_fan_angle((s_frame / 2) % kFanSteps);

  if (s_ventShine) {
    const int shine = (s_frame / 2) % (s_ventTrack - 8);
    lv_obj_set_pos(s_ventShine, s_ventX0 + shine, s_ventY0);
    const lv_opa_t sopa = (lv_opa_t)(120 + ((s_frame / 3) % 5) * 25);
    lv_obj_set_style_bg_opa(s_ventShine, sopa, 0);
  }

  int sp = (s_frame / 3) % (kSpSteps * 2);
  if (sp >= kSpSteps) sp = kSpSteps * 2 - 1 - sp;
  set_spark(7 + sp);
  const lv_opa_t spOpa = (lv_opa_t)(70 + sp * 28);
  for (int a = 0; a < kSparkArms; a++) {
    if (!s_sparkArm[a]) continue;
    lv_obj_set_style_line_opa(s_sparkArm[a], spOpa, 0);
  }
}

}  // namespace ui_draft_vector
