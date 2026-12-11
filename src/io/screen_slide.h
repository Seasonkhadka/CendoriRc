/*
 * Sideways slide between two full screens on the RGB panel.
 *
 * Drawing a screen directly into the frame buffer shows it line by line from
 * the top. Here the new screen is first drawn into a second buffer (PSRAM,
 * nothing visible), then the finished picture is moved in from the right or
 * left, one step per panel refresh.
 */
#pragma once

#include <lvgl.h>

#include "esp_lcd_types.h"

namespace screen_slide {

// Before esp_lcd_panel_init().
void init(esp_lcd_panel_handle_t panel);

// Call first in the LVGL flush callback. True: the area went to the hidden buffer.
bool captureFlush(const lv_area_t *area, const lv_color_t *px);

// Loads scr (may already be the active one, with changed content) and slides
// it in. dir +1: from the right, -1: from the left. between() runs once per
// step, so work that cannot wait (PLC replies) goes on. No memory: plain load.
void load(lv_obj_t *scr, int dir, void (*between)());

}  // namespace screen_slide
