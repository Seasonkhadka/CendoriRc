#include "power_led.h"

#include <stdio.h>

#include "port/esp_time.h"
#include "port/i2c_bus.h"

namespace power_led {

namespace {

// MP3326 / MPQ3326B register map (datasheet "I2C REGISTER MAP").
constexpr uint8_t kAddr = 0x30;     // 0b0110 A3..A0, RADDR = 0 -> 0000
constexpr uint8_t kDevCon = 0x01;   // FLTEN LATCH STH[1:0] SLEW[1:0] PS_EN EN
constexpr uint8_t kChnEn1 = 0x04;   // CH16EN .. CH9EN
constexpr uint8_t kChnEn2 = 0x05;   // CH8EN .. CH1EN
constexpr uint8_t kIledCh1 = 0x0A;  // ILED_CHx = 0x0A + 3(x-1), then DPWM_x_1 (PWM[3:0]), DPWM_x_2 (PWM[11:4])

// DEV_CON: FLTEN 1, LATCH 0 (hiccup on a fault), STH = 11 (5V short
// threshold: a red LED on +5V leaves ~3V on its pin, which the default 3V
// threshold would call a short), no slew, no phase shift.
constexpr uint8_t kDevConOff = 0x80 | 0x30;
constexpr uint8_t kDevConOn = kDevConOff | 0x01;

enum Col : uint8_t { R, G, B, W };
struct Chan {
  uint8_t ch;  // 1..16
  Col col;
};
constexpr Chan kChans[] = {
    {1, R},  {2, B},  {3, G},   // RGB1
    {4, R},  {5, B},  {6, G},   // RGB2
    {10, R}, {11, B}, {12, G},  // RGB4
    {13, R}, {14, B}, {15, G},  // RGB5
    {16, W},                    // LED9 white
};

bool s_want = false;
int8_t s_applied = -1;  // -1: chip not set up yet
uint32_t s_lastTryMs = 0;
bool s_tried = false;

bool wr(uint8_t reg, uint8_t val) {
  const uint8_t b[2] = {reg, val};
  return i2c_bus::writeBytes(kAddr, b, 2);
}

uint8_t level(Col c) {
  const uint32_t rgb = PWR_LED_RGB;
  const uint32_t comp = c == R ? (rgb >> 16) & 0xFF : c == G ? (rgb >> 8) & 0xFF : c == B ? rgb & 0xFF : 0xFF;
  return (uint8_t)((uint32_t)PWR_LED_LEVEL * comp / 255);
}

// Channel enables + currents + full PWM; the chip stays off (EN = 0).
bool setup() {
  uint16_t mask = 0;
  for (const Chan &c : kChans) mask |= (uint16_t)(1u << (c.ch - 1));
  bool ok = wr(kDevCon, kDevConOff) && wr(kChnEn1, (uint8_t)(mask >> 8)) && wr(kChnEn2, (uint8_t)mask);
  for (const Chan &c : kChans) {
    const uint8_t base = (uint8_t)(kIledCh1 + 3 * (c.ch - 1));
    ok = ok && wr(base, level(c.col)) && wr(base + 1, 0x0F) && wr(base + 2, 0xFF);
  }
  return ok;
}

}  // namespace

void setOn(bool on) { s_want = on; }

void tick() {
  if (s_applied == (int8_t)s_want) return;
  const uint32_t now = millis();
  if (s_tried && now - s_lastTryMs < 1000) return;  // failed write: retry each 1 s
  s_tried = true;
  s_lastTryMs = now;
  // Set up again every time: the chip resets its registers on +5V UVLO.
  const bool ok = setup() && (!s_want || wr(kDevCon, kDevConOn));
  if (ok) {
    s_applied = (int8_t)s_want;
    printf("[LED] power key light %s\n", s_want ? "on" : "off");
  } else if (s_applied == -1) {
    printf("[LED] MP3326 (0x30) not answering\n");
    s_applied = -2;  // keep retrying quietly
  }
}

}  // namespace power_led
