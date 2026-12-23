/*
 * Main dashboard - design C (light "glass" theme, per the 2026-11-02
 * reference mockup): glowing AQI ring with indoor temp / RH, supply /
 * exhaust airflow artwork, SMART AI VENTILATION card and pastel sensor
 * pills. Static artwork (background, airflow crescents, ring gradients,
 * ring glow, icons) is pre-rendered by tools/gen_dash_c_art.py into
 * src/ui/img/.
 *
 * Third dashboard next to ui_main_screen (A) and ui_main_screen_v2 (B),
 * switched with the physical LEFT/RIGHT buttons - see main.cpp. The top
 * bar and the bottom cards have the same elements and sizes as the A/B
 * ones (ui_dashboard_chrome), only in the light style.
 */
#pragma once

#include <lvgl.h>

#include "io/touch_buttons.h"

namespace ui_main_screen_v3 {

// Builds the dashboard into the given parent (a fresh blank screen from
// lv_obj_create(NULL), same convention as the other dashboards).
lv_obj_t *create(lv_obj_t *parent);

// ---- top bar (same data and formats as ui_dashboard_chrome) ----
void set_wifi_connected(bool connected);                       // icon + "연결됨" / "미연결"
void set_weather(const char *summary, float outdoor_c);        // e.g. "외기", 22.0f
void set_time(int year, int month, int day, int hour24, int minute); // "2026/11/02 PM 03:30"
void set_filter_status(const char *text, bool ok);

// AQI 0-500 (-1 = no reading) and its AQI::Level (0 none, 1 good,
// 2 normal, 3 bad, 4 very bad): number, label, ring colour / glow / fill.
void set_aqi(int aqi, int level);

// Ring centre readout. temp_c <= -99 or humidity_pct < 0 shows "--".
void set_indoor(float temp_c, int humidity_pct);

// Mode button: the current mode name (e.g. "전열 모드", "양압 모드 +8%"), lit while
// running. detail = optional small second line (pressure modes: both airflows
// and "CO₂ 부스트"), "" = none.
void set_mode(const char *mode_text, bool running, const char *detail);

// The one shared fan speed 0-3 (0 = off) and fan error (either fan).
void set_fan(int level, bool err);

// Middle panel: each fan's VSP at the current speed, in PLC units of
// 0.05 V (48 -> "2.40V"); 0 = this fan is off / unknown -> "--".
void set_fan_vsp(int supply_units, int exhaust_units);

// Reservation row: type 0 none, 1 start (가동예약), 2 stop (정지예약);
// minutes = reservation time.
void set_reservation(int type, int minutes);

// Bottom cards (same items and units as the A/B bottom bar); any value < 0
// shows "--". The Temp card follows set_indoor().
void set_sensors(int pm25, int pm10, int co2, int tvoc_ppb, int co_ppm);

// Small heater icon in the top bar only while the main board reports the heater
// running (D6 / E5); hidden while heater use is only set (user 2026-12-22).
void set_heater(bool on, bool running);

// Lock icon under the 급기 / 배기 labels while the ERV is locked (잠금).
void set_lock(bool locked);

// AI mode only: the 20-minute forecast panel replaces the fan and timer rows.
// Order: CO₂ ppm, PM2.5, PM10 µg/m³, TVOC ppb, temp °C, RH %. accuracy_pct
// is shown once ready ("정확도 92%"), before that "준비 중". show = false
// brings the fan and timer rows back.
void set_ai_forecast(bool show, const bool valid[6], const float value[6], int accuracy_pct, bool ready);

// ▲ / ▼ pick a row of the 환기 card (▲ first: 모드, ▼ first: 예약; then
// 모드 <-> 풍량 <-> 예약). On 모드 / 풍량, ◀ ▶ change the mode (전열 모드 /
// 바이패스 / 청정 / 자동 / AI) or the fan (약 / 중 / 강): shown at once, sent
// only with OK (Back cancels). On 예약, OK asks main.cpp to
// open 예약 설정. ◀ ▶ change the dashboard only with nothing picked: Back
// (or 30 s without a key) drops the pick first. AI mode: only the 모드 row.
enum KeyResult { KEY_NOT_USED, KEY_USED, KEY_OPEN_TIMER };
KeyResult handle_key(touch::Button b);

// No row picked yet: short OK on the dashboard (main.cpp) starts on 모드.
void enter_default();

// A row (모드 / 풍량 / 예약) is picked: the power key switches the ERV (main.cpp).
bool has_pick();

} // namespace ui_main_screen_v3
