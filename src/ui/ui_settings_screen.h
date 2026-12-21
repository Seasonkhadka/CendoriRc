/*
 * Settings screen: breadcrumb header, 7-item sidebar (8 with the Samsung AC
 * link: + 냉난방 설정), dynamic content
 * panel, footer button legend. Airflow, Schedule, Wi-Fi and Filter
 * sections are fully designed.
 *
 * Button model (wired from main.cpp while this screen is open):
 *
 *   LEFT SIDEBAR
 *     Up / Down  -> select_next() / select_prev() (or engineer_* while nested)
 *     OK / Right -> enter the right-hand panel (or Engineer Mode from its portal)
 *     Back       -> leave settings (or exit Engineer Mode)
 *
 *   RIGHT PANEL (after OK)
 *     Up / Down / Left / Right -> move the highlight and change the focused value
 *     OK         -> save the working values and return to the sidebar
 *     Back       -> discard changes and return to the sidebar
 *
 * Engineer Mode (last menu item) is a locked sub-area: selecting it in the outer
 * sidebar shows a simple "portal" panel (OK to enter), which replaces the
 * whole sidebar + breadcrumb with its own nested 2-item sub-navigation
 * (ID / VSP / PIN / 삼성 연동). From that nested sidebar, OK enters the right panel
 * the same way as the outer pages.
 */
#pragma once

#include <lvgl.h>

#include "net/WifiDto.h"
#include "rc/RcDto.h"

namespace ui_settings_screen {

lv_obj_t *create();

// RC state refresh (UI task only). Redraws the panel if settings is shown.
void set_state(const RcDto &state);

// Call right after the settings screen is loaded from a dashboard: redraws
// the menu and the page preview from the live state (changes made while it
// was hidden were not drawn). UI task only.
void on_show();

// 0 가동 예약 / 1 정지 예약 / 2 취침 / 3 취소 (sidebar preview or in-panel pick).
int reservation_type();

// Switches the outer sidebar selection / content panel directly (0-6:
// Airflow, Schedule, Wi-Fi, Filter, Clock, Language, Engineer Mode). No-op
// while nested in Engineer Mode, or while the right-hand panel is being edited.
void select_menu(int idx);

// From dashboard C (after the screen is loaded and on_show()): opens 예약 설정
// on the timer tab with its right panel entered. Back returns to the sidebar.
void open_timer();

void select_next();
void select_prev();

void enter_engineer();
void exit_engineer();

void engineer_select_next();
void engineer_select_prev();

// Samsung AC events (AcController): the sidebar gains / loses 냉난방 설정
// with the link, and the AC pages redraw. UI task only.
void ac_changed();

// True once after a new language was saved on the Language page. main.cpp
// then rebuilds every screen (labels are read when a screen is built).
bool take_language_changed();

// True once after OK on 예약 > 취침 was applied: main.cpp shows the main screen.
bool take_go_home();

// Breadcrumb clock (RTC date + time), "2026/10/27 AM/PM hh:mm".
void set_time(int year, int month, int day, int hour24, int minute);

// Wi-Fi state (WifiController data callback, UI task only): breadcrumb icon
// and the Wi-Fi page (status, QR setup, network list, password keyboard).
void set_wifi_state(const WifiDto &state);

// Physical-button handlers. main.cpp calls these while settings is open.
// handle_back() returns true if settings consumed the key (stay on this
// screen). Returns false when Back should leave settings entirely.
// Hold-to-repeat: true when holding this arrow key (0 Up, 1 Down, 2 Left,
// 3 Right) steps a number on the current page: ID, VSP value, timer minutes,
// weekly schedule hour / minute, clock.
bool key_repeats(int dir);
void handle_up();
void handle_down();
void handle_left();
void handle_right();
void handle_ok();
bool handle_back();

} // namespace ui_settings_screen
