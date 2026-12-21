/*
 * Samsung AC as seen through the AIM-A19N. Raw register values plus the
 * bookkeeping the UI needs (what is valid, what is being applied, what
 * failed). Pure data: copied out of AcController under its mutex.
 */
#pragma once

#include <stdint.h>

#include "AimConfig.h"

namespace aim {

// PDU address (zero based) - Samsung 2024 SAC guidebook.
enum Reg : uint8_t {
  R_COMM = 0,        // 04 R   0 = OK, 1 = AIM <-> AC link lost
  R_TYPE = 1,        // 04 R   unit type
  R_POWER = 2,       // 03/06  0 off, 1 on
  R_MODE = 3,        // 03/06  Mode
  R_FAN = 4,         // 03/06  0 auto, 1 low 약, 2 mid 중, 3 high 강 (AIM manual; user 2026-12-17)
  R_SWING = 5,       // 03/06
  R_SET = 6,         // 03/06  set temp x10
  R_ROOM = 7,        // 04 R   room temp x10, signed
  R_REMOTE = 8,      // 03/06  handheld remote 0 prohibited, 1 allowed
  R_FILTER = 9,      // 04 R   1 = clean filter
  R_FILTER_CLR = 10, // 06 W   write 1
  R_ERROR = 11,      // 04 R   0 / 100..900
  R_BUZZER = 12,     // 06 W
  R_PURIFY = 16,     // 03/06
  REG_COUNT = 17
};

constexpr uint32_t bit(uint8_t r) { return 1u << r; }

enum class Link : uint8_t {
  Off,        // Samsung link disabled - nothing on the bus
  Searching,  // no valid data yet (startup / AIM still looking for the AC)
  Ok,         // reg 0 == 0, values trusted, control possible
  AimLost,    // reg 0 == 1 after having been OK (AIM <-> AC)
  NoReply     // AIM itself does not answer (3 tries)
};

enum class Mode : uint8_t { Auto = 0, Cool, Dry, Fan, Heat };

// Who asked for a change. Compressor protection limits Schedule / Auto
// (future AI); the user is never limited.
enum class Source : uint8_t { User, Schedule, Auto };

enum class Result : uint8_t {
  Ok,           // queued (or a queued value cancelled because it matched the AC again)
  Unchanged,    // already that value - nothing sent
  NotReady,     // link not OK / no data yet
  OutOfRange,
  NotInMode,    // set temp in Fan mode
  Unsupported,  // feature flag off or the AIM answered with an exception
  Guarded       // compressor min run / stop time not over (non-user source)
};

// Events (bit mask, AcController::takeEvents / callback).
enum : uint32_t {
  EV_LINK = 1u << 0,
  EV_VALUES = 1u << 1,
  EV_APPLIED = 1u << 2,
  EV_APPLY_FAILED = 1u << 3,
  EV_ERROR = 1u << 4,     // reg 11 changed
  EV_FILTER = 1u << 5,    // reg 9 changed
  EV_TEST_DONE = 1u << 6,
};

struct AcState {
  Link link = Link::Off;
  bool everValid = false;            // one full poll with reg 0 == 0 done
  uint16_t reg[REG_COUNT] = {};      // last polled values
  uint32_t validMask = 0;            // registers read at least once
  uint32_t pendingMask = 0;          // "Applying…": want[] not confirmed yet
  uint16_t want[REG_COUNT] = {};
  uint32_t failedMask = 0;           // last apply gave up (cleared by the next change)
  uint32_t refusedMask = 0;          // part of failedMask: cool <-> heat refused after all retries
  uint32_t unsupportedMask = 0;      // AIM answered with an exception
  uint32_t powerSinceMs = 0;         // last power change seen (compressor protection)

  bool controllable() const { return link == Link::Ok && everValid; }
  bool dataShown() const { return everValid; }  // greyed out unless controllable()
  uint16_t shown(Reg r) const { return (pendingMask & bit(r)) ? want[r] : reg[r]; }
  bool applying(Reg r) const { return (pendingMask & bit(r)) != 0; }

  bool power() const { return shown(R_POWER) != 0; }
  Mode mode() const { return shown(R_MODE) <= 4 ? (Mode)shown(R_MODE) : Mode::Auto; }
  uint8_t fan() const { return (uint8_t)shown(R_FAN); }
  bool swing() const { return shown(R_SWING) != 0; }
  int setX10() const { return (int)shown(R_SET); }
  int roomX10() const { return (int16_t)reg[R_ROOM]; }  // two's complement
  bool remoteAllowed() const { return shown(R_REMOTE) != 0; }
  bool filterAlarm() const { return reg[R_FILTER] != 0; }
  uint16_t errorCode() const { return reg[R_ERROR]; }
  bool purify() const { return shown(R_PURIFY) != 0; }
  uint8_t unitType() const { return (uint8_t)reg[R_TYPE]; }
  bool unitIsErv() const {
    const uint8_t t = unitType();
    return (t >= AIM_UNIT_ERV_MIN && t <= AIM_UNIT_ERV_MAX) || t == AIM_UNIT_ERV_PLUS;
  }
};

const char *linkName(Link l);
const char *resultName(Result r);

}  // namespace aim
