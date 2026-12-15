/*
 * Main dashboard - design 1 (circular gauges). The top status bar and
 * bottom sensor strip are shared chrome built via ui_dashboard_chrome.h -
 * see that header for their setters. Only the AQI/comfort and
 * ventilation cards belong to this design specifically.
 */
#pragma once

#include <lvgl.h>

namespace ui_main_screen {

lv_obj_t *create(lv_obj_t *parent);

// --- AQI / comfort card ---
// Air-quality index 0-100 (-1 = no reading, "--"), level label and colour.
void set_aqi(int aqi, const char *label, uint32_t color);
void set_indoor(float temp_c, int humidity_pct);

// Live RC state: mode badge, fan level 0-3, and the active-state VSP
// (0.05 V units; 0 = fan stopped / no voltage).
void set_mode_badge(const char *text);
void set_fan_level(int level);
void set_fan_vsp(int supply_units, int exhaust_units);

// Timer row: type 0 none (hidden), 1 start (가동예약), 2 stop (정지예약);
// minutes = the time picked on 예약 설정 > 타이머.
void set_reservation(int type, int minutes);

// Lock icon under the 급기 / 배기 labels while the ERV is locked (잠금).
void set_lock(bool locked);

// AI mode only: the 20-minute forecast panel replaces the fan gauges and
// timer row (as on dashboard C). valid / value in ai_predict order.
void set_ai_forecast(bool show, const bool valid[6], const float value[6], int accuracy_pct, bool ready);

} // namespace ui_main_screen
