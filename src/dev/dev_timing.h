/*
 * Key -> ERV latency log (development build only, see dev_tools.h).
 *
 * When the B5 reply carrying the RC control flag goes out, prints one line:
 *   [DEV] ctrl B5 sent: key +612 ms, change +580 ms, replies before it 0
 * key    = last touch key press -> B5 on the wire
 * change = the control change was queued (RcController TX_CTRL) -> B5 on the wire
 * replies before it = other B5 replies sent while it waited in the queue
 */
#pragma once

#include "dev/dev_tools.h"

#if RC_DEV_TOOLS
#include <stdint.h>

namespace dev_timing {

void key();                     // a touch key was pressed (main.cpp)
void change();                  // TX_CTRL queued (RcController)
void sent(const uint8_t *b5);   // a B5 reply went out (plc_protocol)

}  // namespace dev_timing
#endif
