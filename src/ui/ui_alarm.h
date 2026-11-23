/*
 * Full-screen alarm overlay on lv_layer_top(), above every screen (dashboards,
 * settings). Shown while the ERV reports the fire alarm (E5 function bit).
 */
#pragma once

namespace ui_alarm {

// Show (true) / hide (false) the fire alarm overlay. Repeated calls are cheap.
void set_fire(bool active);

}  // namespace ui_alarm
