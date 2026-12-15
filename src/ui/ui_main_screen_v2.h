/*
 * Main dashboard - alternate design (24h trend chart + segmented fan
 * level meters, per the second reference mockup). Selectable alongside
 * the original circular-gauge dashboard (ui_main_screen) via the
 * physical LEFT/RIGHT buttons - see main.cpp.
 */
#pragma once

#include <lvgl.h>

namespace ui_main_screen_v2 {

// Builds the dashboard into the given parent (usually a fresh blank
// screen from lv_obj_create(NULL), same convention as ui_main_screen).
lv_obj_t *create(lv_obj_t *parent);

// Card header "AQI 89 / 보통": index 0-500 (-1 = no reading), label, colour.
void set_aqi(int aqi, const char *label, uint32_t color);

// Updates the trend-chart tooltip bubble (the "24.5°C / 48% RH" readout).
void set_indoor(float temp_c, int humidity_pct);

// Live RC state: mode badge, fan level 0-3, and the active-state VSP
// (0.05 V units; 0 = fan stopped / no voltage).
void set_mode_badge(const char *text);
void set_fan_level(int level);
void set_fan_vsp(int supply_units, int exhaust_units);

// Moves the AQI trend card into another row (the AC dashboard's middle row,
// as its left card, at the given width) or back home (row = nullptr).
// One card, so its live values keep updating wherever it is shown.
void dock_trend_card(lv_obj_t *row, lv_coord_t width = 0);

// Timer row: type 0 none (hidden), 1 start (가동예약), 2 stop (정지예약);
// minutes = the time picked on 예약 설정 > 타이머.
void set_reservation(int type, int minutes);

// 24 h AQI trend: values oldest first, the last one now, -1 = no reading
// (right-aligned to the graph's 49 points). now_min_of_day labels the x axis
// with clock times; -1 (no clock) labels it -24h ... Now.
void set_trend(const int values[], int count, int now_min_of_day);

// Lock icon under the 급기 / 배기 labels while the ERV is locked (잠금).
void set_lock(bool locked);

// AI mode only: the 20-minute forecast panel replaces the fan meters and
// timer row (as on dashboard C). valid / value in ai_predict order.
void set_ai_forecast(bool show, const bool valid[6], const float value[6], int accuracy_pct, bool ready);

} // namespace ui_main_screen_v2
