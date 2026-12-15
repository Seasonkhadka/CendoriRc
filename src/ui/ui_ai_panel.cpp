#include "ui_ai_panel.h"
#include "rc/AiPredict.h"
#include "ui_theme.h"
#include "ui_widgets.h"
#include "fonts/ui_fonts.h"
#include "ui_lang.h"

#include <math.h>
#include <stdio.h>

using namespace ui_theme;
using ui_lang::tr;
using ui_widgets::make_label;
using ui_widgets::make_plain;

namespace ui_ai_panel {

void build(Panel &p, lv_obj_t *parent, lv_coord_t h, lv_obj_t *fans, lv_obj_t *timer_row) {
  p.hide[0] = fans;
  p.hide[1] = timer_row;
  lv_obj_t *o = make_plain(parent);
  lv_obj_set_size(o, LV_PCT(100), h);
  lv_obj_set_style_bg_color(o, c(CARD_BG_ALT), 0);
  lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(o, 12, 0);
  lv_obj_set_style_border_width(o, 1, 0);
  lv_obj_set_style_border_color(o, c(BORDER), 0);
  lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
  p.root = o;

  char head[24];
  snprintf(head, sizeof(head), tr("%d분 후 예상", "In %d min"), ai_predict::kHorizonMin);
  lv_obj_t *t = make_label(o, head, &ui_font_xs, TEXT_SECONDARY);
  lv_obj_set_pos(t, 12, 8);
  p.acc = make_label(o, tr("준비 중", "Preparing"), &ui_font_tiny, TEXT_DIM);
  lv_obj_align(p.acc, LV_ALIGN_TOP_RIGHT, -10, 11);
  static const char *const kName[6] = {"CO₂", "PM2.5", "PM10", "TVOC", nullptr, nullptr};
  for (int i = 0; i < 6; i++) {
    const lv_coord_t y = 38 + i * 25;
    const char *name = kName[i] ? kName[i] : (i == 4 ? tr("온도", "Temp") : tr("습도", "Humidity"));
    lv_obj_t *n = make_label(o, name, &ui_font_tiny, TEXT_SECONDARY);
    lv_obj_set_pos(n, 12, y + 2);
    p.val[i] = make_label(o, "--", &ui_font_xs, TEXT_PRIMARY);
    lv_obj_align(p.val[i], LV_ALIGN_TOP_RIGHT, -12, y);
  }
}

void build_compact(Panel &p, lv_obj_t *parent, lv_obj_t *fans, lv_coord_t fans_h, lv_coord_t fans_ai_h,
                   lv_obj_t *timer_row) {
  p.hide[0] = timer_row;
  p.shrink = fans;
  p.shrinkH[0] = fans_h;
  p.shrinkH[1] = fans_ai_h;
  lv_obj_t *o = make_plain(parent);
  lv_obj_set_size(o, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_style_bg_color(o, c(CARD_BG_ALT), 0);
  lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(o, 10, 0);
  lv_obj_set_style_border_width(o, 1, 0);
  lv_obj_set_style_border_color(o, c(BORDER), 0);
  lv_obj_set_style_pad_hor(o, 10, 0);
  lv_obj_set_style_pad_ver(o, 3, 0);
  lv_obj_set_flex_flow(o, LV_FLEX_FLOW_ROW_WRAP);
  lv_obj_set_flex_align(o, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
  p.root = o;

  // header: "20분 후 예상" left, accuracy right
  lv_obj_t *head = ui_widgets::make_row(o, LV_PCT(100), 16, 0);
  lv_obj_set_flex_align(head, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  char text[24];
  snprintf(text, sizeof(text), tr("%d분 후 예상", "In %d min"), ai_predict::kHorizonMin);
  make_label(head, text, &ui_font_tiny, TEXT_SECONDARY);
  p.acc = make_label(head, tr("준비 중", "Preparing"), &ui_font_tiny, TEXT_DIM);

  // 3 x 2: CO2 PM2.5 PM10 / TVOC temp RH
  static const char *const kName[6] = {"CO₂", "PM2.5", "PM10", "TVOC", nullptr, nullptr};
  for (int i = 0; i < 6; i++) {
    const char *name = kName[i] ? kName[i] : (i == 4 ? tr("온도", "Temp") : tr("습도", "RH"));
    lv_obj_t *cell = ui_widgets::make_row(o, LV_PCT(33), 19, 4);
    make_label(cell, name, &ui_font_tiny, TEXT_DIM);
    p.val[i] = make_label(cell, "--", &ui_font_xs, TEXT_PRIMARY);
  }
}

void set(Panel &p, bool show, const bool valid[6], const float value[6], int accuracy_pct, bool ready) {
  if (!p.root) return;
  for (lv_obj_t *o : p.hide) {
    if (!o) continue;
    if (show) lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
  }
  if (p.shrink) lv_obj_set_height(p.shrink, p.shrinkH[show ? 1 : 0]);
  if (!show) {
    lv_obj_add_flag(p.root, LV_OBJ_FLAG_HIDDEN);
    return;
  }
  lv_obj_clear_flag(p.root, LV_OBJ_FLAG_HIDDEN);

  static const char *const kUnit[6] = {" ppm", " µg/m³", " µg/m³", " ppb", "°C", "%"};
  char buf[24];
  for (int i = 0; i < 6; i++) {
    if (!p.val[i]) continue;
    if (!valid || !valid[i]) {
      lv_label_set_text(p.val[i], "--");
    } else if (i == 4) {
      snprintf(buf, sizeof(buf), "%.1f%s", value[i], kUnit[i]);
      lv_label_set_text(p.val[i], buf);
    } else {
      snprintf(buf, sizeof(buf), "%ld%s", lroundf(value[i]), kUnit[i]);
      lv_label_set_text(p.val[i], buf);
    }
  }
  if (p.acc) {
    if (ready && accuracy_pct >= 0) {
      snprintf(buf, sizeof(buf), tr("정확도 %d%%", "Accuracy %d%%"), accuracy_pct);
      lv_label_set_text(p.acc, buf);
    } else {
      lv_label_set_text(p.acc, tr("준비 중", "Preparing"));
    }
  }
}

}  // namespace ui_ai_panel
