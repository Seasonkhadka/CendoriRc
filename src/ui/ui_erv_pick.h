/*
 * ◀ ▶ on a dashboard's 모드 / 풍량 (dashboards A and C): the picked value is
 * shown at once and sent only when the user presses OK (send()); Back or the
 * dashboard's idle time drops it (cancel()). Stepping past 바이패스 / AI sends
 * nothing. One shared state: only one dashboard is on screen at a time.
 *
 * Modes: 전열 모드 / 바이패스 / 청정 / 자동 / AI (환기 설정's row; modes this unit
 * does not have are skipped). Fan: 약 / 중 / 강, no wrap; not while the ERV
 * picks the fan itself (자동 / AI / 양압·음압).
 */
#pragma once

#include <stdint.h>

namespace ui_erv_pick {

const char *mode_name(int mode);  // 0..4, in the UI language

// One step; returns the waiting value. step_fan returns -1 (nothing waits)
// while the fan is the ERV's own.
int step_mode(int dir);
int step_fan(int dir);

int pending_mode();  // -1 = none
int pending_fan();   // -1 = none
bool has_pending();

void send();    // mode first, then fan; nothing waits afterward
void cancel();  // nothing sent

} // namespace ui_erv_pick
