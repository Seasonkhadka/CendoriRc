/*
 * Dashboards A and B with the Samsung AC link ON: the right card splits into the
 * 냉난방 block (AIM-A19N, AcController) and the 환기 block (ERV, RcDto).
 * main.cpp shows it in dashboard A's place; with the link OFF, or after the
 * lost-link popup is closed, the normal dashboard A is shown.
 * Layout: "AI컨트롤러_UI추가협의안_삼성실내기연동_261109.pptx" slides 5-12.
 *
 * Every value comes from AcController / RcDto. No AC data yet -> "--" and
 * "Searching..."; link lost -> the last values in grey. The AI status line
 * object is kept but hidden (AI integration comes later).
 *
 * Keys (only while this dashboard is shown):
 *   ▲ ▼     frame 냉난방 / 환기 (none at first; link off: 환기 only)
 *            editing: field (AC: set temp -> mode -> fan; 환기: mode -> fan)
 *   ◀ ▶     editing: change value (fan 약 / 중 / 강 does not wrap)
 *            framed, not editing: nothing; no frame: other dashboard
 *   OK       no frame: short = frame 냉난방 (환기 only if the link is off);
 *            framed: edit the block; editing: save / send
 *   OK 2 s   no frame: main dashboard (main.cpp)
 *   Power    framed (or editing): that device ON / OFF, the screen stays on
 *            (power_key(), main.cpp). No frame: main.cpp dims the screen light
 *            and brings it back (user 2026-12-22; OK 2 s no longer switches a device).
 *   Back     editing: cancel; framed: drop the frame
 *   Popups (통신 끊김 / 에어컨 에러): OK closes, the top-bar warning stays.
 */
#pragma once

#include <lvgl.h>

#include "aim/AcState.h"
#include "io/touch_buttons.h"

class RcDto;

namespace ui_main_screen_samsung {

lv_obj_t *create(lv_obj_t *parent);

// Dashboard B with the AC connected uses this same screen with B's trend
// card docked as the left card (main.cpp): hide the own AQI gauge card
// and dock into mid_row() at left_card_width().
lv_obj_t *mid_row();
lv_coord_t left_card_width();
void show_own_aqi(bool show);

// Live AQI card, same data as dashboard A.
void set_aqi(int aqi, const char *label, uint32_t color);
void set_indoor(float temp_c, int humidity_pct);

// AcController::snapshot() - call when AcController reports events.
void set_ac(const aim::AcState &s);

// RC state for the 환기 block; badge = the mode text dashboard A shows.
void set_erv(const RcDto &rc, const char *badge);

// What the link means for navigation (main.cpp picks dashboard A's form):
//   LINK_OFF        삼성 연동 OFF                    -> normal dashboard A
//   LINK_CONNECTED  AC answers / AIM still searching -> split (this screen)
//   LINK_LOST_POPUP link lost, popup due             -> split + popup
//   LINK_LOST       popup closed (OK / 10 s)         -> normal dashboard A
enum LinkView { LINK_OFF, LINK_CONNECTED, LINK_LOST_POPUP, LINK_LOST };
LinkView link_view();

// A new AC error is waiting for its popup (main.cpp brings dashboard C
// back to the AC dashboard so the user sees it).
bool error_popup_due();

// Key press while this dashboard is shown. Returns true if used; false
// lets the caller do its normal dashboard action (◀ ▶ = other dashboard).
bool handle_key(touch::Button b);

// No card framed yet: short OK on the dashboard (main.cpp) frames 냉난방,
// or 환기 when the AC link is off.
void enter_default();

// Power key: a framed card's device ON / OFF (editing is dropped). Returns
// false when no card is framed (or a popup is up): main.cpp then dims or
// brightens the screen light only.
bool power_key();

}  // namespace ui_main_screen_samsung
