/*
 * Text shared by the dashboards and settings: VSP volts, date-time, the
 * start / stop timer line.
 */
#pragma once

#include <lvgl.h>
#include <stddef.h>

namespace ui_format {

// VSP in 0.05 V units -> "2.40V"; 0 or less -> "--".
void vsp(char *buf, size_t n, int units);

// 12-hour clock: 13 -> 1, 0 -> 12.
int hour12(int hour24);
const char *ampm(int hour24);  // "AM" / "PM"

// "01:33 PM"
void clock(char *buf, size_t n, int hour24, int minute);

// "2026/11/17 01:33 PM"
void datetime(char *buf, size_t n, int year, int month, int day, int hour24, int minute);

// Timer type 1 -> 가동예약, 2 -> 정지예약, 3 -> 취침 모드 (8 h countdown).
const char *timer_name(int type);

// Dashboards A / B timer row: "가동예약 0:10", "취침 모드 8:00"; invisible
// (keeps its space) when type is not 1..3.
void timer_row(lv_obj_t *row, lv_obj_t *label, int type, int minutes);

// Mode badge names by RC::UiMode index (전열 모드, 바이패스, 청정, 자동, AI, 양압,
// 음압, 바이패스 양압, 바이패스 음압); out of range -> "".
const char *mode_ko(int ui_mode);
const char *mode_en(int ui_mode);

} // namespace ui_format
