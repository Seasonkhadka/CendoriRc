#pragma once
/*
 * Simulator-only bright remodeled-home main-screen drafts.
 * NOT linked into firmware src/ — shown only in the "시안" tab.
 *
 *   create_keep() : current firmware layout (화면 4 text) + bright home skin + motion
 *   create_flow() : new layout — large indoor hero + airflow motion stage + controls
 *   create_vent() : new layout for AC-off dashboards (화면 1 text: 급기 / 배기)
 */
#include <lvgl.h>
#include "io/touch_buttons.h"

namespace ui_draft_home {

lv_obj_t *create_keep(lv_obj_t *parent);
lv_obj_t *create_flow(lv_obj_t *parent);
lv_obj_t *create_vent(lv_obj_t *parent);

bool handle_key_keep(touch::Button b);
bool handle_key_flow(touch::Button b);
bool handle_key_vent(touch::Button b);

void tick();  // advance motion (called from sim pump)

}  // namespace ui_draft_home
