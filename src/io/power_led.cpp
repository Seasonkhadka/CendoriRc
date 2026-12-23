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
    {7, R},  {8, B},  {9, G},   // RGB3
    {10, R}, {11, B}, {12, G},  // RGB4
    {13, R}, {14, B}, {15, G},  // RGB5
    {16, W},                    // LED9 white
};

// wanted / applied state: 0 off, 1 on (normal), 2 on (AI yellow)
int8_t s_want = 0;
int8_t s_applied = -1;  // -1: chip not set up yet
uint32_t s_lastTryMs = 0;
bool s_tried = false;
bool s_scanned = false;
bool s_absent = false;  // U15 did not answer the boot probe: one log line, then only a quiet probe
uint32_t s_lastProbeMs = 0;

uint8_t rd(uint8_t reg) {
  uint8_t v = 0xEE;  // 0xEE in the log = no answer
  i2c_bus::writeThenRead(kAddr, &reg, 1, &v, 1);
  return v;
}

// Boot check: which I2C devices answer, and does U15 answer at 0x30.
void scan() {
  printf("[LED] I2C scan:");
  for (uint8_t a = 0x08; a < 0x78; a++)
    if (i2c_bus::probe(a)) printf(" 0x%02X", a);
  printf("\n");
  if (!i2c_bus::probe(kAddr)) {
    // Logged once (user 2026-12-22); no register reads / writes to a missing chip.
    printf("[LED] MP3326 (0x30) not answering: power key light not used (checked again every 10 s, quietly)\n");
    s_absent = true;
    return;
  }
  printf("[LED] U15 0x30 answers, reset regs: 01h=%02X 04h=%02X 05h=%02X 37h=%02X\n", rd(kDevCon), rd(kChnEn1),
         rd(kChnEn2), rd(0x37));
}

bool wr(uint8_t reg, uint8_t val) {
  const uint8_t b[2] = {reg, val};
  return i2c_bus::writeBytes(kAddr, b, 2);
}

uint8_t level(Col c) {
  const bool ai = s_want == 2;
  const uint32_t rgb = ai ? PWR_LED_RGB_AI : PWR_LED_RGB;
  // White LED9: on in normal mode at its own (lower) level, off in AI mode so the
  // yellow is not washed out (as before 2026-12-16).
  const uint32_t comp = c == R ? (rgb >> 16) & 0xFF : c == G ? (rgb >> 8) & 0xFF : c == B ? rgb & 0xFF
                                                                                        : ai ? 0 : PWR_LED_WHITE;
  return (uint8_t)((uint32_t)PWR_LED_LEVEL * comp / 255);
}

// Channel enables + currents + full PWM; the chip stays off (EN = 0).
bool setup() {
  uint16_t mask = 0;  // off: every channel disabled too (not only EN = 0)
  if (s_want)
    for (const Chan &c : kChans) mask |= (uint16_t)(1u << (c.ch - 1));
  bool ok = wr(kDevCon, kDevConOff) && wr(kChnEn1, (uint8_t)(mask >> 8)) && wr(kChnEn2, (uint8_t)mask);
  for (const Chan &c : kChans) {
    const uint8_t base = (uint8_t)(kIledCh1 + 3 * (c.ch - 1));
    ok = ok && wr(base, level(c.col)) && wr(base + 1, 0x0F) && wr(base + 2, 0xFF);
  }
  return ok;
}

}  // namespace

void setOn(bool on, bool ai) { s_want = on ? (ai ? 2 : 1) : 0; }

void tick() {
  if (!s_scanned) {
    s_scanned = true;
    scan();
  }
  const uint32_t now = millis();
  if (s_absent) {  // one address probe every 10 s; nothing else is sent
    if (now - s_lastProbeMs < 10000) return;
    s_lastProbeMs = now;
    if (!i2c_bus::probe(kAddr)) return;
    s_absent = false;
    s_applied = -1;
    printf("[LED] MP3326 (0x30) answers now\n");
  }
  if (s_applied == s_want) return;
  if (s_tried && now - s_lastTryMs < 1000) return;  // failed write: retry each 1 s
  s_tried = true;
  s_lastTryMs = now;
  // Set up again every time: the chip resets its registers on +5V UVLO.
  const bool ok = setup() && (!s_want || wr(kDevCon, kDevConOn));
  if (ok) {
    s_applied = s_want;
    printf("[LED] power key light %s, read back: 01h=%02X 04h=%02X 05h=%02X 37h=%02X 39h=%02X\n",
           s_want == 2 ? "on (AI yellow)" : s_want ? "on" : "off", rd(kDevCon), rd(kChnEn1), rd(kChnEn2), rd(0x37), rd(0x39));
  } else if (s_applied == -1) {
    printf("[LED] MP3326 (0x30) not answering\n");
    s_applied = -2;  // keep retrying quietly
  }
}

}  // namespace power_led
