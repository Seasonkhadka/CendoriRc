#pragma once
/*
 * Development-only: vector-tick load bench on the real RGB panel.
 * Serial:  vec            (sweep n x period)
 *          vec 66 80      (n ticks, period ms, 2 s)
 *          vec 66 80 1    (n, period ms, seconds)
 */
#include "dev/dev_tools.h"

namespace vec_bench {

void command(const char *line);  // console task: queue a run
void poll();                     // UI task (appLoop): run if queued

}  // namespace vec_bench
