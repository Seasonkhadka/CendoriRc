/*
 * Alarm popup on lv_layer_top(), over whichever screen is open (dashboards,
 * settings; the screen stays visible, dimmed). Shown while the ERV reports
 * the fire alarm (E5 function bit).
 */
#pragma once

namespace ui_alarm {

// Show (true) / hide (false) the fire alarm popup. Repeated calls are cheap.
void set_fire(bool active);

}  // namespace ui_alarm
