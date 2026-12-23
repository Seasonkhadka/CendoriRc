/*
 * When the RS-485 (AIM) side may transmit: only in the PLC 충전 window right
 * after our own PLC reply ends (user spec 2026-12-22, values in
 * aim/AimConfig.h). plc_link marks the reply end, plc_protocol marks every
 * PLC burst (sync), aim_uart waits for a window before each request.
 * Also keeps the AIM timing numbers for the 10 s PLC health line.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace plc_window {

void init();

// plc_link: the last bit of our PLC reply left the wire (esp_timer us).
void replyEnded(int64_t txEndUs);
// plc_protocol: a burst got no reply from us (not decoded, nothing to send,
// reply skipped): the slot is anchored to where our reply would have ended,
// so the AIM still gets its slot when PLC decode is poor (user 2026-12-22).
void slotAt(int64_t anchorUs);
// plc_protocol: a PLC burst ended (esp_timer us).
void burstSeen(int64_t endUs);
// A PLC burst within the last AIM_PLC_SYNC_MS.
bool synced();
// PLC timing measurement ("plctime"): no AIM frame at all while blocked.
void setAimBlocked(bool on);
bool aimBlocked();

// Blocks until the next usable window (at most maxWaitMs). True: transmit
// now; the whole transaction must end by *deadlineUs.
bool wait(uint32_t maxWaitMs, int64_t *deadlineUs);

// AIM timing for the health line. delayMs = TX end -> first RX byte, -1 = no
// answer at all; fit = complete before the window ended.
void noteAim(int delayMs, bool fit);
void noteNoWindow();  // a request found no window (no sync / no reply cycle)
// " | AIM ..." for the last period, then reset. Empty when nothing happened.
void takeStats(char *out, size_t n);

}  // namespace plc_window
