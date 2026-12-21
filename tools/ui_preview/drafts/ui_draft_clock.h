#pragma once
/*
 * Simulator-only draft (2026-12-17): 화면 4 structure with a clock in the left card.
 * Analog hour + minute hands only (no second hand: the face redraws once a
 * minute), and the time as digits underneath (HH:MM:SS, the digits redraw
 * once a second - a small area). NOT in firmware src/.
 */
#include <lvgl.h>

namespace ui_draft_clock {

lv_obj_t *create(lv_obj_t *parent);
void tick();  // call often: updates the digits each second, the hands each minute

}  // namespace ui_draft_clock
