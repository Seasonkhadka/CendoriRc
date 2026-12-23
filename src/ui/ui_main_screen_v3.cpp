#include "ui_main_screen_v3.h"
#include "rc/AiPredict.h"
#include "ui_widgets.h"
#include "ui_icons.h"
#include "fonts/ui_fonts.h"
#include "ui_lang.h"
#include "ui_fan_fill.h"
#include "ui_format.h"
#include "ui_erv_pick.h"
#include <string>

#include <math.h>
#include <stdio.h>

// Pre-rendered artwork (tools/gen_dash_c_art.py). The layout constants
// below must match that script (ring centre / size, airflow panel).
LV_IMG_DECLARE(dash_c_bg);
LV_IMG_DECLARE(dash_c_glow);
LV_IMG_DECLARE(dash_c_ring_good);
LV_IMG_DECLARE(dash_c_ring_normal);
LV_IMG_DECLARE(dash_c_ring_bad);
LV_IMG_DECLARE(dash_c_ring_vbad);
LV_IMG_DECLARE(dash_c_ic_pinwheel);
LV_IMG_DECLARE(dash_c_ic_alarm);

using ui_lang::tr;

namespace ui_main_screen_v3 {

namespace {

// ---- palette --------------------------------------------------------------
constexpr uint32_t TXT = 0x2F3437;       // values
constexpr uint32_t TXT2 = 0x4A4F52;      // labels, header
constexpr uint32_t TXT3 = 0x8C9196;      // scale, dim icons
constexpr uint32_t GLASS = 0xFFFFFF;
constexpr uint32_t ALERT = 0xDC2626;
constexpr uint32_t OK_TXT = 0x14917F;    // filter normal (A/B use their green)
constexpr uint32_t BAR_FROM = 0x1E7FE0;  // fan bar: blue -> cyan, lavender track
constexpr uint32_t BAR_TO = 0x7BE8F4;
constexpr uint32_t BAR_TRACK = 0xDCD3F7;

// AQI level colours for text / glow (index = AQI::Level)
constexpr uint32_t kLevelColor[5] = {0x8C9196, 0x2AA597, 0x16A34A, 0xEA580C, 0xDC2626};
constexpr uint32_t kGlowColor[5] = {0xB8C2CC, 0x2CC9D6, 0x4ADE80, 0xFDBA74, 0xFCA5A5};
const char *const kLevelText[5] = {"--", "EXCELLENT", "MODERATE", "POOR", "VERY POOR"};
const char *const kLevelTextKo[5] = {"--", "좋음", "보통", "나쁨", "매우 나쁨"};
const lv_img_dsc_t *const kRingImg[5] = {&dash_c_ring_good, &dash_c_ring_good, &dash_c_ring_normal,
                                          &dash_c_ring_bad, &dash_c_ring_vbad};

// ---- layout (800 x 480, measured from the reference) -------------------
constexpr lv_coord_t kRingCx = 162, kRingCy = 238, kRingSize = 250, kRingWidth = 28, kGlowSize = 330;
// Top bar and bottom cards keep the A/B sizes: 14 px screen padding, 52 px
// bar, 10 px gaps.
constexpr lv_coord_t kPad = 14, kBarH = 52;
constexpr lv_coord_t kMidX = 323, kMidY = 76, kMidW = 250, kMidH = 332;
constexpr lv_coord_t kCardX = 576, kCardW = 210;
constexpr lv_coord_t kPillY = 418, kPillH = 48;  // 5 pills, no Temp / Hum (shown in the ring)

inline lv_color_t c(uint32_t hex) { return lv_color_hex(hex); }

// ---- widgets the setters reach -----------------------------------------
lv_obj_t *s_wifiIcon = nullptr;
lv_obj_t *s_heaterIcon = nullptr;  // shown while heater use is on
lv_obj_t *s_wifiText = nullptr;
lv_obj_t *s_weather = nullptr;
lv_obj_t *s_clock = nullptr;
lv_obj_t *s_filter = nullptr;
lv_obj_t *s_aqiHead = nullptr;
lv_obj_t *s_aqiWord = nullptr;
lv_obj_t *s_aqiNum = nullptr;
lv_obj_t *s_aqiText = nullptr;
lv_obj_t *s_glow = nullptr;
lv_obj_t *s_ring = nullptr;
lv_obj_t *s_temp = nullptr;
lv_obj_t *s_rh = nullptr;
lv_obj_t *s_btnMode = nullptr;
lv_obj_t *s_btnModeText = nullptr;
lv_obj_t *s_btnModeDetail = nullptr;
lv_obj_t *s_fanZone[2][3] = {};  // [급기, 배기][약, 중, 강]
int s_fanLevel_ = 0;               // 0-3
bool s_fanErr = false;
int s_fanVsp[2] = {};              // 급기, 배기 in 0.05 V units (0 = fan not running)
lv_obj_t *s_fanIcon = nullptr;
lv_obj_t *s_fanLevel = nullptr;
lv_obj_t *s_lock_icon = nullptr;  // bottom left of the airflow panel, visible while locked
lv_obj_t *s_resvName = nullptr;
lv_obj_t *s_resvTime = nullptr;
lv_obj_t *s_fanRow = nullptr;     // hidden while the AI forecast panel shows
lv_obj_t *s_resvRow = nullptr;
lv_obj_t *s_aiPanel = nullptr;    // AI mode: 20-minute forecast (fan + timer rows' place)
lv_obj_t *s_aiAcc = nullptr;
lv_obj_t *s_aiVal[6] = {};
lv_obj_t *s_pillVal[5] = {};

// ▲ / ▼ pick on the 환기 card: -1 none, 0 모드, 1 풍량, 2 예약.
enum { PICK_NONE = -1, PICK_MODE, PICK_FAN, PICK_TIMER };
constexpr uint32_t kPickIdleMs = 30000;
constexpr uint32_t PICK_FRAME = 0x0E8A9A;
int s_pick = PICK_NONE;
uint32_t s_pickKeyMs = 0;
lv_timer_t *s_pickTimer = nullptr;

// ◀ ▶ on 모드 / 풍량: ui_erv_pick (shown at once, sent only with OK).
// Last values main.cpp gave (shown again when a pick is dropped or refused).
std::string s_modeText, s_modeDetail;
bool s_modeRunning = false;
int s_fanShown = 0;
bool s_fanShownErr = false;

using ui_widgets::make_label;
using ui_widgets::make_plain;

int ai_horizon_min() { return ai_predict::kHorizonMin; }

// Recolourable ALPHA_8 icon.
lv_obj_t *make_icon(lv_obj_t *parent, const lv_img_dsc_t *src, uint32_t color) {
  lv_obj_t *i = lv_img_create(parent);
  lv_img_set_src(i, src);
  lv_obj_set_style_img_recolor(i, c(color), 0);
  lv_obj_set_style_img_recolor_opa(i, LV_OPA_COVER, 0);
  return i;
}

void recolor(lv_obj_t *icon, uint32_t color) {
  if (icon) lv_obj_set_style_img_recolor(icon, c(color), 0);
}

// Frosted panel: translucent white over the artwork, thin white rim.
lv_obj_t *make_glass(lv_obj_t *parent, lv_opa_t opa, lv_coord_t radius, lv_opa_t rim = LV_OPA_70) {
  lv_obj_t *o = make_plain(parent);
  lv_obj_set_style_bg_color(o, c(GLASS), 0);
  lv_obj_set_style_bg_opa(o, opa, 0);
  lv_obj_set_style_radius(o, radius, 0);
  lv_obj_set_style_border_width(o, 1, 0);
  lv_obj_set_style_border_color(o, c(GLASS), 0);
  lv_obj_set_style_border_opa(o, rim, 0);
  return o;
}

lv_obj_t *make_row(lv_obj_t *parent, lv_coord_t gap) {
  lv_obj_t *o = make_plain(parent);
  lv_obj_set_size(o, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(o, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(o, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(o, gap, 0);
  return o;
}

lv_obj_t *make_column(lv_obj_t *parent, lv_coord_t gap) {
  lv_obj_t *o = make_plain(parent);
  lv_obj_set_size(o, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(o, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(o, gap, 0);
  return o;
}

// Centres a content-sized object on (cx, cy) once its size is known.
void place_center(lv_obj_t *o, lv_coord_t cx, lv_coord_t cy) {
  lv_obj_update_layout(o);
  lv_obj_set_pos(o, cx - lv_obj_get_width(o) / 2, cy - lv_obj_get_height(o) / 2);
}

// ---- top bar: same elements and size as the A/B bar, light glass style --

void build_top_bar(lv_obj_t *root) {
  lv_obj_t *bar = make_glass(root, LV_OPA_50, 14, LV_OPA_80);
  lv_obj_set_pos(bar, kPad, kPad);
  lv_obj_set_size(bar, 800 - 2 * kPad, kBarH);
  lv_obj_set_style_pad_hor(bar, 18, 0);
  lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

  // Wi-Fi state
  lv_obj_t *g1 = make_row(bar, 6);
  s_wifiIcon = ui_icons::wifi(g1, 20, c(TXT2));
  s_heaterIcon = ui_icons::thermo(g1, 20, c(0xFF9440));
  lv_obj_add_flag(s_heaterIcon, LV_OBJ_FLAG_HIDDEN);
  s_wifiText = make_label(g1, tr("미연결", "Not connected"), &ui_font_sm, TXT2);
  // Weather
  lv_obj_t *g2 = make_row(bar, 6);
  ui_icons::sun(g2, 20, c(0xF59E0B));
  s_weather = make_label(g2, "--", &ui_font_sm, TXT2);
  // Clock (date + time)
  s_clock = make_label(bar, "--", &ui_font_sm, TXT2);
  // Filter status
  s_filter = make_label(bar, tr("필터 정상", "Filter OK"), &ui_font_sm, OK_TXT);
}

// ---- AQI header, ring glow, ring, indoor readout -----------------------

void build_aqi(lv_obj_t *root) {
  s_aqiHead = make_row(root, 10);
  lv_obj_set_flex_align(s_aqiHead, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
  lv_obj_t *nums = make_row(s_aqiHead, 8);
  s_aqiWord = make_label(nums, "AQI", &ui_font_aqi, kLevelColor[0]);
  s_aqiNum = make_label(nums, "--", &ui_font_aqi, kLevelColor[0]);
  s_aqiText = make_label(s_aqiHead, tr(kLevelTextKo[0], kLevelText[0]), &ui_font_xs, kLevelColor[0]);
  lv_obj_set_style_text_letter_space(s_aqiText, 1, 0);
  lv_obj_set_style_pad_bottom(s_aqiText, 6, 0);
  place_center(s_aqiHead, kRingCx + 6, 94);

  // Soft halo in the level colour (ALPHA_8 image, recoloured).
  s_glow = lv_img_create(root);
  lv_img_set_src(s_glow, &dash_c_glow);
  lv_obj_set_pos(s_glow, kRingCx - kGlowSize / 2, kRingCy - kGlowSize / 2);
  lv_obj_set_style_img_recolor(s_glow, c(kGlowColor[0]), 0);
  lv_obj_set_style_img_recolor_opa(s_glow, LV_OPA_COVER, 0);

  // Ring: an arc whose indicator is masked out of a conic-gradient image
  // (one per AQI level); fuller ring = cleaner air.
  s_ring = lv_arc_create(root);
  lv_obj_remove_style_all(s_ring);
  lv_obj_clear_flag(s_ring, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_size(s_ring, kRingSize, kRingSize);
  lv_obj_set_pos(s_ring, kRingCx - kRingSize / 2, kRingCy - kRingSize / 2);
  lv_arc_set_rotation(s_ring, 270);
  lv_arc_set_bg_angles(s_ring, 0, 360);
  lv_arc_set_range(s_ring, 0, 100);
  lv_arc_set_value(s_ring, 0);
  lv_obj_set_style_arc_width(s_ring, kRingWidth, LV_PART_MAIN);
  lv_obj_set_style_arc_color(s_ring, c(GLASS), LV_PART_MAIN);
  lv_obj_set_style_arc_opa(s_ring, LV_OPA_50, LV_PART_MAIN);
  lv_obj_set_style_arc_width(s_ring, kRingWidth, LV_PART_INDICATOR);
  lv_obj_set_style_arc_rounded(s_ring, true, LV_PART_INDICATOR);
  lv_obj_set_style_arc_img_src(s_ring, kRingImg[0], LV_PART_INDICATOR);

  // "24.5°C" (°C raised) and "48 %/RH" below it.
  lv_obj_t *tRow = make_row(root, 2);
  lv_obj_set_flex_align(tRow, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
  s_temp = make_label(tRow, "--", &ui_font_hero, TXT);
  lv_obj_t *tUnit = make_label(tRow, "°C", &ui_font_md, TXT);
  lv_obj_set_style_pad_top(tUnit, 8, 0);

  lv_obj_t *hRow = make_row(root, 3);
  lv_obj_set_flex_align(hRow, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  s_rh = make_label(hRow, "--", &ui_font_xxl, TXT);
  lv_obj_t *hUnit = make_column(hRow, -6);
  make_label(hUnit, "%", &ui_font_sm, TXT);
  make_label(hUnit, "RH", &ui_font_tiny, TXT2);

  place_center(tRow, kRingCx, kRingCy - 4);
  place_center(hRow, kRingCx, kRingCy + 52);
}

// Keeps the readout centred on the ring after its text width changes.
void recenter_readout() {
  if (s_temp) place_center(lv_obj_get_parent(s_temp), kRingCx, kRingCy - 4);
  if (s_rh) place_center(lv_obj_get_parent(s_rh), kRingCx, kRingCy + 52);
}

// ---- airflow panel (the crescents are in the background image) ---------

void build_airflow(lv_obj_t *root) {
  lv_obj_t *panel = make_glass(root, LV_OPA_10, 20, LV_OPA_40);
  lv_obj_set_pos(panel, kMidX, kMidY);
  lv_obj_set_size(panel, kMidW, kMidH);

  // Fan names (no VSP value on the dashboard).
  const char *names[2] = {tr("급기", "Supply"), tr("배기", "Exhaust")};
  const lv_coord_t pos[2][2] = {{338, 164}, {494, 260}};
  for (int i = 0; i < 2; i++) {
    lv_obj_t *col = make_column(root, 4);
    lv_obj_set_pos(col, pos[i][0], pos[i][1]);
    make_label(col, names[i], &ui_font_md, TXT);
  }
  constexpr lv_coord_t kLock = 26;
  s_lock_icon = ui_icons::lock(root, kLock, c(0xC2410C));
  // Bottom left corner of the panel, 2 mm (15 px, 5.0" 800x480) from both edges.
  // The drawn lock is 5 px in from the left of its box and 4 px up from the bottom.
  constexpr lv_coord_t kLockGap = 15;
  lv_obj_set_pos(s_lock_icon, kMidX + kLockGap - 5, kMidY + kMidH - kLockGap - kLock + 4);
  lv_obj_set_style_opa(s_lock_icon, LV_OPA_TRANSP, 0);  // set_lock()
}

// ---- SMART AI VENTILATION card ----------------------------------------

lv_obj_t *make_mode_button(lv_obj_t *parent, lv_coord_t w, const char *text, lv_obj_t **label_out) {
  lv_obj_t *b = make_glass(parent, LV_OPA_60, 10);
  lv_obj_set_size(b, w, 35);
  lv_obj_t *l = make_label(b, text, &ui_font_xs, TXT2);
  lv_obj_center(l);
  if (label_out) *label_out = l;
  return b;
}

void style_mode_button(lv_obj_t *b, bool on) {
  if (!b) return;
  lv_obj_set_style_bg_opa(b, on ? LV_OPA_COVER : LV_OPA_60, 0);
  lv_obj_set_style_shadow_width(b, on ? 12 : 0, 0);
  lv_obj_set_style_shadow_color(b, c(0x9EE7EF), 0);
  lv_obj_set_style_shadow_opa(b, LV_OPA_60, 0);
  lv_obj_t *l = lv_obj_get_child(b, 0);
  if (l) lv_obj_set_style_text_color(l, c(on ? 0x0E8A9A : TXT2), 0);
}

lv_obj_t *make_card_row(lv_obj_t *card, lv_coord_t y, lv_coord_t h) {
  lv_obj_t *row = make_glass(card, LV_OPA_60, 12, LV_OPA_80);
  lv_obj_set_pos(row, 0, y);
  lv_obj_set_size(row, kCardW - 2 * 16, h);
  return row;
}

// One fan row: the protocol has a single shared fan speed (E5 D1 / B5 D3).
void build_fan_row(lv_obj_t *card, lv_coord_t y, lv_coord_t h) {
  lv_obj_t *row = make_card_row(card, y, h);
  s_fanRow = row;

  lv_obj_t *title = make_label(row, tr("풍량", "Fan speed"), &ui_font_xs, TXT2);
  lv_obj_set_pos(title, 12, 12);
  s_fanLevel = make_label(row, "--", &ui_font_sm, TXT);
  lv_obj_align(s_fanLevel, LV_ALIGN_TOP_RIGHT, -12, 8);

  const lv_coord_t mid = 60;  // 40 px fan icon, larger than the text
  s_fanIcon = make_icon(row, &dash_c_ic_pinwheel, 0x2B2F33);
  lv_obj_set_pos(s_fanIcon, 8, mid - 20);

  // One zone row per fan: 급기 / 배기, each 약 | 중 | 강 (ui_fan_fill::zone).
  const char *tags[2] = {tr("급기", "Sup"), tr("배기", "Exh")};
  constexpr lv_coord_t kZx = 88, kZw = 26, kZgap = 4, kZh = 9;
  for (int f = 0; f < 2; f++) {
    const lv_coord_t y = 40 + f * 18;
    lv_obj_t *tag = make_label(row, tags[f], &ui_font_tiny, TXT2);
    lv_obj_set_pos(tag, 54, y - 3);
    for (int z = 0; z < 3; z++) {
      lv_obj_t *bar = lv_bar_create(row);
      lv_obj_remove_style_all(bar);
      lv_obj_set_size(bar, kZw, kZh);
      lv_obj_set_pos(bar, kZx + z * (kZw + kZgap), y);
      lv_bar_set_range(bar, 0, 100);
      lv_bar_set_value(bar, 0, LV_ANIM_OFF);
      lv_obj_set_style_radius(bar, 4, LV_PART_MAIN);
      lv_obj_set_style_bg_color(bar, c(BAR_TRACK), LV_PART_MAIN);
      lv_obj_set_style_bg_opa(bar, LV_OPA_70, LV_PART_MAIN);
      lv_obj_set_style_radius(bar, 4, LV_PART_INDICATOR);
      lv_obj_set_style_bg_color(bar, c(BAR_FROM), LV_PART_INDICATOR);
      lv_obj_set_style_bg_grad_color(bar, c(BAR_TO), LV_PART_INDICATOR);
      lv_obj_set_style_bg_grad_dir(bar, LV_GRAD_DIR_HOR, LV_PART_INDICATOR);
      lv_obj_set_style_bg_dither_mode(bar, LV_DITHER_ORDERED, LV_PART_INDICATOR);  // no RGB565 banding
      lv_obj_set_style_bg_opa(bar, LV_OPA_TRANSP, LV_PART_INDICATOR);
      s_fanZone[f][z] = bar;
    }
  }

  lv_obj_t *sc = make_plain(row);
  lv_obj_set_size(sc, 3 * kZw + 2 * kZgap, LV_SIZE_CONTENT);
  lv_obj_set_pos(sc, kZx, 40 + 2 * 18 - 2);
  lv_obj_set_flex_flow(sc, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(sc, LV_FLEX_ALIGN_SPACE_AROUND, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  make_label(sc, tr("약", "Low"), &ui_font_tiny, TXT3);
  make_label(sc, tr("중", "Mid"), &ui_font_tiny, TXT3);
  make_label(sc, tr("강", "High"), &ui_font_tiny, TXT3);
}

void redraw_fan_zones() {
  for (int f = 0; f < 2; f++) {
    for (int z = 0; z < 3; z++) {
      lv_obj_t *bar = s_fanZone[f][z];
      if (!bar) continue;
      const int v = s_fanErr ? 0 : ui_fan_fill::zone(s_fanLevel_, s_fanVsp[f], s_fanVsp[1 - f], z);
      lv_bar_set_value(bar, v, LV_ANIM_OFF);
      lv_obj_set_style_bg_opa(bar, v > 0 ? LV_OPA_COVER : LV_OPA_TRANSP, LV_PART_INDICATOR);
    }
  }
}

void build_control_card(lv_obj_t *root) {
  lv_obj_t *card = make_glass(root, LV_OPA_40, 20);
  lv_obj_set_pos(card, kCardX, kMidY);  // rows below are card-relative
  lv_obj_set_size(card, kCardW, kMidH);
  lv_obj_set_style_pad_hor(card, 16, 0);

  // card-relative y: title 18, mode 50 (h 48), fan 112 (h 104), timer 230 (h 76)
  lv_obj_t *title = make_label(card, tr("스마트 AI 환기", "SMART AI VENTILATION"), &ui_font_xs, 0x374151);
  lv_obj_set_pos(title, 2, 18);

  // One mode button showing the current mode (AI included).
  s_btnMode = make_mode_button(card, kCardW - 2 * 16, tr("전열 모드", "Ventilation"), &s_btnModeText);
  lv_obj_set_height(s_btnMode, 48);
  lv_obj_set_style_text_font(s_btnModeText, &ui_font_sm, 0);
  lv_obj_set_pos(s_btnMode, 0, 50);
  // Second line (pressure modes only): "급기 320 · 배기 295 m³/h"
  s_btnModeDetail = make_label(s_btnMode, "", &ui_font_tiny, TXT2);
  lv_obj_align(s_btnModeDetail, LV_ALIGN_BOTTOM_MID, 0, -4);
  lv_obj_add_flag(s_btnModeDetail, LV_OBJ_FLAG_HIDDEN);

  build_fan_row(card, 112, 104);

  lv_obj_t *resv = make_card_row(card, 230, 76);
  s_resvRow = resv;
  lv_obj_t *ic = make_icon(resv, &dash_c_ic_alarm, TXT2);
  lv_obj_align(ic, LV_ALIGN_LEFT_MID, 13, 0);
  s_resvName = make_label(resv, tr("예약 없음", "No timer"), &ui_font_xs, TXT2);
  lv_obj_align(s_resvName, LV_ALIGN_LEFT_MID, 38, 0);
  s_resvTime = make_label(resv, "--:--", &ui_font_sm, TXT);
  lv_obj_align(s_resvTime, LV_ALIGN_RIGHT_MID, -12, 0);

  // AI mode: forecast panel over the fan + timer rows (y 112 .. 306)
  s_aiPanel = make_card_row(card, 112, 194);
  lv_obj_add_flag(s_aiPanel, LV_OBJ_FLAG_HIDDEN);
  char head[24];
  snprintf(head, sizeof(head), tr("%d분 후 예상", "In %d min"), ai_horizon_min());
  lv_obj_t *h = make_label(s_aiPanel, head, &ui_font_xs, TXT2);
  lv_obj_set_pos(h, 12, 8);
  s_aiAcc = make_label(s_aiPanel, tr("준비 중", "Preparing"), &ui_font_tiny, TXT3);
  lv_obj_align(s_aiAcc, LV_ALIGN_TOP_RIGHT, -10, 11);
  static const char *const kAiName[6] = {"CO₂", "PM2.5", "PM10", "TVOC", nullptr, nullptr};
  for (int i = 0; i < 6; i++) {
    const lv_coord_t y = 38 + i * 25;
    const char *name = kAiName[i] ? kAiName[i] : (i == 4 ? tr("온도", "Temp") : tr("습도", "Humidity"));
    lv_obj_t *n = make_label(s_aiPanel, name, &ui_font_tiny, TXT2);
    lv_obj_set_pos(n, 12, y + 2);
    s_aiVal[i] = make_label(s_aiPanel, "--", &ui_font_xs, TXT);
    lv_obj_align(s_aiVal[i], LV_ALIGN_TOP_RIGHT, -12, y);
  }
}

// ---- bottom cards: same elements as the A/B bottom bar, pastel pills ----

using IconFn = lv_obj_t *(*)(lv_obj_t *, lv_coord_t, lv_color_t);

struct PillDef {
  IconFn icon;          // same icons as A/B (nullptr = none, as A/B TVOC)
  const char *label;
  const char *unit;
  uint32_t tint;
};

const PillDef kPills[5] = {
    {ui_icons::dust, "PM2.5:", "µg/m³", 0xC9D4EE},   // periwinkle
    {ui_icons::dust, "PM10:", "µg/m³", 0xB7E3D9},    // aqua
    {ui_icons::cloud, "CO₂:", "ppm", 0xC8E4C4},      // mint
    {nullptr, "TVOC:", "ppb", 0xF6DE9E},             // butter
    {ui_icons::gasring, "CO:", "ppm", 0xF8CDA9},     // peach
};

void build_pills(lv_obj_t *root) {
  lv_obj_t *row = make_row(root, 8);
  lv_obj_set_pos(row, kPad, kPillY);
  lv_obj_set_width(row, 800 - 2 * kPad);
  for (int i = 0; i < 5; i++) {
    lv_obj_t *p = make_plain(row);
    lv_obj_set_height(p, kPillH);
    lv_obj_set_flex_grow(p, 1);
    lv_obj_set_style_bg_color(p, c(kPills[i].tint), 0);
    lv_obj_set_style_bg_opa(p, LV_OPA_90, 0);
    lv_obj_set_style_radius(p, 20, 0);
    lv_obj_set_style_border_width(p, 1, 0);
    lv_obj_set_style_border_color(p, c(GLASS), 0);
    lv_obj_set_style_border_opa(p, LV_OPA_60, 0);
    lv_obj_set_flex_flow(p, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(p, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(p, 0, 0);

    lv_obj_t *top = make_row(p, 4);
    if (kPills[i].icon) kPills[i].icon(top, 14, c(0x4B5257));
    make_label(top, kPills[i].label, &ui_font_xs, 0x4B5257);

    lv_obj_t *vals = make_row(p, 3);
    lv_obj_set_flex_align(vals, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    s_pillVal[i] = make_label(vals, "--", &ui_font_md, 0x30363A);
    lv_obj_t *u = make_label(vals, kPills[i].unit, &ui_font_xs, 0x6B7176);
    lv_obj_set_style_pad_bottom(u, 3, 0);
  }
}

void set_pill(int idx, const char *text) {
  if (s_pillVal[idx]) lv_label_set_text(s_pillVal[idx], text);
}

bool ai_shown() { return s_aiPanel && !lv_obj_has_flag(s_aiPanel, LV_OBJ_FLAG_HIDDEN); }

void draw_mode(const char *mode_text, bool running, const char *detail);
void draw_fan(int level, bool err);

void frame(lv_obj_t *o, bool on) {
  if (!o) return;
  lv_obj_set_style_outline_width(o, on ? 3 : 0, 0);
  lv_obj_set_style_outline_color(o, c(PICK_FRAME), 0);
  lv_obj_set_style_outline_opa(o, LV_OPA_COVER, 0);
  lv_obj_set_style_outline_pad(o, 2, 0);
}

void show_real() {
  draw_mode(s_modeText.c_str(), s_modeRunning, s_modeDetail.c_str());
  draw_fan(s_fanShown, s_fanShownErr);
}

void send_pending() {
  ui_erv_pick::send();
  show_real();  // main.cpp's values change by themselves once the ERV reports
}

void drop_pending() {
  ui_erv_pick::cancel();
  show_real();
}

void set_pick(int p) {  // moving the frame keeps what was picked: OK sends it all
  s_pick = p;
  frame(s_btnMode, p == PICK_MODE);
  frame(s_fanRow, p == PICK_FAN);
  frame(s_resvRow, p == PICK_TIMER);
}

void step_mode(int dir) {
  draw_mode(ui_erv_pick::mode_name(ui_erv_pick::step_mode(dir)), true, "");
}

void step_fan(int dir) {
  const int v = ui_erv_pick::step_fan(dir);
  if (v > 0) draw_fan(v, false);  // -1: 자동 / AI / 양압·음압 pick the fan
}

void pick_tick(lv_timer_t *) {
  // 30 s without a key: what was not sent with OK is dropped, like Back
  if (s_pick != PICK_NONE && lv_tick_elaps(s_pickKeyMs) >= kPickIdleMs) {
    drop_pending();
    set_pick(PICK_NONE);
  }
}

void on_root_delete(lv_event_t *) {
  if (s_pickTimer) lv_timer_del(s_pickTimer);
  s_pickTimer = nullptr;
  s_pick = PICK_NONE;
  ui_erv_pick::cancel();
}

} // namespace

KeyResult handle_key(touch::Button b) {
  using touch::Button;
  s_pickKeyMs = lv_tick_get();
  if (ai_shown() && s_pick > PICK_MODE) set_pick(PICK_MODE);  // AI: fan / timer rows hidden
  const int last = ai_shown() ? PICK_MODE : PICK_TIMER;
  switch (b) {
    case Button::Up:
      set_pick(s_pick == PICK_NONE ? PICK_MODE : (s_pick > PICK_MODE ? s_pick - 1 : PICK_MODE));
      return KEY_USED;
    case Button::Down:
      set_pick(s_pick == PICK_NONE ? last : (s_pick < last ? s_pick + 1 : last));
      return KEY_USED;
    case Button::Left:
    case Button::Right: {
      const int dir = b == Button::Right ? +1 : -1;
      if (s_pick == PICK_NONE) return KEY_NOT_USED;  // change the dashboard
      if (s_pick == PICK_MODE) step_mode(dir);
      else if (s_pick == PICK_FAN) step_fan(dir);
      return KEY_USED;  // 예약: nothing (Back drops the frame first)
    }
    case Button::Ok:
      if (s_pick == PICK_NONE) return KEY_NOT_USED;  // OK: main.cpp short = enter_default, 2 s = main dashboard
      if (s_pick == PICK_TIMER) {
        drop_pending();  // only OK on 모드 / 풍량 sends
        set_pick(PICK_NONE);
        return KEY_OPEN_TIMER;
      }
      if (ui_erv_pick::has_pending()) send_pending();  // 모드 / 풍량: send now
      return KEY_USED;
    case Button::Back:
      if (s_pick == PICK_NONE) return KEY_NOT_USED;
      drop_pending();  // not sent yet: cancelled
      set_pick(PICK_NONE);
      return KEY_USED;
    default:
      return KEY_NOT_USED;
  }
}

void enter_default() {
  if (s_pick != PICK_NONE) return;
  s_pickKeyMs = lv_tick_get();
  set_pick(PICK_MODE);
}

bool has_pick() {
  if (s_pick == PICK_NONE) return false;
  s_pickKeyMs = lv_tick_get();  // the power key counts as a key: the frame stays
  return true;
}

lv_obj_t *create(lv_obj_t *parent) {
  lv_obj_t *root = make_plain(parent);
  lv_obj_set_size(root, LV_PCT(100), LV_PCT(100));
  lv_obj_set_style_bg_color(root, c(0xF2EDE4), 0);
  lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);

  lv_obj_t *bg = lv_img_create(root);
  lv_img_set_src(bg, &dash_c_bg);
  lv_obj_set_pos(bg, 0, 0);

  build_top_bar(root);
  build_airflow(root);
  build_control_card(root);
  build_aqi(root);
  build_pills(root);

  s_pick = PICK_NONE;
  if (s_pickTimer) lv_timer_del(s_pickTimer);
  s_pickTimer = lv_timer_create(pick_tick, 100, nullptr);
  lv_obj_add_event_cb(root, on_root_delete, LV_EVENT_DELETE, nullptr);
  return root;
}

// ---- top bar -------------------------------------------------------------

void set_wifi_connected(bool connected) {
  if (s_wifiIcon) lv_obj_set_style_opa(s_wifiIcon, connected ? LV_OPA_COVER : LV_OPA_40, 0);
  if (s_wifiText) {
    lv_label_set_text(s_wifiText, connected ? tr("연결됨", "Connected") : tr("미연결", "Not connected"));
    lv_obj_set_style_text_color(s_wifiText, c(connected ? TXT : TXT3), 0);
  }
}

void set_weather(const char *summary, float outdoor_c) {
  if (!s_weather) return;
  char buf[32];
  snprintf(buf, sizeof(buf), "%s %.0f°C", summary, outdoor_c);
  lv_label_set_text(s_weather, buf);
}

void set_time(int year, int month, int day, int hour24, int minute) {
  if (!s_clock) return;
  char buf[32];
  ui_format::datetime(buf, sizeof(buf), year, month, day, hour24, minute);
  lv_label_set_text(s_clock, buf);
}

void set_filter_status(const char *text, bool ok) {
  if (!s_filter) return;
  lv_label_set_text(s_filter, text);
  lv_obj_set_style_text_color(s_filter, c(ok ? OK_TXT : ALERT), 0);
}

// ---- body ----------------------------------------------------------------

void set_aqi(int aqi, int level) {
  if (level < 0 || level > 4) level = 0;
  const lv_color_t col = c(kLevelColor[level]);
  if (s_aqiNum) {
    char buf[12];
    if (aqi < 0) snprintf(buf, sizeof(buf), "--");
    else snprintf(buf, sizeof(buf), "%d", aqi);
    lv_label_set_text(s_aqiNum, buf);
    lv_obj_set_style_text_color(s_aqiNum, col, 0);
    lv_obj_set_style_text_color(s_aqiWord, col, 0);
    lv_label_set_text(s_aqiText, tr(kLevelTextKo[level], kLevelText[level]));
    lv_obj_set_style_text_color(s_aqiText, col, 0);
    place_center(s_aqiHead, kRingCx + 6, 94);
  }
  if (s_glow) lv_obj_set_style_img_recolor(s_glow, c(kGlowColor[level]), 0);
  if (s_ring) {
    int comfort = aqi < 0 ? 0 : 100 - (aqi * 100) / 500;
    if (comfort < 0) comfort = 0;
    if (aqi >= 0 && comfort < 3) comfort = 3; // keep a visible sliver at AQI 500
    lv_obj_set_style_arc_img_src(s_ring, kRingImg[level], LV_PART_INDICATOR);
    lv_arc_set_value(s_ring, comfort);
  }
}

void set_indoor(float temp_c, int humidity_pct) {
  char buf[12];
  if (s_temp) {
    if (temp_c <= -99.0f) snprintf(buf, sizeof(buf), "--");
    else snprintf(buf, sizeof(buf), "%.1f", temp_c);
    lv_label_set_text(s_temp, buf);
  }
  if (s_rh) {
    if (humidity_pct < 0) snprintf(buf, sizeof(buf), "--");
    else snprintf(buf, sizeof(buf), "%d", humidity_pct);
    lv_label_set_text(s_rh, buf);
  }
  recenter_readout();
}

namespace {

void draw_mode(const char *mode_text, bool running, const char *detail) {
  if (!s_btnModeText) return;
  lv_label_set_text(s_btnModeText, mode_text);
  const bool two = detail && detail[0];
  if (two) {
    lv_label_set_text(s_btnModeDetail, detail);
    lv_obj_clear_flag(s_btnModeDetail, LV_OBJ_FLAG_HIDDEN);
    lv_obj_align(s_btnModeText, LV_ALIGN_TOP_MID, 0, 4);
  } else {
    lv_obj_add_flag(s_btnModeDetail, LV_OBJ_FLAG_HIDDEN);
    lv_obj_center(s_btnModeText);
  }
  style_mode_button(s_btnMode, running);
}

void draw_fan(int level, bool err) {
  if (!s_fanLevel) return;
  if (level < 0 || level > 3) level = 0;
  s_fanLevel_ = level;
  s_fanErr = err;
  redraw_fan_zones();
  recolor(s_fanIcon, err ? ALERT : (level > 0 ? 0x2B2F33 : TXT3));
  static const char *const kKo[4] = {"정지", "약", "중", "강"};
  static const char *const kEn[4] = {"Off", "Low", "Mid", "High"};
  lv_label_set_text(s_fanLevel, err ? tr("오류", "Error") : tr(kKo[level], kEn[level]));
  lv_obj_set_style_text_color(s_fanLevel, c(err ? ALERT : TXT), 0);
}

} // namespace

void set_fan_vsp(int supply_units, int exhaust_units) {
  s_fanVsp[0] = supply_units;
  s_fanVsp[1] = exhaust_units;
  redraw_fan_zones();  // the zone bars only - no VSP text on the dashboard
}

void set_reservation(int type, int minutes) {
  if (!s_resvName || !s_resvTime) return;
  char buf[24];
  if (type >= 1 && type <= 3) {  // 가동 / 정지 예약, 취침 모드: time left
    lv_label_set_text(s_resvName, ui_format::timer_name(type));
    snprintf(buf, sizeof(buf), "%d:%02d", minutes / 60, minutes % 60);
    lv_label_set_text(s_resvTime, buf);
  } else {
    lv_label_set_text(s_resvName, tr("예약 없음", "No timer"));
    lv_label_set_text(s_resvTime, "--:--");
  }
}

void set_sensors(int pm25, int pm10, int co2, int tvoc_ppb, int co_ppm) {
  // values only - label and unit are fixed, as on the A/B bottom cards
  const int v[5] = {pm25, pm10, co2, tvoc_ppb, co_ppm};
  for (int i = 0; i < 5; i++) {
    char buf[12];
    if (v[i] < 0) snprintf(buf, sizeof(buf), "--");
    else snprintf(buf, sizeof(buf), "%d", v[i]);
    set_pill(i, buf);
  }
}

void set_heater(bool on, bool running) {
  if (!s_heaterIcon) return;
  (void)on;  // only while the main board says 가동 (D6 / E5), not when only set (user 2026-12-22)
  if (running) lv_obj_clear_flag(s_heaterIcon, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_add_flag(s_heaterIcon, LV_OBJ_FLAG_HIDDEN);
  lv_obj_set_style_opa(s_heaterIcon, LV_OPA_COVER, 0);
}

// Lock icon under the 급기 / 배기 labels while the ERV is locked (잠금).
void set_lock(bool locked) {
  if (s_lock_icon) lv_obj_set_style_opa(s_lock_icon, locked ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
}

// ---- AI forecast panel ---------------------------------------------------

void set_ai_forecast(bool show, const bool valid[6], const float value[6], int accuracy_pct, bool ready) {
  if (!s_aiPanel) return;
  if (!show) {
    lv_obj_add_flag(s_aiPanel, LV_OBJ_FLAG_HIDDEN);
    if (s_fanRow) lv_obj_clear_flag(s_fanRow, LV_OBJ_FLAG_HIDDEN);
    if (s_resvRow) lv_obj_clear_flag(s_resvRow, LV_OBJ_FLAG_HIDDEN);
    return;
  }
  lv_obj_clear_flag(s_aiPanel, LV_OBJ_FLAG_HIDDEN);
  if (s_fanRow) lv_obj_add_flag(s_fanRow, LV_OBJ_FLAG_HIDDEN);
  if (s_resvRow) lv_obj_add_flag(s_resvRow, LV_OBJ_FLAG_HIDDEN);

  static const char *const kUnit[6] = {" ppm", " µg/m³", " µg/m³", " ppb", "°C", "%"};
  char buf[24];
  for (int i = 0; i < 6; i++) {
    if (!s_aiVal[i]) continue;
    if (!valid || !valid[i]) {
      lv_label_set_text(s_aiVal[i], "--");
    } else if (i == 4) {
      snprintf(buf, sizeof(buf), "%.1f%s", value[i], kUnit[i]);
      lv_label_set_text(s_aiVal[i], buf);
    } else {
      snprintf(buf, sizeof(buf), "%ld%s", lroundf(value[i]), kUnit[i]);
      lv_label_set_text(s_aiVal[i], buf);
    }
  }
  if (s_aiAcc) {
    if (ready && accuracy_pct >= 0) {
      snprintf(buf, sizeof(buf), tr("정확도 %d%%", "Accuracy %d%%"), accuracy_pct);
      lv_label_set_text(s_aiAcc, buf);
    } else {
      lv_label_set_text(s_aiAcc, tr("준비 중", "Preparing"));
    }
  }
}

// main.cpp's values; while a ◀ ▶ pick waits to be sent, that one stays shown.
void set_mode(const char *mode_text, bool running, const char *detail) {
  s_modeText = mode_text ? mode_text : "";
  s_modeDetail = detail ? detail : "";
  s_modeRunning = running;
  if (ui_erv_pick::pending_mode() < 0) draw_mode(mode_text, running, detail);
}

void set_fan(int level, bool err) {
  s_fanShown = level;
  s_fanShownErr = err;
  if (ui_erv_pick::pending_fan() < 0) draw_fan(level, err);
}

} // namespace ui_main_screen_v3
