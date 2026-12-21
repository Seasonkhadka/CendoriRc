/*
 * Physical capacitive button input (touch IC U14, ANMG08KPL1, 8ch, I2C on
 * the shared sensor bus SDA=40/SCL=41 - no INT line, it's NC on this board).
 *
 * Button <-> touch pad <-> IC channel mapping, per the board's physical
 * silkscreen:
 *   Back=TC1/CS1  Ok=TC2/CS2  Right=TC3/CS3  Down=TC4/CS4
 *   Up=TC5/CS5    Left=TC6/CS6  Setting=TC7/CS7  Power=TC8/CS8
 *
 * Protocol (per datasheet + on-board verification): I2C address 0x24,
 * output-data register 0x2A, bit N = CS(N+1), 1 = touch detected.
 *
 * With no INT line the IC has to be read. A small task of its own reads it
 * every 10 ms, so a short tap is caught even while the app loop is busy
 * (screen slide, big redraw): the press is kept and poll() hands it to the
 * callback on the next loop. Before, the loop read the keys itself and a
 * tap that started and ended during a slide was lost.
 */
#pragma once

#include <stdint.h>

#include "dev/dev_tools.h"

namespace touch {

enum class Button : uint8_t {
  Back = 0,
  Ok,
  Right,
  Down,
  Up,
  Left,
  Setting,
  Power,
  Count
};

using Callback = void (*)(Button);

void init();  // starts the reading task (after i2c_bus::begin)
void poll();  // call every loop() iteration: fires the callback for kept presses

bool isPressed(Button b);
// Registers a callback fired once per button on the press edge.
void onPress(Callback cb);

// Drops a kept press of this button that poll() has not handed out yet.
// After a screen slide: ◀ ▶ tapped while the screen moved do not move it
// again (one press = one screen, 밀림 방지).
void discard(Button b);

#if RC_DEV_TOOLS
// Simulates pressing the buttons in `mask` (bit = static_cast<uint8_t>(Button))
// for `holdMs` ms (development build only, driven by serial "key" command).
void injectMask(uint8_t mask, uint32_t holdMs = 80);
#endif

} // namespace touch
