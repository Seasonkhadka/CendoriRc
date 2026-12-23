/*
 * Main dashboard - design 1 (circular gauges). The top status bar and
 * bottom sensor strip are shared chrome built via ui_dashboard_chrome.h -
 * see that header for their setters. Only the AQI/comfort and
 * ventilation cards belong to this design specifically.
 */
#pragma once

#include <lvgl.h>

#include "io/touch_buttons.h"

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

// AI mode only: the 20-minute forecast table under the fan rings (the timer
// row hides). valid / value in ai_predict order.
void set_ai_forecast(bool show, const bool valid[6], const float value[6], int accuracy_pct, bool ready);

// ▲ / ▼ frame the 모드 badge / the fan rings; ◀ ▶ then pick the mode or the fan
// (shown at once, the mode in yellow; nothing is sent yet). OK sends what was
// picked (ui_erv_pick). Back (or 30 s without a key) drops the frame and
// cancels what was not sent; ◀ ▶ change the dashboard only with no frame.
// Returns true if the key was used.
bool handle_key(touch::Button b);

// No frame yet: short OK on the dashboard (main.cpp) starts on 모드.
void enter_default();

// A row (모드 / 풍량) is framed: the power key switches the ERV (main.cpp).
bool has_pick();

} // namespace ui_main_screen
