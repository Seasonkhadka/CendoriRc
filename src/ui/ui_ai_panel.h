/*
 * AI mode forecast panel for dashboards A and B (dark theme): the same
 * content as dashboard C's panel - "20분 후 예상", accuracy, and the
 * CO2 / PM2.5 / PM10 / TVOC / temperature / humidity forecast. While it
 * shows, the dashboard hides its fan gauges and timer row (C hides its fan
 * and timer rows the same way).
 */
#pragma once

#include <lvgl.h>

namespace ui_ai_panel {

struct Panel {
  lv_obj_t *root = nullptr;
  lv_obj_t *acc = nullptr;
  lv_obj_t *val[6] = {};
  lv_obj_t *hide[2] = {};  // the dashboard's fan gauges and timer row
};

// Builds the hidden panel in parent (a flex column card), w x h.
void build(Panel &p, lv_obj_t *parent, lv_coord_t h, lv_obj_t *fans, lv_obj_t *timer_row);

// show = AI mode. valid / value: CO2, PM2.5, PM10, TVOC, temp, RH (ai_predict order).
void set(Panel &p, bool show, const bool valid[6], const float value[6], int accuracy_pct, bool ready);

}  // namespace ui_ai_panel
