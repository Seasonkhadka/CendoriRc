/*
 * AI mode forecast panel for dashboards A and B (dark theme): the same
 * content as dashboard C's panel - "20분 후 예상", accuracy, and the
 * CO2 / PM2.5 / PM10 / TVOC / temperature / humidity forecast.
 * B: panel beside the fan bars. A: compact 3 x 2 table under the fan rings,
 * in place of the timer row (hidden while the table shows).
 */
#pragma once

#include <lvgl.h>

namespace ui_ai_panel {

struct Panel {
  lv_obj_t *root = nullptr;
  lv_obj_t *acc = nullptr;
  lv_obj_t *val[6] = {};
  lv_obj_t *hide = nullptr;  // hidden while the panel shows (A: timer row)
};

// Full panel (B), hidden until set(show), w x h.
void build(Panel &p, lv_obj_t *parent, lv_coord_t w, lv_coord_t h);

// Compact table (A), 52 px high, in place of timer_row while it shows.
void build_compact(Panel &p, lv_obj_t *parent, lv_obj_t *timer_row);

// show = AI mode. valid / value: CO2, PM2.5, PM10, TVOC, temp, RH (ai_predict order).
void set(Panel &p, bool show, const bool valid[6], const float value[6], int accuracy_pct, bool ready);

}  // namespace ui_ai_panel
