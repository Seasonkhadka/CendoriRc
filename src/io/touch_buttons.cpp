#include "touch_buttons.h"

#include "port/esp_time.h"
#include "port/i2c_bus.h"

namespace touch {

namespace {

constexpr uint8_t kBtnCount = static_cast<uint8_t>(Button::Count);
constexpr uint8_t kDebounceMs = 30;

bool s_pressed[kBtnCount] = {};
uint32_t s_lastChangeMs[kBtnCount] = {};
Callback s_callback = nullptr;

// ANMG08KPL1 touch IC, confirmed by datasheet + on-board verification:
// I2C address 0x24, output-data register 0x2A, bit N = CS(N+1) = 1 when
// touched. Bit order (0..7 = CS1..CS8) already matches the Button enum
// above (Back..Power), so the raw byte can be used directly as the mask.
constexpr uint8_t kTouchAddr = 0x24;
constexpr uint8_t kOutputDataReg = 0x2A;

// LED drive on D1..D8 (ANSG08-family datasheet 8.2.12 / 8.2.13):
// 0x4F port_mode, bit7 pmod_d8: 0 parallel output, 1 LED drive mode.
// 0x46 PWM_ctrl4, bits 7..4 pwm_d8 (0000 min .. 1111 max low duty), 3..0 pwm_d7.
// D8 sinks LED8 (+3.3V_T -> LED -> R87 470R -> D8). D7 is strapped to GND
// on this board, so pwm_d7 / pmod_d7 stay 0.
constexpr uint8_t kPortModeReg = 0x4F;
constexpr uint8_t kPwmCtrl4Reg = 0x46;
constexpr uint8_t kPmodD8 = 0x80;
constexpr uint8_t kPwmD8Max = 0xF0;

bool s_ledWant = false;
int8_t s_ledApplied = -1;  // -1: not written yet
uint32_t s_ledRetryMs = 0;

void apply_power_led(uint32_t now) {
  if (s_ledApplied == (int8_t)s_ledWant) return;
  if (s_ledApplied != -1 && now - s_ledRetryMs < 1000) return;  // failed write: retry each 1 s
  s_ledRetryMs = now;
  const uint8_t pwm[2] = {kPwmCtrl4Reg, (uint8_t)(s_ledWant ? kPwmD8Max : 0)};
  const uint8_t mode[2] = {kPortModeReg, (uint8_t)(s_ledWant ? kPmodD8 : 0)};
  if (i2c_bus::writeBytes(kTouchAddr, pwm, 2) && i2c_bus::writeBytes(kTouchAddr, mode, 2))
    s_ledApplied = (int8_t)s_ledWant;
  else if (s_ledApplied == -1)
    s_ledApplied = (int8_t)!s_ledWant;  // try again after the retry delay
}

uint8_t read_raw_mask() {
  uint8_t reg = kOutputDataReg;
  uint8_t val = 0x00;
  if (i2c_bus::writeThenRead(kTouchAddr, &reg, 1, &val, 1) != 1) return 0x00; // bus error -> nothing pressed
  return val;
}

} // namespace

void init() {
  // i2c_bus::begin() happens once in main.cpp - this is the same shared
  // sensor bus (SDA=40/SCL=41) that sensors.cpp also uses.
}

void poll() {
  uint8_t mask = read_raw_mask();
  uint32_t now = millis();
  apply_power_led(now);

  for (uint8_t i = 0; i < kBtnCount; i++) {
    bool raw = mask & (1 << i);

    if (raw != s_pressed[i]) {
      if (now - s_lastChangeMs[i] >= kDebounceMs) {
        s_pressed[i] = raw;
        s_lastChangeMs[i] = now;
        if (raw) {
          if (s_callback) s_callback(static_cast<Button>(i));
        }
      }
    } else {
      s_lastChangeMs[i] = now;
    }
  }
}

bool isPressed(Button b) { return s_pressed[static_cast<uint8_t>(b)]; }
void onPress(Callback cb) { s_callback = cb; }
void setPowerLed(bool on) { s_ledWant = on; }

} // namespace touch
