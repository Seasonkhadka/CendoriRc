#include "touch_buttons.h"

#include <stdio.h>

#include "dev/dev_tools.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "port/esp_time.h"
#include "port/i2c_bus.h"

namespace touch {

namespace {

constexpr uint8_t kBtnCount = static_cast<uint8_t>(Button::Count);
constexpr uint8_t kDebounceMs = 30;
constexpr uint32_t kScanMs = 10;

// Written by the reading task, read by the app loop (isPressed).
volatile bool s_pressed[kBtnCount] = {};
bool s_physPressed[kBtnCount] = {};
uint32_t s_lastChangeMs[kBtnCount] = {};
Callback s_callback = nullptr;
TaskHandle_t s_task = nullptr;

// Press edges not handed to the callback yet (bit = Button).
portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
uint8_t s_pending = 0;
#if RC_DEV_TOOLS
uint8_t s_injectMask = 0;
uint32_t s_injectUntilMs = 0;
#endif

// ANMG08KPL1 touch IC, confirmed by datasheet + on-board verification:
// I2C address 0x24, output-data register 0x2A, bit N = CS(N+1) = 1 when
// touched. Bit order (0..7 = CS1..CS8) already matches the Button enum
// above (Back..Power), so the raw byte can be used directly as the mask.
constexpr uint8_t kTouchAddr = 0x24;
constexpr uint8_t kOutputDataReg = 0x2A;

uint8_t read_raw_mask() {
  uint8_t reg = kOutputDataReg;
  uint8_t val = 0x00;
  if (i2c_bus::writeThenRead(kTouchAddr, &reg, 1, &val, 1) != 1) return 0x00; // bus error -> nothing pressed
  return val;
}

// A key changes state after it has read the same for kDebounceMs.
void scan() {
  const uint8_t mask = read_raw_mask();
  const uint32_t now = millis();
  uint8_t vmask = 0;
#if RC_DEV_TOOLS
  portENTER_CRITICAL(&s_mux);
  if (s_injectMask) {
    if ((int32_t)(now - s_injectUntilMs) < 0) vmask = s_injectMask;
    else s_injectMask = 0;
  }
  portEXIT_CRITICAL(&s_mux);
#endif
  uint8_t edges = 0;

  for (uint8_t i = 0; i < kBtnCount; i++) {
    const bool raw = mask & (1 << i);

    if (raw != s_physPressed[i]) {
      if (now - s_lastChangeMs[i] >= kDebounceMs) {
        s_physPressed[i] = raw;
        s_lastChangeMs[i] = now;
      }
    } else {
      s_lastChangeMs[i] = now;
    }

    const bool eff = s_physPressed[i] || ((vmask & (1 << i)) != 0);
    if (eff && !s_pressed[i]) edges |= (uint8_t)(1 << i);
    s_pressed[i] = eff;
  }
  if (edges) {
    portENTER_CRITICAL(&s_mux);
    s_pending |= edges;
    portEXIT_CRITICAL(&s_mux);
  }
}

// Same core as the app loop (LVGL), one step higher: it runs even while the
// loop draws. The legacy I2C driver serialises it with the sensor reads.
void scanTask(void *) {
  for (;;) {
    scan();
    vTaskDelay(pdMS_TO_TICKS(kScanMs));
  }
}

#if RC_DEV_TOOLS
const char *name(uint8_t i) {
  static const char *const k[kBtnCount] = {"Back", "Ok", "Right", "Down", "Up", "Left", "Setting", "Power"};
  return i < kBtnCount ? k[i] : "?";
}
#endif

} // namespace

void init() {
  // i2c_bus::begin() happens once in main.cpp - this is the same shared
  // sensor bus (SDA=40/SCL=41) that sensors.cpp also uses.
  if (!s_task && xTaskCreatePinnedToCore(scanTask, "touch", 3072, nullptr, 6, &s_task, 1) != pdPASS) {
    s_task = nullptr;
    printf("[TOUCH] task not started: keys read by the app loop\n");
  }
}

void poll() {
  if (!s_task) scan();  // no task: read here, as before
  portENTER_CRITICAL(&s_mux);
  const uint8_t edges = s_pending;
  s_pending = 0;
  portEXIT_CRITICAL(&s_mux);

  for (uint8_t i = 0; i < kBtnCount; i++) {
    if (!(edges & (1 << i))) continue;
#if RC_DEV_TOOLS
    printf("[TOUCH] %s\n", name(i));
#endif
    if (s_callback) s_callback(static_cast<Button>(i));
  }
}

void discard(Button b) {
  const uint8_t bit = (uint8_t)(1 << static_cast<uint8_t>(b));
  portENTER_CRITICAL(&s_mux);
  const bool had = s_pending & bit;
  s_pending &= (uint8_t)~bit;
  portEXIT_CRITICAL(&s_mux);
#if RC_DEV_TOOLS
  if (had) printf("[TOUCH] %s dropped (pressed while the screen moved)\n", name(static_cast<uint8_t>(b)));
#else
  (void)had;
#endif
}

bool isPressed(Button b) { return s_pressed[static_cast<uint8_t>(b)]; }
void onPress(Callback cb) { s_callback = cb; }

#if RC_DEV_TOOLS
void injectMask(uint8_t mask, uint32_t holdMs) {
  if (!mask) return;
  if (holdMs < 40) holdMs = 40;
  if (holdMs > 10000) holdMs = 10000;
  const uint32_t now = millis();
  portENTER_CRITICAL(&s_mux);
  s_injectMask = mask;
  s_injectUntilMs = now + holdMs;
  portEXIT_CRITICAL(&s_mux);
}
#endif

} // namespace touch
