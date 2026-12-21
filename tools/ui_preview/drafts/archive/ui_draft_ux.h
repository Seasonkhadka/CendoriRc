#pragma once
/*
 * Simulator-only interactive UX layout drafts comparing 3 physical 8-button
 * navigation architectures (NOT linked into firmware src/):
 *   - Direction A (create_a): 1D Linear Rail (no nested OK; Up/Down select, Left/Right change)
 *   - Direction B (create_b): 2x2 Large Tiles (max 2 clicks; OK cycles Air / AI / Commissioning)
 *   - Direction C (create_c): Bottom Physical-Button 1:1 Dock (Up/Down direct control, Left/Right tabs)
 */
#include <lvgl.h>
#include "io/touch_buttons.h"

namespace ui_draft_ux {

lv_obj_t *create_a(lv_obj_t *parent);
lv_obj_t *create_b(lv_obj_t *parent);
lv_obj_t *create_c(lv_obj_t *parent);

// Interactive 8-button handlers (active when jumped to from the "시안" tab)
bool handle_key_a(touch::Button b);
bool handle_key_b(touch::Button b);
bool handle_key_c(touch::Button b);

// Preset selectors for static gallery snapshots (0 = default view, 1 = alt view e.g. AI/Commissioning)
void set_preset_a(int preset);
void set_preset_b(int preset);
void set_preset_c(int preset);

}  // namespace ui_draft_ux
