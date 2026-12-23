/*
 * Exhibition demo: no ERV / AIM on site. Values match the UI simulator
 * (tools/ui_preview/sim_main.cpp). Off unless -DRC_EXHIBIT=1
 * (env:esp32-s3-exhibit).
 */
#pragma once

#ifndef RC_EXHIBIT
#define RC_EXHIBIT 0
#endif

#include "aim/AcState.h"
#include "rc/RcDto.h"

namespace exhibit {

#if RC_EXHIBIT

void init();
inline bool on() { return true; }

aim::AcState acSnapshot();
uint32_t takeAcEvents();
aim::Result setPower(bool on);
aim::Result setMode(aim::Mode m);
aim::Result setTempX10(int t);
aim::Result setFan(uint8_t fan);

void fillRc(RcDto &rc);
void fillSensors(RC::SensorCache &c, int &tvocPpb);

#else

inline void init() {}
inline bool on() { return false; }

inline aim::AcState acSnapshot() { return {}; }
inline uint32_t takeAcEvents() { return 0; }
inline aim::Result setPower(bool) { return aim::Result::NotReady; }
inline aim::Result setMode(aim::Mode) { return aim::Result::NotReady; }
inline aim::Result setTempX10(int) { return aim::Result::NotReady; }
inline aim::Result setFan(uint8_t) { return aim::Result::NotReady; }

inline void fillRc(RcDto &) {}
inline void fillSensors(RC::SensorCache &, int &) {}

#endif

}  // namespace exhibit
