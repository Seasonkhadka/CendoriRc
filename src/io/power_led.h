/*
 * Power key light: LED9 (white) + RGB1..RGB5 behind the power
 * key, all on the MP3326 LED driver U15 (I2C 0x30, ADDR -> GND via R72 0R).
 *
 * U15 channels (schematic sheet 1):
 *   RGB1 R/B/G = LED1/2/3    RGB2 R/B/G = LED4/5/6    RGB3 R/B/G = LED7/8/9
 *   RGB4 R/B/G = LED10/11/12 RGB5 R/B/G = LED13/14/15 LED9 white = LED16
 * U15 EN pin: +5V via R70 2k (always enabled in hardware); the register EN
 * bit and the channel currents are set over I2C by tick().
 */
#pragma once

#include <stdint.h>

// Analog dimming code 0..63 per channel. 63 = the full current set by R73
// (schematic: ILED(mA) = 500 / Riset(kohm) = 5 mA with 100k).
// 32 = about 50 % (red / yellow halved, user 2026-12-18; was 63).
#define PWR_LED_LEVEL 32
// Colour of the five RGB LEDs while on (0xRRGGBB, scales each channel): red.
#define PWR_LED_RGB 0xFF0000
// AI mode: RGB LEDs yellow (red + green), white LED9 off (it would wash the yellow out).
#define PWR_LED_RGB_AI 0xFFFF00
// White LED9 level in normal mode, 0..255 of PWR_LED_LEVEL. 0 = off (user
// 2026-12-18: LED9 not used; it was too bright even at 20 %).
#define PWR_LED_WHITE 0

namespace power_led {

// On while the ERV runs (main.cpp uiRefresh). Only stores the wish; tick()
// writes it.
// ai: AI mode colour (PWR_LED_RGB_AI, LED9 off) instead of PWR_LED_RGB + LED9 (PWR_LED_WHITE).
// Only the development build calls this (main.cpp); the product keeps it off.
void setOn(bool on, bool ai = false);

// Call every loop() (same task as the other I2C users of the main loop).
void tick();

}  // namespace power_led
