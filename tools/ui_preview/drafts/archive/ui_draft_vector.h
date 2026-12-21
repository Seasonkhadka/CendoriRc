#pragma once
/*
 * Simulator-only draft: current 화면 4 layout with fine stepped vector motion.
 * NOT in firmware src/. Example: segmented AQI ticks, AC equalizer bars, sparkle.
 */
#include <lvgl.h>
#include "io/touch_buttons.h"

namespace ui_draft_vector {

lv_obj_t *create(lv_obj_t *parent);
bool handle_key(touch::Button b);
void tick();

}  // namespace ui_draft_vector
