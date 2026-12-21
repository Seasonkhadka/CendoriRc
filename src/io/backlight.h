/*
 * TFT backlight control (TFT_BL -> R11 100R -> MP3302 EN, GPIO46, LEDC ch0).
 *
 * The MP3302 boost converter's input is the same +5V rail PLC power feeds
 * (via BD1/D8/U9) - there's no separate supply for it. Snapping EN straight
 * to its target duty at power-up asks the boost converter for full current
 * at the exact moment the PLC rectifier's own smoothing cap is still
 * charging from cable insertion, and the rail sags enough to blank the
 * panel. init()/set(true) now ramp duty up over kRampMs instead of
 * stepping it, so the two inrushes don't stack. Call tick() every loop()
 * iteration to advance the ramp - it is non-blocking.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

// Fixed backlight level for every unit (no per-unit calibration), percent of
// PWM duty on MP3302 EN. 28 was the old level known safe on PLC power; 50
// made the +5V rail sag and blank the panel. Bench-test on PLC power after
// changing this (watch for flicker / blanking at power-up and while running).
#define BL_LEVEL_PCT 40

namespace backlight {

void init(uint8_t pin, uint8_t ledc_channel = 0);
void set(bool on);
bool isOn();
// Dim (about a quarter of the set brightness) while staying on; set() clears it.
void setDim(bool dim);
bool isDim();
// 0-100 (normally BL_LEVEL_PCT). Lower it if the panel blanks on PLC connect.
void setBrightness(uint8_t percent);
uint8_t brightness();
uint8_t currentDuty();
// PWM frequency on MP3302 EN (default 1000 Hz). Returns false if out of range.
bool setFreq(uint32_t hz);
uint32_t freqHz();

// Non-blocking: advances the power-on soft-start ramp. Call every loop().
void tick();

} // namespace backlight
