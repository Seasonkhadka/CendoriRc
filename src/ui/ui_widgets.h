/*
 * Small LVGL building blocks shared by every screen (dashboards A/B/C, the
 * Samsung AC dashboard, settings, chrome). Screen-specific pieces (cards,
 * pills, popups) stay in their own files - each screen styles them
 * differently.
 */
#pragma once

#include <lvgl.h>
#include <stdint.h>

namespace ui_widgets {

// Bare container: no theme style, not scrollable, transparent.
lv_obj_t *make_plain(lv_obj_t *parent);

// make_plain() laid out as a flex row of w x h with col_gap between items,
// children centred vertically.
lv_obj_t *make_row(lv_obj_t *parent, lv_coord_t w, lv_coord_t h, lv_coord_t col_gap);

// Label with font and 0xRRGGBB colour.
lv_obj_t *make_label(lv_obj_t *parent, const char *text, const lv_font_t *font, uint32_t color);

}  // namespace ui_widgets
