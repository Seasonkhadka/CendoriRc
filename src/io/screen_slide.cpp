#include "screen_slide.h"

#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_rgb.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "port/esp_time.h"

namespace screen_slide {

namespace {

constexpr int kW = 800;
constexpr int kH = 480;
constexpr uint32_t kSlideMs = 300;

esp_lcd_panel_handle_t s_panel = nullptr;
StaticSemaphore_t s_vsyncMem;
SemaphoreHandle_t s_vsync = nullptr;
lv_color_t *s_next = nullptr;  // hidden buffer, kept after the first use
bool s_capture = false;

IRAM_ATTR bool onVsync(esp_lcd_panel_handle_t, const esp_lcd_rgb_panel_event_data_t *, void *) {
  BaseType_t woken = pdFALSE;
  xSemaphoreGiveFromISR(s_vsync, &woken);
  return woken == pdTRUE;
}

// Frame buffer shows "from" px of the new picture; make it "to" px. Built in a
// line buffer in internal RAM: the source and destination overlap.
void step(lv_color_t *fb, int from, int to, int dir) {
  static lv_color_t line[kW];
  const size_t s = (size_t)(to - from), keep = (size_t)kW - s;
  for (int y = 0; y < kH; y++) {
    lv_color_t *row = fb + y * kW;
    const lv_color_t *src = s_next + y * kW;
    if (dir > 0) {
      memcpy(line, row + s, keep * sizeof(lv_color_t));
      memcpy(line + keep, src + from, s * sizeof(lv_color_t));
    } else {
      memcpy(line, src + (kW - to), s * sizeof(lv_color_t));
      memcpy(line + s, row, keep * sizeof(lv_color_t));
    }
    memcpy(row, line, sizeof(line));
  }
}

}  // namespace

void init(esp_lcd_panel_handle_t panel) {
  s_vsync = xSemaphoreCreateBinaryStatic(&s_vsyncMem);
  esp_lcd_rgb_panel_event_callbacks_t cb = {};
  cb.on_vsync = onVsync;
  if (esp_lcd_rgb_panel_register_event_callbacks(panel, &cb, nullptr) == ESP_OK) s_panel = panel;
}

bool captureFlush(const lv_area_t *a, const lv_color_t *px) {
  if (!s_capture) return false;
  const int w = lv_area_get_width(a);
  for (int y = a->y1; y <= a->y2; y++, px += w) memcpy(s_next + y * kW + a->x1, px, w * sizeof(lv_color_t));
  return true;
}

void load(lv_obj_t *scr, int dir, void (*between)()) {
  void *fbp = nullptr;
  if (!s_next) s_next = (lv_color_t *)heap_caps_malloc(kW * kH * sizeof(lv_color_t), MALLOC_CAP_SPIRAM);
  if (!s_panel || !s_next || esp_lcd_rgb_panel_get_frame_buffer(s_panel, 1, &fbp) != ESP_OK) {
    lv_scr_load(scr);
    lv_obj_invalidate(scr);
    return;
  }
  lv_color_t *fb = (lv_color_t *)fbp;

  const uint32_t t0 = millis();
  s_capture = true;
  if (lv_scr_act() != scr) lv_scr_load(scr);
  lv_obj_invalidate(scr);
  lv_refr_now(nullptr);
  s_capture = false;
  const uint32_t t1 = millis();

  int pos = 0, steps = 0;
  while (pos < kW) {
    if (between) between();
    xSemaphoreTake(s_vsync, 0);  // drop an old one
    xSemaphoreTake(s_vsync, pdMS_TO_TICKS(60));
    const uint32_t el = millis() - t1 + 20;  // + half a step: the first one moves too
    int to = kW;
    if (el < kSlideMs) {  // fast start, soft stop
      const float r = 1.0f - (float)el / (float)kSlideMs;
      to = (int)(kW * (1.0f - r * r)) & ~7;  // 16-byte steps: fast copies
    }
    if (to <= pos) to = pos + 8;
    step(fb, pos, to, dir);
    pos = to;
    steps++;
  }
  printf("[UI] slide: draw %u ms, move %u ms in %d steps\n", (unsigned)(t1 - t0), (unsigned)(millis() - t1), steps);
}

}  // namespace screen_slide
