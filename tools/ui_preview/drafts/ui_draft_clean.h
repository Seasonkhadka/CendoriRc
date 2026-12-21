/*
 * Standalone Simulator-Only Draft Design (NOT linked into firmware src/).
 * Lives strictly under tools/ui_preview/drafts/ so the real firmware and its
 * 4 existing screens remain 100% untouched.
 *
 * Distinct non-overlapping layout:
 *   - Flush full-bleed top status strip (Wi-Fi + Outdoor temp | Clock + Status)
 *   - Left typographic hero panel (Temp + Humidity side-by-side + linear AQI bar, no circular gauge)
 *   - Right twin vertical appliance columns (냉난방 | 환기 side-by-side)
 *   - Bottom unified 5-column air quality instrument rail with vertical hairlines
 */
#pragma once

#include <lvgl.h>

#include "aim/AcState.h"
#include "io/touch_buttons.h"

class RcDto;

namespace ui_draft_clean {

lv_obj_t *create(lv_obj_t *parent);

void set_wifi_connected(bool connected);
void set_heater(bool on, bool running);
void set_weather(const char *summary, float outdoor_c);
void set_time(int year, int month, int day, int hour24, int minute);
void set_filter_status(const char *text, bool ok);

// level: 0 = NONE, 1 = GOOD (blue), 2 = NORMAL (green), 3 = BAD (orange), 4 = VERY_BAD (red)
void set_aqi(int aqi, int level, const char *label);
void set_indoor(float temp_c, int humidity_pct);
void set_sensors(int pm25, int pm10, int co2, int tvoc_ppb, int co);

void set_ac(const aim::AcState &s);
void set_erv(const RcDto &rc, const char *badge);

bool handle_key(touch::Button b);

}  // namespace ui_draft_clean
