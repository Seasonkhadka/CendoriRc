/*
 * Simulator-only interactive 8-button UX layout drafts (Directions A, B, C).
 * Strictly inside tools/ui_preview/drafts/ — NOT compiled into firmware src/.
 *
 * Concise Korean labels only (바이패스, 약/중/강, 정지예약 45분, etc.),
 * using only glyphs guaranteed present in tools/gen_fonts.sh.
 * Note: ui_font_xxl contains digits + ASCII only (not full Hangul), so any
 * label displaying Korean uses ui_font_md/sm/xs/tiny.
 */
#include "ui_draft_ux.h"

#include <stdio.h>
#include <string.h>

#include "ui/fonts/ui_fonts.h"
#include "ui/ui_icons.h"
#include "ui/ui_theme.h"

namespace ui_draft_ux {

namespace {

// ---- Shared Calm Neutral Graphite Palette -----------------------------------
constexpr uint32_t C_BG          = 0x11151B;
constexpr uint32_t C_CARD        = 0x191F28;
constexpr uint32_t C_CARD_ALT    = 0x1E2632;
constexpr uint32_t C_PILL        = 0x222A35;
constexpr uint32_t C_BORDER      = 0x2B3442;
constexpr uint32_t C_BORDER_SUB  = 0x354255;

constexpr uint32_t C_TXT         = 0xF3F6FA;
constexpr uint32_t C_TXT2        = 0xA8B3C4;
constexpr uint32_t C_TXT3        = 0x6F7B8F;

constexpr uint32_t C_FOCUS       = 0x38BDF8;
constexpr uint32_t C_FOCUS_BG    = 0x172A3A;
constexpr uint32_t C_OK_GREEN    = 0x34D399;
constexpr uint32_t C_WARN_ORANGE = 0xFF9440;

constexpr lv_coord_t W = 800;
constexpr lv_coord_t H = 480;

inline lv_color_t col(uint32_t hex) { return lv_color_hex(hex); }

lv_obj_t *make_box(lv_obj_t *parent, lv_coord_t w, lv_coord_t h, uint32_t bg, lv_coord_t r = 14,
                   uint32_t border = C_BORDER, lv_coord_t bw = 1) {
  lv_obj_t *o = lv_obj_create(parent);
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

lv_obj_t *make_lbl(lv_obj_t *parent, const char *txt, const lv_font_t *font, uint32_t color) {
  lv_obj_t *l = lv_label_create(parent);
  lv_label_set_text(l, txt);
  lv_obj_set_style_text_font(l, font, 0);
  lv_obj_set_style_text_color(l, col(color), 0);
  return l;
}

lv_obj_t *make_screen_base(lv_obj_t *parent) {
  lv_obj_t *scr = lv_obj_create(parent);
  lv_obj_remove_style_all(scr);
  lv_obj_set_size(scr, W, H);
  lv_obj_set_style_bg_color(scr, col(C_BG), 0);
  lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
  lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
  return scr;
}

void build_top_bar(lv_obj_t *scr, const char *right_badge, uint32_t badge_col) {
  lv_obj_t *bar = make_box(scr, W - 28, 42, C_CARD, 12, C_BORDER, 1);
  lv_obj_set_pos(bar, 14, 10);

  lv_obj_t *wf = make_box(bar, 92, 26, C_PILL, 13, C_BORDER_SUB, 1);
  lv_obj_set_pos(wf, 10, 8);
  lv_obj_t *wic = ui_icons::wifi(wf, 14, col(C_TXT));
  lv_obj_set_pos(wic, 10, 6);
  lv_obj_t *wl = make_lbl(wf, "연결됨", &ui_font_xs, C_TXT);
  lv_obj_set_pos(wl, 30, 5);

  lv_obj_t *od = make_box(bar, 108, 26, C_PILL, 13, C_BORDER_SUB, 1);
  lv_obj_set_pos(od, 110, 8);
  lv_obj_t *sic = ui_icons::sun(od, 14, col(0xFBBF24));
  lv_obj_set_pos(sic, 10, 6);
  lv_obj_t *ol = make_lbl(od, "외기 27°C", &ui_font_xs, C_TXT);
  lv_obj_set_pos(ol, 30, 5);

  lv_obj_t *dt = make_lbl(bar, "2026/12/16", &ui_font_xs, C_TXT3);
  lv_obj_set_pos(dt, 314, 13);
  lv_obj_t *tm = make_lbl(bar, "03:30 PM", &ui_font_sm, C_TXT);
  lv_obj_set_pos(tm, 398, 10);

  lv_obj_t *rb = make_box(bar, 180, 26, C_PILL, 13, C_BORDER_SUB, 1);
  lv_obj_set_pos(rb, (W - 28) - 190, 8);
  lv_obj_t *rl = make_lbl(rb, right_badge, &ui_font_xs, badge_col);
  lv_obj_center(rl);
}

// Crisp 14x14 vector gear icon (LVGL primitives) for the bottom key-hint bar
lv_obj_t *make_gear_icon(lv_obj_t *parent, uint32_t color) {
  lv_obj_t *box = lv_obj_create(parent);
  lv_obj_remove_style_all(box);
  lv_obj_set_size(box, 14, 14);
  lv_obj_clear_flag(box, LV_OBJ_FLAG_SCROLLABLE);

  // 4 crossed bars (8 teeth around center)
  const lv_coord_t rects[4][4] = {
      {6, 0, 2, 14},  // vertical
      {0, 6, 14, 2},  // horizontal
      {2, 2, 10, 10}, // diagonal body
      {4, 4, 6, 6},   // inner hole
  };
  for (int i = 0; i < 3; i++) {
    lv_obj_t *p = lv_obj_create(box);
    lv_obj_remove_style_all(p);
    lv_obj_set_pos(p, rects[i][0], rects[i][1]);
    lv_obj_set_size(p, rects[i][2], rects[i][3]);
    lv_obj_set_style_bg_color(p, col(color), 0);
    lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(p, i == 2 ? LV_RADIUS_CIRCLE : 1, 0);
  }
  // Center cutout
  lv_obj_t *hole = lv_obj_create(box);
  lv_obj_remove_style_all(hole);
  lv_obj_set_pos(hole, 4, 4);
  lv_obj_set_size(hole, 6, 6);
  lv_obj_set_style_bg_color(hole, col(C_CARD), 0);
  lv_obj_set_style_bg_opa(hole, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(hole, LV_RADIUS_CIRCLE, 0);
  return box;
}

lv_obj_t *build_key_bar(lv_obj_t *scr, const char *hint_text, bool show_gear = true) {
  lv_obj_t *bar = make_box(scr, W - 28, 32, C_CARD, 10, C_BORDER, 1);
  lv_obj_set_pos(bar, 14, H - 42);
  lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(bar, 8, 0);
  lv_obj_t *l = make_lbl(bar, hint_text, &ui_font_xs, C_TXT2);
  if (show_gear) {
    make_lbl(bar, "|", &ui_font_xs, C_TXT3);
    make_gear_icon(bar, C_TXT2);
    make_lbl(bar, "설정", &ui_font_xs, C_TXT2);
  }
  return l;
}

// Concise, scannable labels (no verbose clutter, no Swing)
const char *kAcModes[5]   = {"자동", "냉방", "제습", "송풍", "난방"};
const char *kFanSteps[3]  = {"약", "중", "강"};
const char *kVentModes[7] = {"전열", "바이패스", "청정", "자동", "AI", "양압 +8%", "음압 -8%"};
const char *kResvOpts[4]  = {"정지예약 45분", "가동예약 60분", "취침", "예약 없음"};

// ============================================================================
//  DIRECTION A: 1D Linear Rail (No Nested OK)
// ============================================================================
struct StateA {
  lv_obj_t *scr = nullptr;
  int row = 0;           // 0..4
  bool ac_on = true;
  int ac_temp_x10 = 240; // 24.0 C
  int ac_mode = 1;       // 냉방
  int ac_fan = 0;        // 약
  int vent_mode = 1;     // 바이패스
  int vent_fan = 0;      // 약
  int resv_idx = 0;      // 정지예약 45분

  lv_obj_t *rows[5] = {};
  lv_obj_t *arrow[5] = {};
  lv_obj_t *val[5] = {};
  lv_obj_t *sub[5] = {};
} s_a;

void refresh_a() {
  if (!s_a.scr) return;
  char buf[96];

  // Row 0: AC Temp
  if (!s_a.ac_on) {
    lv_label_set_text(s_a.val[0], "◀   꺼짐   ▶");
    lv_label_set_text(s_a.sub[0], "OK: 냉난방 켜기");
  } else if (s_a.ac_mode == 3) {
    lv_label_set_text(s_a.val[0], "송풍 (온도 없음)");
    lv_label_set_text(s_a.sub[0], "실내센서 25.1°C · 운전 중");
  } else {
    snprintf(buf, sizeof(buf), "◀   %d.%d°C   ▶", s_a.ac_temp_x10 / 10, s_a.ac_temp_x10 % 10);
    lv_label_set_text(s_a.val[0], buf);
    lv_label_set_text(s_a.sub[0], "실내센서 25.1°C · 운전 중 · AC필터 정상");
  }

  // Row 1: AC Mode
  snprintf(buf, sizeof(buf), "◀   %s · %s   ▶", kAcModes[s_a.ac_mode],
           s_a.ac_mode == 0 ? "자동" : kFanSteps[s_a.ac_fan]);
  lv_label_set_text(s_a.val[1], buf);
  lv_label_set_text(s_a.sub[1], s_a.ac_mode == 0 ? "자동 모드: 바람 자동" : "◀▶ 모드 변경 · OK 바람 변경");

  // Row 2: Vent Mode
  snprintf(buf, sizeof(buf), "◀   %s   ▶", kVentModes[s_a.vent_mode]);
  lv_label_set_text(s_a.val[2], buf);
  if (s_a.vent_mode >= 5) {
    lv_label_set_text(s_a.sub[2], "급기 320 · 배기 295 m³/h · CO₂ 부스트 대기");
  } else if (s_a.vent_mode == 4) {
    lv_label_set_text(s_a.sub[2], "20분 후 예상: CO₂ 580 · PM2.5 9 · 23.8°C");
  } else {
    lv_label_set_text(s_a.sub[2], "필터 95% · 히터 OFF · 화장실 연동 대기");
  }

  // Row 3: Vent Fan (clean current step only)
  snprintf(buf, sizeof(buf), "◀   %s   ▶", kFanSteps[s_a.vent_fan]);
  lv_label_set_text(s_a.val[3], buf);
  snprintf(buf, sizeof(buf), "VSP 급기 3.%d0V / 배기 3.%d5V (시운전)",
           2 + s_a.vent_fan * 2, 1 + s_a.vent_fan * 2);
  lv_label_set_text(s_a.sub[3], buf);

  // Row 4: Reservation
  snprintf(buf, sizeof(buf), "◀   %s   ▶", kResvOpts[s_a.resv_idx]);
  lv_label_set_text(s_a.val[4], buf);
  lv_label_set_text(s_a.sub[4], "주간예약: 평일 07:30 환기+에어컨 켜기");

  for (int i = 0; i < 5; i++) {
    const bool foc = (i == s_a.row);
    lv_obj_set_style_bg_color(s_a.rows[i], col(foc ? C_FOCUS_BG : C_CARD), 0);
    lv_obj_set_style_border_color(s_a.rows[i], col(foc ? C_FOCUS : C_BORDER), 0);
    lv_obj_set_style_border_width(s_a.rows[i], foc ? 2 : 1, 0);
    lv_obj_set_style_text_color(s_a.arrow[i], col(foc ? C_FOCUS : C_TXT3), 0);
    lv_label_set_text(s_a.arrow[i], foc ? "▶" : " ");
    lv_obj_set_style_text_color(s_a.val[i], col(foc ? C_TXT : C_TXT2), 0);
  }
}

void build_a() {
  s_a.scr = make_screen_base(nullptr);
  build_top_bar(s_a.scr, "시안 A · 1열 리스트", C_FOCUS);

  // LEFT READ-ONLY COLUMN
  lv_obj_t *left = make_box(s_a.scr, 274, 366, C_CARD, 14, C_BORDER, 1);
  lv_obj_set_pos(left, 14, 62);

  lv_obj_t *strip = make_box(left, 4, 88, C_WARN_ORANGE, 2, 0, 0);
  lv_obj_set_pos(strip, 14, 16);

  lv_obj_t *aqiLbl = make_lbl(left, "AQI 156", &ui_font_md, C_TXT);
  lv_obj_set_pos(aqiLbl, 28, 16);
  lv_obj_t *aqiSt = make_lbl(left, "나쁨", &ui_font_sm, C_WARN_ORANGE);
  lv_obj_set_pos(aqiSt, 212, 19);

  lv_obj_t *inT = make_lbl(left, "29.7", &ui_font_hero, C_TXT);
  lv_obj_set_pos(inT, 28, 48);
  lv_obj_t *inU = make_lbl(left, "°C", &ui_font_md, C_TXT2);
  lv_obj_set_pos(inU, 138, 68);

  lv_obj_t *humChip = make_box(left, 82, 26, C_PILL, 13, C_BORDER_SUB, 1);
  lv_obj_set_pos(humChip, 178, 70);
  lv_obj_t *hl = make_lbl(humChip, "습도 37%", &ui_font_xs, C_TXT2);
  lv_obj_center(hl);

  lv_obj_t *d1 = make_box(left, 246, 1, C_BORDER, 0, 0, 0);
  lv_obj_set_pos(d1, 14, 118);

  struct Sens { const char *k; const char *v; const char *u; };
  const Sens sens[6] = {
      {"PM2.5", "11", "µg/m³"}, {"PM10", "11", "µg/m³"},
      {"CO₂", "1554", "ppm"},   {"TVOC", "95", "ppb"},
      {"CO", "2", "ppm"},       {"필터", "95%", "정상"},
  };
  for (int i = 0; i < 6; i++) {
    int c = i % 2, r = i / 2;
    lv_obj_t *cell = make_box(left, 118, 52, C_PILL, 10, C_BORDER, 1);
    lv_obj_set_pos(cell, 14 + c * 126, 130 + r * 58);
    lv_obj_t *kl = make_lbl(cell, sens[i].k, &ui_font_tiny, C_TXT3);
    lv_obj_set_pos(kl, 10, 6);
    lv_obj_t *vl = make_lbl(cell, sens[i].v, &ui_font_sm, C_TXT);
    lv_obj_set_pos(vl, 10, 24);
    lv_obj_t *ul = make_lbl(cell, sens[i].u, &ui_font_tiny, C_TXT3);
    lv_obj_align(ul, LV_ALIGN_BOTTOM_RIGHT, -8, -7);
  }

  lv_obj_t *eng = make_box(left, 246, 46, C_CARD_ALT, 10, C_BORDER_SUB, 1);
  lv_obj_set_pos(eng, 14, 308);
  lv_obj_t *e1 = make_lbl(eng, "시운전 · ID 01 · PLC OK · AIM OK", &ui_font_tiny, C_OK_GREEN);
  lv_obj_set_pos(e1, 10, 7);
  lv_obj_t *e2 = make_lbl(eng, "에러 없음 · 잠금 해제 · RTC 정상", &ui_font_tiny, C_TXT3);
  lv_obj_set_pos(e2, 10, 25);

  // RIGHT 1D CONTROL RAIL (5 rows)
  const char *rowTitles[5] = {"냉난방 온도", "냉난방 모드", "환기 모드", "환기 풍량", "예약"};
  for (int i = 0; i < 5; i++) {
    lv_obj_t *rc = make_box(s_a.scr, 488, 68, C_CARD, 12, C_BORDER, 1);
    lv_obj_set_pos(rc, 298, 62 + i * 74);
    s_a.rows[i] = rc;

    s_a.arrow[i] = make_lbl(rc, "▶", &ui_font_sm, C_FOCUS);
    lv_obj_set_pos(s_a.arrow[i], 10, 12);

    lv_obj_t *tl = make_lbl(rc, rowTitles[i], &ui_font_xs, C_TXT2);
    lv_obj_set_pos(tl, 32, 12);

    s_a.val[i] = make_lbl(rc, "", &ui_font_sm, C_TXT);
    lv_obj_set_pos(s_a.val[i], 150, 9);

    s_a.sub[i] = make_lbl(rc, "", &ui_font_tiny, C_TXT3);
    lv_obj_set_pos(s_a.sub[i], 32, 42);
  }

  build_key_bar(s_a.scr, "▲▼ 항목 이동   |   ◀▶ 바로 변경   |   OK 에어컨 ON/OFF · 바람");
  refresh_a();
}

// ============================================================================
//  DIRECTION B: 2x2 Large Tiles
// ============================================================================
struct StateB {
  lv_obj_t *scr = nullptr;
  int tile = 0;           // 0..3
  int ac_temp_x10 = 240;
  int ac_mode = 1;        // 냉방
  int ac_fan = 0;         // 약
  int vent_fan = 0;       // 약
  int vent_mode = 1;      // 바이패스
  int resv_idx = 0;       // 정지예약 45분
  int diag_tab = 0;       // 0=공기질, 1=AI 예상, 2=시운전

  lv_obj_t *cards[4] = {};
  lv_obj_t *acVal = nullptr;
  lv_obj_t *acSub = nullptr;
  lv_obj_t *ventVal = nullptr;
  lv_obj_t *ventSub = nullptr;
  lv_obj_t *ventVsp = nullptr;
  lv_obj_t *resvVal = nullptr;
  lv_obj_t *diagTabs[3] = {};
  lv_obj_t *diagLines[3] = {};
} s_b;

void refresh_b() {
  if (!s_b.scr) return;
  char buf[96];

  for (int i = 0; i < 4; i++) {
    const bool foc = (i == s_b.tile);
    lv_obj_set_style_bg_color(s_b.cards[i], col(foc ? C_FOCUS_BG : C_CARD), 0);
    lv_obj_set_style_border_color(s_b.cards[i], col(foc ? C_FOCUS : C_BORDER), 0);
    lv_obj_set_style_border_width(s_b.cards[i], foc ? 2 : 1, 0);
  }

  if (s_b.ac_mode == 3) {
    lv_obj_set_style_text_font(s_b.acVal, &ui_font_md, 0);
    lv_label_set_text(s_b.acVal, "송풍 (온도 없음)");
  } else {
    lv_obj_set_style_text_font(s_b.acVal, &ui_font_xxl, 0);
    snprintf(buf, sizeof(buf), "◀  %d.%d°C  ▶", s_b.ac_temp_x10 / 10, s_b.ac_temp_x10 % 10);
    lv_label_set_text(s_b.acVal, buf);
  }
  snprintf(buf, sizeof(buf), "%s · 바람 %s · 센서 25.1°C", kAcModes[s_b.ac_mode],
           s_b.ac_mode == 0 ? "자동" : kFanSteps[s_b.ac_fan]);
  lv_label_set_text(s_b.acSub, buf);

  snprintf(buf, sizeof(buf), "◀   %s   ▶", kFanSteps[s_b.vent_fan]);
  lv_label_set_text(s_b.ventVal, buf);
  snprintf(buf, sizeof(buf), "%s · 급 320 / 배 295 m³/h", kVentModes[s_b.vent_mode]);
  lv_label_set_text(s_b.ventSub, buf);
  snprintf(buf, sizeof(buf), "VSP 급 3.%d0V / 배 3.%d5V · 필터 95%%",
           2 + s_b.vent_fan * 2, 1 + s_b.vent_fan * 2);
  lv_label_set_text(s_b.ventVsp, buf);

  snprintf(buf, sizeof(buf), "◀  %s  ▶", kResvOpts[s_b.resv_idx]);
  lv_label_set_text(s_b.resvVal, buf);

  for (int t = 0; t < 3; t++) {
    const bool on = (t == s_b.diag_tab);
    lv_obj_set_style_bg_color(s_b.diagTabs[t], col(on ? C_FOCUS : C_PILL), 0);
    lv_obj_set_style_text_color(lv_obj_get_child(s_b.diagTabs[t], 0), col(on ? 0x0B111A : C_TXT2), 0);
  }
  if (s_b.diag_tab == 0) {
    lv_label_set_text(s_b.diagLines[0], "PM2.5   11 µg/m³       PM10   11 µg/m³");
    lv_label_set_text(s_b.diagLines[1], "CO₂   1554 ppm         TVOC   95 ppb");
    lv_label_set_text(s_b.diagLines[2], "CO       2 ppm         필터   95% 정상");
  } else if (s_b.diag_tab == 1) {
    lv_label_set_text(s_b.diagLines[0], "AI 20분 후 예상 (정확도 86%)");
    lv_label_set_text(s_b.diagLines[1], "CO₂ 580 ppm · PM2.5 9 · PM10 14 µg/m³");
    lv_label_set_text(s_b.diagLines[2], "TVOC 62 ppb · 실내 23.8°C · 습도 43%");
  } else {
    lv_label_set_text(s_b.diagLines[0], "ID 01 · PLC OK (120ms) · AIM OK (E0)");
    lv_label_set_text(s_b.diagLines[1], "급기 VSP 3.20V · 배기 VSP 3.15V");
    lv_label_set_text(s_b.diagLines[2], "바이패스 · 히터 OFF · 화장실 연동 대기");
  }
}

void build_b() {
  s_b.scr = make_screen_base(nullptr);
  build_top_bar(s_b.scr, "시안 B · 2x2 타일", C_FOCUS);

  lv_obj_t *hero = make_box(s_b.scr, W - 28, 48, C_CARD, 12, C_BORDER, 1);
  lv_obj_set_pos(hero, 14, 60);

  lv_obj_t *dot = make_box(hero, 8, 28, C_WARN_ORANGE, 4, 0, 0);
  lv_obj_set_pos(dot, 14, 10);

  lv_obj_t *ht = make_lbl(hero, "실내  29.7°C   ·   습도 37%", &ui_font_md, C_TXT);
  lv_obj_set_pos(ht, 32, 11);

  lv_obj_t *ha = make_lbl(hero, "AQI 156  나쁨", &ui_font_sm, C_WARN_ORANGE);
  lv_obj_set_pos(ha, 344, 13);

  lv_obj_t *he = make_lbl(hero, "ID 01 · PLC OK · AIM OK · 필터 95%", &ui_font_xs, C_TXT2);
  lv_obj_set_pos(he, 514, 15);

  const lv_coord_t tx[2] = {14, 406};
  const lv_coord_t ty[2] = {118, 280};

  // Tile 0: AC
  s_b.cards[0] = make_box(s_b.scr, 380, 152, C_CARD, 14, C_BORDER, 1);
  lv_obj_set_pos(s_b.cards[0], tx[0], ty[0]);
  lv_obj_t *t0h = make_lbl(s_b.cards[0], "1. 냉난방", &ui_font_sm, C_TXT2);
  lv_obj_set_pos(t0h, 16, 12);
  lv_obj_t *t0s = make_lbl(s_b.cards[0], "ON · OK 모드 변경", &ui_font_tiny, C_FOCUS);
  lv_obj_set_pos(t0s, 246, 15);
  s_b.acVal = make_lbl(s_b.cards[0], "", &ui_font_xxl, C_TXT);
  lv_obj_set_pos(s_b.acVal, 24, 52);
  s_b.acSub = make_lbl(s_b.cards[0], "", &ui_font_xs, C_TXT2);
  lv_obj_set_pos(s_b.acSub, 16, 114);

  // Tile 1: Vent
  s_b.cards[1] = make_box(s_b.scr, 380, 152, C_CARD, 14, C_BORDER, 1);
  lv_obj_set_pos(s_b.cards[1], tx[1], ty[0]);
  lv_obj_t *t1h = make_lbl(s_b.cards[1], "2. 환기", &ui_font_sm, C_TXT2);
  lv_obj_set_pos(t1h, 16, 12);
  lv_obj_t *t1s = make_lbl(s_b.cards[1], "ON · OK 모드 변경", &ui_font_tiny, C_TXT3);
  lv_obj_set_pos(t1s, 246, 15);
  s_b.ventVal = make_lbl(s_b.cards[1], "", &ui_font_sm, C_TXT);
  lv_obj_set_pos(s_b.ventVal, 16, 54);
  s_b.ventSub = make_lbl(s_b.cards[1], "", &ui_font_xs, C_TXT2);
  lv_obj_set_pos(s_b.ventSub, 16, 92);
  s_b.ventVsp = make_lbl(s_b.cards[1], "", &ui_font_tiny, C_TXT3);
  lv_obj_set_pos(s_b.ventVsp, 16, 120);

  // Tile 2: Reservation
  s_b.cards[2] = make_box(s_b.scr, 380, 152, C_CARD, 14, C_BORDER, 1);
  lv_obj_set_pos(s_b.cards[2], tx[0], ty[1]);
  lv_obj_t *t2h = make_lbl(s_b.cards[2], "3. 예약", &ui_font_sm, C_TXT2);
  lv_obj_set_pos(t2h, 16, 12);
  s_b.resvVal = make_lbl(s_b.cards[2], "", &ui_font_md, C_TXT);
  lv_obj_set_pos(s_b.resvVal, 16, 52);
  lv_obj_t *t2w = make_lbl(s_b.cards[2], "주간 예약: 평일 07:30 환기+에어컨 켜기", &ui_font_xs, C_TXT2);
  lv_obj_set_pos(t2w, 16, 94);
  lv_obj_t *t2f = make_lbl(s_b.cards[2], "히터 OFF · 잠금 해제", &ui_font_tiny, C_TXT3);
  lv_obj_set_pos(t2f, 16, 120);

  // Tile 3: Air / AI / Commissioning
  s_b.cards[3] = make_box(s_b.scr, 380, 152, C_CARD, 14, C_BORDER, 1);
  lv_obj_set_pos(s_b.cards[3], tx[1], ty[1]);
  const char *dnames[3] = {"공기질", "AI 예상", "시운전"};
  for (int t = 0; t < 3; t++) {
    lv_obj_t *p = make_box(s_b.cards[3], 82, 26, C_PILL, 13, C_BORDER_SUB, 1);
    lv_obj_set_pos(p, 16 + t * 88, 12);
    lv_obj_t *pl = make_lbl(p, dnames[t], &ui_font_tiny, C_TXT2);
    lv_obj_center(pl);
    s_b.diagTabs[t] = p;
  }
  lv_obj_t *okHint = make_lbl(s_b.cards[3], "OK 전환", &ui_font_tiny, C_TXT3);
  lv_obj_set_pos(okHint, 314, 16);

  for (int k = 0; k < 3; k++) {
    s_b.diagLines[k] = make_lbl(s_b.cards[3], "", &ui_font_xs, k == 0 ? C_TXT : C_TXT2);
    lv_obj_set_pos(s_b.diagLines[k], 16, 52 + k * 30);
  }

  build_key_bar(s_b.scr, "▲▼ 타일 이동 (1~4)   |   ◀▶ 값 변경   |   OK 모드·화면 전환");
  refresh_b();
}

// ============================================================================
//  DIRECTION C: Bottom Physical-Button 1:1 Tab Dock
// ============================================================================
struct StateC {
  lv_obj_t *scr = nullptr;
  int tab = 0;            // 0=냉난방, 1=환기, 2=예약, 3=AI예상, 4=시운전
  int ac_temp_x10 = 240;
  int ac_mode = 1;        // 냉방
  int ac_fan = 0;         // 약
  int vent_fan = 0;       // 약
  int vent_mode = 1;      // 바이패스
  int resv_idx = 0;       // 정지예약 45분

  lv_obj_t *stageTitle = nullptr;
  lv_obj_t *stageBadge = nullptr;
  lv_obj_t *stageHero = nullptr;
  lv_obj_t *stageHint = nullptr;
  lv_obj_t *stageRow1 = nullptr;
  lv_obj_t *stageRow2 = nullptr;
  lv_obj_t *stageRow3 = nullptr;
  lv_obj_t *dockBtn[5] = {};
  lv_obj_t *dockLbl[5] = {};
} s_c;

void refresh_c() {
  if (!s_c.scr) return;
  char buf[96];

  for (int i = 0; i < 5; i++) {
    const bool on = (i == s_c.tab);
    lv_obj_set_style_bg_color(s_c.dockBtn[i], col(on ? C_FOCUS : C_PILL), 0);
    lv_obj_set_style_border_color(s_c.dockBtn[i], col(on ? C_FOCUS : C_BORDER_SUB), 0);
    lv_obj_set_style_text_color(s_c.dockLbl[i], col(on ? 0x0A111A : C_TXT2), 0);
  }

  if (s_c.tab == 0) {
    lv_label_set_text(s_c.stageTitle, "냉난방");
    lv_label_set_text(s_c.stageBadge, kAcModes[s_c.ac_mode]);
    if (s_c.ac_mode == 3) {
      lv_obj_set_style_text_font(s_c.stageHero, &ui_font_md, 0);
      lv_label_set_text(s_c.stageHero, "송풍 (온도 없음)");
    } else {
      lv_obj_set_style_text_font(s_c.stageHero, &ui_font_xxl, 0);
      snprintf(buf, sizeof(buf), "%d.%d°C", s_c.ac_temp_x10 / 10, s_c.ac_temp_x10 % 10);
      lv_label_set_text(s_c.stageHero, buf);
    }
    lv_label_set_text(s_c.stageHint, "▲▼ 온도 변경 (+/-0.5°C)  ·  OK 모드 변경");
    snprintf(buf, sizeof(buf), "바람: %s   ·   운전 중",
             s_c.ac_mode == 0 ? "자동" : kFanSteps[s_c.ac_fan]);
    lv_label_set_text(s_c.stageRow1, buf);
    lv_label_set_text(s_c.stageRow2, "실내센서 25.1°C  ·  AC필터 정상");
    lv_label_set_text(s_c.stageRow3, "AIM 통신 OK (에러 없음)");
  } else if (s_c.tab == 1) {
    lv_label_set_text(s_c.stageTitle, "환기");
    lv_label_set_text(s_c.stageBadge, kVentModes[s_c.vent_mode]);
    // Korean hero -> use ui_font_md (full Hangul subset; zero missing glyphs!)
    lv_obj_set_style_text_font(s_c.stageHero, &ui_font_md, 0);
    snprintf(buf, sizeof(buf), "풍량  %s", kFanSteps[s_c.vent_fan]);
    lv_label_set_text(s_c.stageHero, buf);
    lv_label_set_text(s_c.stageHint, "▲▼ 풍량 변경  ·  OK 모드 변경");
    lv_label_set_text(s_c.stageRow1, "급기 320 · 배기 295 m³/h");
    snprintf(buf, sizeof(buf), "VSP: 급기 3.%d0V  /  배기 3.%d5V",
             2 + s_c.vent_fan * 2, 1 + s_c.vent_fan * 2);
    lv_label_set_text(s_c.stageRow2, buf);
    lv_label_set_text(s_c.stageRow3, "필터 95% 정상  ·  히터 OFF  ·  화장실 연동 대기");
  } else if (s_c.tab == 2) {
    lv_label_set_text(s_c.stageTitle, "예약");
    lv_label_set_text(s_c.stageBadge, "타이머");
    lv_obj_set_style_text_font(s_c.stageHero, &ui_font_md, 0);
    lv_label_set_text(s_c.stageHero, kResvOpts[s_c.resv_idx]);
    lv_label_set_text(s_c.stageHint, "▲▼ / OK: 예약 항목 변경");
    lv_label_set_text(s_c.stageRow1, "정지예약 45분 / 가동예약 60분 / 취침 / 없음");
    lv_label_set_text(s_c.stageRow2, "주간예약: 평일 07:30 환기+에어컨 켜기");
    lv_label_set_text(s_c.stageRow3, "RTC 시계 정상  ·  잠금 해제");
  } else if (s_c.tab == 3) {
    lv_label_set_text(s_c.stageTitle, "AI 20분 후 예상");
    lv_label_set_text(s_c.stageBadge, "정확도 86%");
    lv_obj_set_style_text_font(s_c.stageHero, &ui_font_xxl, 0);
    lv_label_set_text(s_c.stageHero, "CO2 580");
    lv_label_set_text(s_c.stageHint, "AI 선택: 바이패스 · 약");
    lv_label_set_text(s_c.stageRow1, "PM2.5   9 µg/m³     ·     PM10   14 µg/m³");
    lv_label_set_text(s_c.stageRow2, "TVOC   62 ppb       ·     실내   23.8°C");
    lv_label_set_text(s_c.stageRow3, "습도   43%          ·     외기   27°C");
  } else {
    lv_label_set_text(s_c.stageTitle, "시운전");
    lv_label_set_text(s_c.stageBadge, "ID 01 · 정상");
    lv_obj_set_style_text_font(s_c.stageHero, &ui_font_xxl, 0);
    lv_label_set_text(s_c.stageHero, "PLC · AIM OK");
    lv_label_set_text(s_c.stageHint, "통신 · VSP · 연동 상태 확인");
    lv_label_set_text(s_c.stageRow1, "급기 VSP 3.20V (320 m³/h)  /  배기 3.15V");
    lv_label_set_text(s_c.stageRow2, "PLC 응답 120ms · AIM 에러 없음 · RS-485 OFF");
    lv_label_set_text(s_c.stageRow3, "바이패스 있음 · 청정 있음 · 히터 OFF · 잠금 해제");
  }
}

void build_c() {
  s_c.scr = make_screen_base(nullptr);
  build_top_bar(s_c.scr, "시안 C · 하단 1:1 탭", C_FOCUS);

  lv_obj_t *left = make_box(s_c.scr, 292, 318, C_CARD, 14, C_BORDER, 1);
  lv_obj_set_pos(left, 14, 62);

  lv_obj_t *aq1 = make_lbl(left, "AQI 156", &ui_font_md, C_TXT);
  lv_obj_set_pos(aq1, 18, 14);
  lv_obj_t *aq2 = make_lbl(left, "나쁨", &ui_font_sm, C_WARN_ORANGE);
  lv_obj_set_pos(aq2, 230, 17);

  lv_obj_t *trk = make_box(left, 256, 5, C_PILL, 3, 0, 0);
  lv_obj_set_pos(trk, 18, 46);
  lv_obj_t *fil = make_box(trk, 156, 5, C_WARN_ORANGE, 3, 0, 0);
  lv_obj_set_pos(fil, 0, 0);

  lv_obj_t *tval = make_lbl(left, "29.7", &ui_font_hero, C_TXT);
  lv_obj_set_pos(tval, 18, 60);
  lv_obj_t *tu = make_lbl(left, "°C", &ui_font_md, C_TXT2);
  lv_obj_set_pos(tu, 128, 80);

  lv_obj_t *hp = make_box(left, 88, 28, C_PILL, 14, C_BORDER_SUB, 1);
  lv_obj_set_pos(hp, 186, 80);
  lv_obj_t *hl = make_lbl(hp, "습도 37%", &ui_font_xs, C_TXT2);
  lv_obj_center(hl);

  struct Mini { const char *k; const char *v; };
  const Mini minis[6] = {
      {"PM2.5", "11 µg"}, {"PM10", "11 µg"},
      {"CO₂", "1554"},    {"TVOC", "95 ppb"},
      {"CO", "2 ppm"},    {"필터", "95%"},
  };
  for (int i = 0; i < 6; i++) {
    int c = i % 2, r = i / 2;
    lv_obj_t *b = make_box(left, 124, 52, C_PILL, 10, C_BORDER, 1);
    lv_obj_set_pos(b, 18 + c * 132, 134 + r * 58);
    lv_obj_t *mk = make_lbl(b, minis[i].k, &ui_font_tiny, C_TXT3);
    lv_obj_set_pos(mk, 10, 6);
    lv_obj_t *mv = make_lbl(b, minis[i].v, &ui_font_sm, C_TXT);
    lv_obj_set_pos(mv, 10, 24);
  }

  lv_obj_t *stage = make_box(s_c.scr, 468, 318, C_FOCUS_BG, 14, C_FOCUS, 2);
  lv_obj_set_pos(stage, 318, 62);

  s_c.stageTitle = make_lbl(stage, "", &ui_font_sm, C_TXT2);
  lv_obj_set_pos(s_c.stageTitle, 20, 16);

  lv_obj_t *bd = make_box(stage, 168, 28, C_PILL, 14, C_FOCUS, 1);
  lv_obj_set_pos(bd, 280, 12);
  s_c.stageBadge = make_lbl(bd, "", &ui_font_xs, C_FOCUS);
  lv_obj_center(s_c.stageBadge);

  s_c.stageHero = make_lbl(stage, "", &ui_font_xxl, C_TXT);
  lv_obj_set_pos(s_c.stageHero, 24, 62);

  s_c.stageHint = make_lbl(stage, "", &ui_font_xs, C_FOCUS);
  lv_obj_set_pos(s_c.stageHint, 24, 114);

  lv_obj_t *sd = make_box(stage, 428, 1, C_BORDER_SUB, 0, 0, 0);
  lv_obj_set_pos(sd, 20, 148);

  s_c.stageRow1 = make_lbl(stage, "", &ui_font_sm, C_TXT);
  lv_obj_set_pos(s_c.stageRow1, 20, 166);

  s_c.stageRow2 = make_lbl(stage, "", &ui_font_xs, C_TXT2);
  lv_obj_set_pos(s_c.stageRow2, 20, 212);

  s_c.stageRow3 = make_lbl(stage, "", &ui_font_xs, C_TXT3);
  lv_obj_set_pos(s_c.stageRow3, 20, 250);

  lv_obj_t *dock = make_box(s_c.scr, W - 28, 80, C_CARD, 14, C_BORDER, 1);
  lv_obj_set_pos(dock, 14, 390);

  const char *tabs[5] = {"냉난방", "환기", "예약", "AI 예상", "시운전"};
  for (int i = 0; i < 5; i++) {
    lv_obj_t *b = make_box(dock, 144, 34, C_PILL, 10, C_BORDER_SUB, 1);
    lv_obj_set_pos(b, 12 + i * 150, 10);
    lv_obj_t *l = make_lbl(b, tabs[i], &ui_font_xs, C_TXT2);
    lv_obj_center(l);
    s_c.dockBtn[i] = b;
    s_c.dockLbl[i] = l;
  }

  lv_obj_t *legRow = lv_obj_create(dock);
  lv_obj_remove_style_all(legRow);
  lv_obj_set_size(legRow, W - 40, 22);
  lv_obj_align(legRow, LV_ALIGN_BOTTOM_MID, 0, -6);
  lv_obj_set_flex_flow(legRow, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(legRow, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(legRow, 7, 0);
  lv_obj_clear_flag(legRow, LV_OBJ_FLAG_SCROLLABLE);
  make_lbl(legRow, "◀▶ 탭 전환   |   ▲▼ 온도·풍량   |   OK 모드 변경   |   Back 시운전   |", &ui_font_tiny, C_TXT2);
  make_gear_icon(legRow, C_TXT2);
  make_lbl(legRow, "설정", &ui_font_tiny, C_TXT2);

  refresh_c();
}

}  // namespace

// ---- Public API -------------------------------------------------------------
lv_obj_t *create_a(lv_obj_t *parent) {
  (void)parent;
  build_a();
  return s_a.scr;
}

lv_obj_t *create_b(lv_obj_t *parent) {
  (void)parent;
  build_b();
  return s_b.scr;
}

lv_obj_t *create_c(lv_obj_t *parent) {
  (void)parent;
  build_c();
  return s_c.scr;
}

void set_preset_a(int preset) {
  s_a.row = (preset == 1) ? 2 : 0;
  s_a.vent_mode = (preset == 1) ? 4 : 1;
  refresh_a();
}

void set_preset_b(int preset) {
  s_b.tile = (preset == 1) ? 3 : 0;
  s_b.diag_tab = (preset == 1) ? 2 : 0;
  refresh_b();
}

void set_preset_c(int preset) {
  s_c.tab = (preset >= 0 && preset < 5) ? preset : 0;
  refresh_c();
}

bool handle_key_a(touch::Button b) {
  switch (b) {
    case touch::Button::Up:
      s_a.row = (s_a.row + 4) % 5;
      refresh_a();
      return true;
    case touch::Button::Down:
      s_a.row = (s_a.row + 1) % 5;
      refresh_a();
      return true;
    case touch::Button::Left:
    case touch::Button::Right: {
      const int d = (b == touch::Button::Right) ? 1 : -1;
      if (s_a.row == 0) {
        s_a.ac_temp_x10 += d * 5;
        if (s_a.ac_temp_x10 < 180) s_a.ac_temp_x10 = 180;
        if (s_a.ac_temp_x10 > 300) s_a.ac_temp_x10 = 300;
      } else if (s_a.row == 1) {
        s_a.ac_mode = (s_a.ac_mode + 5 + d) % 5;
      } else if (s_a.row == 2) {
        s_a.vent_mode = (s_a.vent_mode + 7 + d) % 7;
      } else if (s_a.row == 3) {
        s_a.vent_fan = (s_a.vent_fan + 3 + d) % 3;
      } else {
        s_a.resv_idx = (s_a.resv_idx + 4 + d) % 4;
      }
      refresh_a();
      return true;
    }
    case touch::Button::Ok:
      if (s_a.row == 0) s_a.ac_on = !s_a.ac_on;
      else if (s_a.row == 1) s_a.ac_fan = (s_a.ac_fan + 1) % 3;
      else if (s_a.row == 2) s_a.vent_mode = (s_a.vent_mode + 1) % 7;
      else if (s_a.row == 3) s_a.vent_fan = (s_a.vent_fan + 1) % 3;
      else s_a.resv_idx = (s_a.resv_idx + 1) % 4;
      refresh_a();
      return true;
    default:
      return false;
  }
}

bool handle_key_b(touch::Button b) {
  switch (b) {
    case touch::Button::Up:
      s_b.tile = (s_b.tile + 3) % 4;
      refresh_b();
      return true;
    case touch::Button::Down:
      s_b.tile = (s_b.tile + 1) % 4;
      refresh_b();
      return true;
    case touch::Button::Left:
    case touch::Button::Right: {
      const int d = (b == touch::Button::Right) ? 1 : -1;
      if (s_b.tile == 0) {
        if (s_b.ac_mode == 3) {
          s_b.ac_fan = (s_b.ac_fan + 3 + d) % 3;
        } else {
          s_b.ac_temp_x10 += d * 5;
          if (s_b.ac_temp_x10 < 180) s_b.ac_temp_x10 = 180;
          if (s_b.ac_temp_x10 > 300) s_b.ac_temp_x10 = 300;
        }
      } else if (s_b.tile == 1) {
        s_b.vent_fan = (s_b.vent_fan + 3 + d) % 3;
      } else if (s_b.tile == 2) {
        s_b.resv_idx = (s_b.resv_idx + 4 + d) % 4;
      } else {
        s_b.diag_tab = (s_b.diag_tab + 3 + d) % 3;
      }
      refresh_b();
      return true;
    }
    case touch::Button::Ok:
      if (s_b.tile == 0) s_b.ac_mode = (s_b.ac_mode + 1) % 5;
      else if (s_b.tile == 1) s_b.vent_mode = (s_b.vent_mode + 1) % 7;
      else if (s_b.tile == 2) s_b.resv_idx = (s_b.resv_idx + 1) % 4;
      else s_b.diag_tab = (s_b.diag_tab + 1) % 3;
      refresh_b();
      return true;
    case touch::Button::Back:
      s_b.tile = 0;
      refresh_b();
      return true;
    default:
      return false;
  }
}

bool handle_key_c(touch::Button b) {
  switch (b) {
    case touch::Button::Left:
      s_c.tab = (s_c.tab + 4) % 5;
      refresh_c();
      return true;
    case touch::Button::Right:
      s_c.tab = (s_c.tab + 1) % 5;
      refresh_c();
      return true;
    case touch::Button::Up:
    case touch::Button::Down: {
      const int d = (b == touch::Button::Up) ? 1 : -1;
      if (s_c.tab == 0) {
        if (s_c.ac_mode == 3) {
          s_c.ac_fan = (s_c.ac_fan + 3 + d) % 3;
        } else {
          s_c.ac_temp_x10 += d * 5;
          if (s_c.ac_temp_x10 < 180) s_c.ac_temp_x10 = 180;
          if (s_c.ac_temp_x10 > 300) s_c.ac_temp_x10 = 300;
        }
      } else if (s_c.tab == 1) {
        s_c.vent_fan = (s_c.vent_fan + 3 + d) % 3;
      } else if (s_c.tab == 2) {
        s_c.resv_idx = (s_c.resv_idx + 4 + d) % 4;
      }
      refresh_c();
      return true;
    }
    case touch::Button::Ok:
      if (s_c.tab == 0) s_c.ac_mode = (s_c.ac_mode + 1) % 5;
      else if (s_c.tab == 1) s_c.vent_mode = (s_c.vent_mode + 1) % 7;
      else if (s_c.tab == 2) s_c.resv_idx = (s_c.resv_idx + 1) % 4;
      refresh_c();
      return true;
    case touch::Button::Back:
      s_c.tab = (s_c.tab == 4) ? 0 : 4;
      refresh_c();
      return true;
    default:
      return false;
  }
}

}  // namespace ui_draft_ux
