/*
 * Runs the 주간 예약 entries from the RTC clock (UI task, appLoop).
 * Entries are kept in NVS ("sched" / "week").
 *
 * Ventilation: RcController::setPowerState(). AC: AcController::setPower()
 * with Source::Schedule, so the compressor protection applies; a guarded
 * AC command is retried until the guard time is over (at most
 * kRetryMs), a refused ventilation command is not.
 * Without the RTC nothing runs. An AC target without the Samsung link
 * is skipped.
 */
#pragma once

#include "WeeklySchedule.h"

namespace weekly_scheduler {

void init();  // loads NVS
void tick();  // call often (UI task); acts once per matching minute

const sched::Entry &entry(int i);
void setEntry(int i, const sched::Entry &e);  // saves NVS

}  // namespace weekly_scheduler
