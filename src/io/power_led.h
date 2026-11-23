/*
 * Power key light: LED9 (white) + RGB1, RGB2, RGB4, RGB5 behind the power
 * key, all on the MP3326 LED driver U15 (I2C 0x30, ADDR -> GND via R72 0R).
 *
 * U15 channels (schematic sheet 1):
 *   RGB1 R/B/G = LED1/2/3    RGB2 R/B/G = LED4/5/6    (RGB3 = LED7/8/9, not used)
 *   RGB4 R/B/G = LED10/11/12 RGB5 R/B/G = LED13/14/15 LED9 white = LED16
 * The LEDs hang on +5V (the PLC-fed rail that also feeds the backlight), so
 * the current is kept low: PWR_LED_LEVEL.
 */
#pragma once

#include <stdint.h>

// Analog dimming code 0..63 per channel (ILED = code / 63 x ISET full scale,
// R73 100k). Low on purpose: up to 13 channels share the weak +5V rail.
#define PWR_LED_LEVEL 16
// Colour of the four RGB LEDs while on (0xRRGGBB, scales each channel).
#define PWR_LED_RGB 0xFFFFFF

namespace power_led {

// On while the ERV runs. Only stores the wish; tick() writes it.
void setOn(bool on);

// Call every loop() (same task as the other I2C users of the main loop).
void tick();

}  // namespace power_led
