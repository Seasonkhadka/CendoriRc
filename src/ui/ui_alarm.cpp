#include "ui_alarm.h"

#include <lvgl.h>

#include "fonts/ui_fonts.h"
#include "ui_lang.h"
#include "ui_widgets.h"

namespace ui_alarm {
namespace {

using ui_lang::tr;
using ui_widgets::make_label;

constexpr uint32_t kRed = 0xB91C1C;
constexpr uint32_t kRedDark = 0x5F0F0F;

lv_obj_t *s_overlay = nullptr;
lv_timer_t *s_blink = nullptr;
bool s_dark = false;

void blink_cb(lv_timer_t *) {
  if (!s_overlay) return;
  s_dark = !s_dark;
  lv_obj_set_style_bg_color(s_overlay, lv_color_hex(s_dark ? kRedDark : kRed), 0);
}

}  // namespace

void set_fire(bool active) {
  if (active == (s_overlay != nullptr)) return;
  if (!active) {
    if (s_blink) lv_timer_del(s_blink);
    s_blink = nullptr;
    lv_obj_del(s_overlay);
    s_overlay = nullptr;
    return;
  }
  s_overlay = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(s_overlay);
  lv_obj_set_size(s_overlay, LV_PCT(100), LV_PCT(100));
  lv_obj_set_style_bg_opa(s_overlay, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(s_overlay, lv_color_hex(kRed), 0);
  lv_obj_clear_flag(s_overlay, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_flex_flow(s_overlay, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(s_overlay, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(s_overlay, 14, 0);

  make_label(s_overlay, "!", &ui_font_xxl, 0xFFFFFF);
  make_label(s_overlay, tr("화재 경보", "FIRE ALARM"), &ui_font_md, 0xFFFFFF);
  lv_obj_t *body = make_label(s_overlay, tr("환기장치에 화재 신호가 있습니다.\n안전을 확인하세요.",
                                            "The ventilation unit reports a fire signal.\nCheck for safety."),
                              &ui_font_sm, 0xFFFFFF);
  lv_obj_set_style_text_align(body, LV_TEXT_ALIGN_CENTER, 0);
  s_dark = false;
  s_blink = lv_timer_create(blink_cb, 600, nullptr);
}

}  // namespace ui_alarm
