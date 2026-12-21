#include "dev/vec_bench.h"

#if RC_DEV_TOOLS

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <lvgl.h>

#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "ui/ui_theme.h"

using namespace ui_theme;

namespace vec_bench {

namespace {

constexpr float PI = 3.14159265f;
constexpr int kMaxN = 160;
constexpr int kMaxBars = 24;
constexpr int kBox = 240;
constexpr int kBoxX = 52;
constexpr int kBoxY = 110;
constexpr int kCx = 120;
constexpr int kCy = 120;
constexpr int kR0 = 78;
constexpr int kR1 = 88;

lv_point_t s_pts[kMaxN][2];
lv_obj_t *s_line[kMaxN] = {};
lv_obj_t *s_bar[kMaxBars] = {};
lv_obj_t *s_layer = nullptr;
int s_n = 0;
int s_bars = 0;

volatile bool s_go = false;
int s_argN = 66;
int s_argMs = 80;
int s_argSec = 0;  // 0 = sweep

void stop();

lv_obj_t *mkline(lv_obj_t *p, lv_point_t *pts) {
  lv_obj_t *o = lv_line_create(p);
  lv_line_set_points(o, pts, 2);
  lv_obj_set_style_line_width(o, 2, 0);
  lv_obj_set_style_line_color(o, c(TEXT_DIM), 0);
  lv_obj_set_style_line_rounded(o, true, 0);
  return o;
}

void build(int n, int bars) {
  stop();
  if (n < 0) n = 0;
  if (n > kMaxN) n = kMaxN;
  if (bars < 0) bars = 0;
  if (bars > kMaxBars) bars = kMaxBars;
  s_n = n;
  s_bars = bars;

  s_layer = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(s_layer);
  lv_obj_set_size(s_layer, kBox, kBox);
  lv_obj_set_pos(s_layer, kBoxX, kBoxY);
  lv_obj_set_style_bg_opa(s_layer, LV_OPA_TRANSP, 0);
  lv_obj_clear_flag(s_layer, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);

  for (int i = 0; i < n; i++) {
    const float deg = 135.f + 270.f * (float)i / (float)(n > 1 ? n - 1 : 1);
    const float rad = deg * PI / 180.f;
    const float cs = cosf(rad), sn = sinf(rad);
    s_pts[i][0].x = (lv_coord_t)(kCx + (int)(kR0 * cs));
    s_pts[i][0].y = (lv_coord_t)(kCy + (int)(kR0 * sn));
    s_pts[i][1].x = (lv_coord_t)(kCx + (int)(kR1 * cs));
    s_pts[i][1].y = (lv_coord_t)(kCy + (int)(kR1 * sn));
    s_line[i] = mkline(s_layer, s_pts[i]);
  }
  for (int i = 0; i < bars; i++) {
    s_bar[i] = lv_obj_create(s_layer);
    lv_obj_remove_style_all(s_bar[i]);
    lv_obj_set_size(s_bar[i], 7, 16);
    lv_obj_set_pos(s_bar[i], 12 + i * 9, 200);
    lv_obj_set_style_bg_color(s_bar[i], c(ACCENT_CYAN), 0);
    lv_obj_set_style_bg_opa(s_bar[i], LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s_bar[i], 2, 0);
  }
}

void stop() {
  if (s_layer) {
    lv_obj_del(s_layer);
    s_layer = nullptr;
  }
  s_n = 0;
  s_bars = 0;
  for (int i = 0; i < kMaxN; i++) s_line[i] = nullptr;
  for (int i = 0; i < kMaxBars; i++) s_bar[i] = nullptr;
}

void paint(int frame, int comet) {
  const int n = s_n;
  if (n <= 0 && s_bars <= 0) return;
  const int head = n > 0 ? (frame % n) : 0;
  const int vis = comet > 0 ? comet : 8;
  for (int i = 0; i < n; i++) {
    if (!s_line[i]) continue;
    int dist = head - i;
    if (dist < 0) dist += n;
    const bool hit = comet <= 0 || dist < vis;
    if (!hit) continue;  // comet-only: restyle the moving head, not every tick
    uint32_t col = dist < vis ? ACCENT_CYAN : TEXT_DIM;
    lv_opa_t opa = dist < vis ? (lv_opa_t)(255 - dist * (180 / vis)) : (lv_opa_t)LV_OPA_40;
    lv_obj_set_style_line_color(s_line[i], c(col), 0);
    lv_obj_set_style_line_opa(s_line[i], opa, 0);
  }
  for (int i = 0; i < s_bars; i++) {
    if (!s_bar[i]) continue;
    const int h = 8 + ((frame + i * 3) % 12) * 2;
    lv_obj_set_size(s_bar[i], 7, h);
    lv_obj_set_pos(s_bar[i], 12 + i * 9, 220 - h);
  }
}

struct Row {
  int n, bars, comet, period_ms, frames;
  uint32_t avg_us, max_us;
  int late;
};

void print_row(const Row &r) {
  printf("[VEC] n=%d bars=%d comet=%d period=%dms frames=%d draw_avg=%.1fms max=%.1fms late=%d%s\n",
         r.n, r.bars, r.comet, r.period_ms, r.frames, r.avg_us / 1000.0, r.max_us / 1000.0, r.late,
         r.avg_us > (uint32_t)r.period_ms * 1000u ? "  SLOW" : "");
}

Row run_one(int n, int bars, int comet, int period_ms, int duration_ms) {
  build(n, bars);
  lv_refr_now(nullptr);  // first paint not counted

  uint64_t sum_us = 0;
  uint32_t max_us = 0;
  int frames = 0, late = 0;
  const int64_t t_end = esp_timer_get_time() + (int64_t)duration_ms * 1000;
  int frame = 0;
  while (esp_timer_get_time() < t_end) {
    const int64_t t_slot = esp_timer_get_time();
    paint(frame++, comet);
    const int64_t t0 = esp_timer_get_time();
    lv_refr_now(nullptr);
    const uint32_t us = (uint32_t)(esp_timer_get_time() - t0);
    sum_us += us;
    if (us > max_us) max_us = us;
    if (us > (uint32_t)period_ms * 1000u) late++;
    frames++;
    const int64_t used = esp_timer_get_time() - t_slot;
    const int64_t wait = (int64_t)period_ms * 1000 - used;
    if (wait > 0) vTaskDelay(pdMS_TO_TICKS((wait + 500) / 1000));
    else vTaskDelay(1);  // yield even when late
  }
  stop();
  lv_refr_now(nullptr);
  Row r;
  r.n = n;
  r.bars = bars;
  r.comet = comet;
  r.period_ms = period_ms;
  r.frames = frames;
  r.avg_us = frames ? (uint32_t)(sum_us / (uint64_t)frames) : 0;
  r.max_us = max_us;
  r.late = late;
  print_row(r);
  return r;
}

void run_sweep() {
  printf("[VEC] sweep start (panel ~29Hz, LVGL refr 30ms, inv buf 32). SLOW = draw > period\n");
  run_one(0, 0, 0, 30, 500);
  run_one(8, 0, 0, 30, 700);
  run_one(8, 0, 0, 80, 700);
  run_one(8, 0, 0, 200, 700);
  run_one(24, 0, 0, 80, 700);          // under LV_INV_BUF 32
  run_one(33, 0, 0, 30, 700);
  run_one(33, 0, 0, 80, 700);
  run_one(33, 0, 0, 200, 700);
  run_one(40, 0, 0, 80, 700);          // over inv-buf cliff
  run_one(66, 0, 0, 80, 700);          // draft: restyle every tick
  run_one(66, 0, 8, 30, 700);          // draft: restyle comet only
  run_one(66, 0, 8, 80, 700);
  run_one(66, 16, 8, 80, 700);         // ticks exist + 16 EQ bars, comet send
  printf("[VEC] sweep done\n");
}

}  // namespace

void command(const char *line) {
  int n = 66, ms = 80, sec = 0;
  const char *arg = line + 3;
  while (*arg == ' ') arg++;
  if (*arg && strcmp(arg, "sweep") != 0) {
    if (sscanf(arg, "%d %d %d", &n, &ms, &sec) < 2) {
      printf("[VEC] usage: vec | vec sweep | vec <n> <period_ms> [sec]\n");
      return;
    }
    if (n < 0 || n > kMaxN || ms < 10 || ms > 1000 || sec < 0 || sec > 10) {
      printf("[VEC] range: n 0..%d, period 10..1000 ms, sec 0..10 (0=sweep)\n", kMaxN);
      return;
    }
  }
  s_argN = n;
  s_argMs = ms;
  s_argSec = sec;
  s_go = true;
  printf("[VEC] queued n=%d period=%dms %s\n", n, ms, sec ? "run" : "sweep");
}

void poll() {
  if (!s_go) return;
  s_go = false;
  if (s_argSec > 0) run_one(s_argN, 0, 0, s_argMs, s_argSec * 1000);
  else run_sweep();
}

}  // namespace vec_bench

#else  // !RC_DEV_TOOLS

namespace vec_bench {
void command(const char *) {}
void poll() {}
}  // namespace vec_bench

#endif
