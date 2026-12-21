/*
 * Local PC LVGL preview renderer for CendoriRC UI.
 * Compiles the real firmware UI code against the project's LVGL library
 * and dumps 800x480 PPM screenshots (converted to PNG by render.py).
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <lvgl.h>

#include "aim/AcController.h"
#include "io/touch_buttons.h"
#include "rc/RcCaps.h"
#include "rc/RcController.h"
#include "rc/RcDto.h"
#include "ui/ui_dashboard_chrome.h"
#include "ui/ui_lang.h"
#include "ui/ui_main_screen_samsung.h"
#include "ui/ui_theme.h"

// ---- Host stubs for hardware/controller dependencies -------------------------

namespace ui_lang {
static Lang s_lang = Lang::Ko;
void load() {}
Lang get() { return s_lang; }
bool set(Lang l) {
  if (l == s_lang) return false;
  s_lang = l;
  return true;
}
}  // namespace ui_lang

namespace touch {
bool isPressed(Button) { return false; }
}  // namespace touch

namespace rc_caps {
bool modeAllowed(RC::UiMode) { return true; }
}  // namespace rc_caps

static aim::AcState s_mockAc;

AcController &AcController::instance() {
  static AcController s;
  return s;
}
aim::AcState AcController::snapshot() { return s_mockAc; }
aim::Result AcController::setPower(bool on, aim::Source) {
  s_mockAc.reg[aim::R_POWER] = on ? 1 : 0;
  return aim::Result::Ok;
}
aim::Result AcController::setMode(aim::Mode m, aim::Source) {
  s_mockAc.reg[aim::R_MODE] = (uint16_t)m;
  return aim::Result::Ok;
}
aim::Result AcController::setTempX10(int t, aim::Source) {
  s_mockAc.reg[aim::R_SET] = (uint16_t)t;
  return aim::Result::Ok;
}
aim::Result AcController::setFan(uint8_t fan, aim::Source) {
  s_mockAc.reg[aim::R_FAN] = fan;
  return aim::Result::Ok;
}

RcController::RcController() {}
RcController &RcController::instance() {
  static RcController s;
  return s;
}
bool RcController::setPowerState(bool) { return true; }
bool RcController::setModeState(const std::string &) { return true; }
bool RcController::setVolumeState(const std::string &) { return true; }

// ---- 800x480 RGB565 software framebuffer -------------------------------------

static constexpr int kW = 800;
static constexpr int kH = 480;
static uint16_t s_fb[kW * kH];
static lv_color_t s_drawBufMem[kW * 40];
static lv_disp_draw_buf_t s_drawBuf;
static lv_disp_drv_t s_dispDrv;

static void flush_cb(lv_disp_drv_t *drv, const lv_area_t *area, lv_color_t *color_p) {
  for (int y = area->y1; y <= area->y2; y++) {
    uint16_t *dst = s_fb + y * kW + area->x1;
    for (int x = area->x1; x <= area->x2; x++) {
      *dst++ = color_p->full;
      color_p++;
    }
  }
  lv_disp_flush_ready(drv);
}

static bool save_ppm(const char *path) {
  FILE *f = fopen(path, "wb");
  if (!f) return false;
  fprintf(f, "P6\n%d %d\n255\n", kW, kH);
  uint8_t row[kW * 3];
  for (int y = 0; y < kH; y++) {
    const uint16_t *src = s_fb + y * kW;
    for (int x = 0; x < kW; x++) {
      const uint16_t p = src[x];
      row[x * 3 + 0] = (uint8_t)((((p >> 11) & 0x1F) * 255 + 15) / 31);
      row[x * 3 + 1] = (uint8_t)((((p >> 5) & 0x3F) * 255 + 31) / 63);
      row[x * 3 + 2] = (uint8_t)(((p & 0x1F) * 255 + 15) / 31);
    }
    fwrite(row, 1, sizeof(row), f);
  }
  fclose(f);
  return true;
}

static void render_and_save(const char *outDir, const char *name) {
  lv_obj_invalidate(lv_scr_act());
  lv_refr_now(nullptr);
  char path[512];
  snprintf(path, sizeof(path), "%s/%s.ppm", outDir, name);
  if (!save_ppm(path)) {
    fprintf(stderr, "Failed to write %s\n", path);
    exit(1);
  }
  printf("Rendered %s\n", path);
}

static aim::AcState make_ac(aim::Mode mode, uint8_t fan, int setX10, int roomX10) {
  aim::AcState a;
  a.link = aim::Link::Ok;
  a.everValid = true;
  a.validMask = 0x1FFFFu;
  a.reg[aim::R_COMM] = 0;
  a.reg[aim::R_POWER] = 1;
  a.reg[aim::R_MODE] = (uint16_t)mode;
  a.reg[aim::R_FAN] = fan;
  a.reg[aim::R_SET] = (uint16_t)setX10;
  a.reg[aim::R_ROOM] = (uint16_t)(int16_t)roomX10;
  a.reg[aim::R_REMOTE] = 1;
  a.reg[aim::R_FILTER] = 0;
  a.reg[aim::R_ERROR] = 0;
  return a;
}

static RcDto make_erv() {
  RcDto rc;
  rc.mode = RC::RUN;
  rc.volume = 1;
  rc.filterInit = 20;
  rc.filterRemain = 19;
  rc.filterUsage = 1;
  rc.outdoorTemp = 22;
  return rc;
}

static lv_obj_t *build_samsung_screen(ui_lang::Lang lang) {
  ui_lang::set(lang);
  ui_dashboard_chrome::reset();
  lv_obj_t *scr = lv_obj_create(nullptr);
  ui_main_screen_samsung::create(scr);
  lv_scr_load(scr);

  ui_dashboard_chrome::set_wifi_connected(true);
  ui_dashboard_chrome::set_weather(lang == ui_lang::Lang::Ko ? "맑음" : "Clear", 22.0f);
  ui_dashboard_chrome::set_time(2026, 12, 16, 15, 30);
  ui_dashboard_chrome::set_filter_status(lang == ui_lang::Lang::Ko ? "필터 정상" : "Filter OK", true);
  ui_dashboard_chrome::set_pm25(14.0f);
  ui_dashboard_chrome::set_pm10(18.0f);
  ui_dashboard_chrome::set_co2(620);
  ui_dashboard_chrome::set_tvoc(95);
  ui_dashboard_chrome::set_co(2);

  ui_main_screen_samsung::set_aqi(72, lang == ui_lang::Lang::Ko ? "보통" : "Moderate", ui_theme::GOOD);
  ui_main_screen_samsung::set_indoor(23.5f, 44);
  const RcDto rc = make_erv();
  ui_main_screen_samsung::set_erv(rc, lang == ui_lang::Lang::Ko ? "전열 모드" : "HEAT RECOVERY");
  return scr;
}

int main(int argc, char **argv) {
  const char *outDir = argc > 1 ? argv[1] : ".";
  lv_init();
  lv_disp_draw_buf_init(&s_drawBuf, s_drawBufMem, nullptr, kW * 40);
  lv_disp_drv_init(&s_dispDrv);
  s_dispDrv.hor_res = kW;
  s_dispDrv.ver_res = kH;
  s_dispDrv.flush_cb = flush_cb;
  s_dispDrv.draw_buf = &s_drawBuf;
  lv_disp_drv_register(&s_dispDrv);

  // --- Korean previews ---
  lv_obj_t *scrKo = build_samsung_screen(ui_lang::Lang::Ko);

  s_mockAc = make_ac(aim::Mode::Auto, 0, 240, 232);
  ui_main_screen_samsung::set_ac(s_mockAc);
  render_and_save(outDir, "samsung_auto_ko");

  s_mockAc = make_ac(aim::Mode::Cool, 1, 240, 251);
  ui_main_screen_samsung::set_ac(s_mockAc);
  render_and_save(outDir, "samsung_cool_low_ko");

  s_mockAc = make_ac(aim::Mode::Heat, 2, 250, 214);
  ui_main_screen_samsung::set_ac(s_mockAc);
  render_and_save(outDir, "samsung_heat_mid_ko");

  s_mockAc = make_ac(aim::Mode::Cool, 3, 220, 265);
  ui_main_screen_samsung::set_ac(s_mockAc);
  render_and_save(outDir, "samsung_cool_high_ko");

  // Edit mode preview: enter edit (OK), move to mode (Right), move to fan (Right)
  ui_main_screen_samsung::handle_key(touch::Button::Ok);
  ui_main_screen_samsung::handle_key(touch::Button::Right);
  ui_main_screen_samsung::handle_key(touch::Button::Right);
  render_and_save(outDir, "samsung_cool_edit_fan_ko");
  ui_main_screen_samsung::handle_key(touch::Button::Back);

  // --- English previews ---
  lv_obj_t *scrEn = build_samsung_screen(ui_lang::Lang::En);
  lv_obj_del(scrKo);

  s_mockAc = make_ac(aim::Mode::Auto, 0, 240, 232);
  ui_main_screen_samsung::set_ac(s_mockAc);
  render_and_save(outDir, "samsung_auto_en");

  s_mockAc = make_ac(aim::Mode::Heat, 2, 240, 208);
  ui_main_screen_samsung::set_ac(s_mockAc);
  render_and_save(outDir, "samsung_heat_mid_en");

  lv_obj_del(scrEn);
  return 0;
}
