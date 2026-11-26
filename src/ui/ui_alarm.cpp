#include "ui_alarm.h"

#include <lvgl.h>

#include "fonts/ui_fonts.h"
#include "ui_lang.h"
#include "ui_widgets.h"

namespace ui_alarm {
namespace {

using ui_lang::tr;
using ui_widgets::make_label;

constexpr uint32_t kRed = 0xDC2626;
constexpr uint32_t kRedDark = 0x7F1D1D;
constexpr uint32_t kText = 0x1F2937;

lv_obj_t *s_backdrop = nullptr;  // dims the current screen, holds the popup
lv_obj_t *s_card = nullptr;
lv_obj_t *s_header = nullptr;
lv_timer_t *s_blink = nullptr;
bool s_dark = false;

void blink_cb(lv_timer_t *) {
  if (!s_card) return;
  s_dark = !s_dark;
  const lv_color_t c = lv_color_hex(s_dark ? kRedDark : kRed);
  lv_obj_set_style_bg_color(s_header, c, 0);
  lv_obj_set_style_border_color(s_card, c, 0);
}

}  // namespace

void set_fire(bool active) {
  if (active == (s_backdrop != nullptr)) return;
  if (!active) {
    if (s_blink) lv_timer_del(s_blink);
    s_blink = nullptr;
    lv_obj_del(s_backdrop);  // deletes the card and header too
    s_backdrop = s_card = s_header = nullptr;
    return;
  }

  // Backdrop on the top layer: the screen the user is on stays visible, dimmed.
  s_backdrop = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(s_backdrop);
  lv_obj_set_size(s_backdrop, LV_PCT(100), LV_PCT(100));
  lv_obj_set_style_bg_color(s_backdrop, lv_color_hex(0x000000), 0);
  lv_obj_set_style_bg_opa(s_backdrop, LV_OPA_40, 0);
  lv_obj_clear_flag(s_backdrop, LV_OBJ_FLAG_SCROLLABLE);

  // Popup card
  s_card = lv_obj_create(s_backdrop);
  lv_obj_remove_style_all(s_card);
  lv_obj_set_size(s_card, 560, 290);
  lv_obj_center(s_card);
  lv_obj_set_style_radius(s_card, 20, 0);
  lv_obj_set_style_bg_color(s_card, lv_color_hex(0xFFFFFF), 0);
  lv_obj_set_style_bg_opa(s_card, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(s_card, 4, 0);
  lv_obj_set_style_border_color(s_card, lv_color_hex(kRed), 0);
  lv_obj_set_style_clip_corner(s_card, true, 0);
  lv_obj_clear_flag(s_card, LV_OBJ_FLAG_SCROLLABLE);

  // Blinking red header: "! 화재 경보"
  s_header = lv_obj_create(s_card);
  lv_obj_remove_style_all(s_header);
  lv_obj_set_size(s_header, LV_PCT(100), 110);
  lv_obj_align(s_header, LV_ALIGN_TOP_MID, 0, 0);
  lv_obj_set_style_bg_color(s_header, lv_color_hex(kRed), 0);
  lv_obj_set_style_bg_opa(s_header, LV_OPA_COVER, 0);
  lv_obj_clear_flag(s_header, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_flex_flow(s_header, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(s_header, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(s_header, 18, 0);
  make_label(s_header, "!", &ui_font_xxl, 0xFFFFFF);
  make_label(s_header, tr("화재 경보", "FIRE ALARM"), &ui_font_md, 0xFFFFFF);

  lv_obj_t *body = make_label(s_card, tr("환기장치에 화재 신호가 있습니다.\n안전을 확인하세요.",
                                         "The ventilation unit reports a fire signal.\nCheck for safety."),
                              &ui_font_sm, kText);
  lv_obj_set_style_text_align(body, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_align(body, LV_ALIGN_CENTER, 0, 55);

  s_dark = false;
  s_blink = lv_timer_create(blink_cb, 600, nullptr);
}

}  // namespace ui_alarm
