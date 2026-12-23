/*
 * CendoriRC  —  CD-WD-RMC-V1.0-260811  (SL Technologies)
 * MCU   : ESP32-S3-WROOM-1-N8R8   (8 MB flash / 8 MB octal PSRAM)
 * Panel : T050800480-B8WMN-037    (5.0" 800x480, ST7262 RGB565, 40p CN1)
 *
 * Physical buttons:
 *   POWER   -> anything running (ERV or linked AC): all off + LCD off;
 *              all off: ERV on + LCD on
 *   SETTING -> go to settings
 *   In settings: OK enters the right panel, arrows change values,
 *   OK saves, BACK cancels / leaves. See ui_settings_screen.h.
 */
#include <stdio.h>

#include <cmath>

#include <lvgl.h>

#include "esp_heap_caps.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_rgb.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "aim/AcController.h"
#include "exhibit/Exhibit.h"
#include "dev/screen_shot.h"
#include "dev/dev_timing.h"
#include "dev/vec_bench.h"
#include "rc/RcCaps.h"
#include "sched/WeeklyScheduler.h"
#include "io/backlight.h"
#include "io/plc_link.h"
#include "io/plc_protocol.h"
#include "io/rs485_link.h"
#include "io/screen_slide.h"
#include "io/sensors.h"
#include "io/touch_buttons.h"
#include "io/power_led.h"
#include "port/esp_time.h"
#include "port/i2c_bus.h"
#include "net/WifiController.h"
#include "rc/AirIndex.h"
#include "rc/AiPredict.h"
#include "rc/AiLog.h"
#include "port/nvs_util.h"
#include "rc/AqiTrend.h"
#include "rc/RcConfig.h"
#include "rc/RcController.h"
#include "ui/ui_dashboard_chrome.h"
#include "ui/ui_alarm.h"
#include "ui/ui_lang.h"
#include "ui/ui_format.h"
#include "ui/ui_main_screen.h"
#include "ui/ui_main_screen_v2.h"
#include "ui/ui_main_screen_v3.h"
#include "ui/ui_main_screen_samsung.h"
#include "ui/ui_settings_screen.h"
#include "ui/ui_theme.h"
#include "ui/fonts/ui_fonts.h"

/* --- CN1 / U7 net map (schematic sheet 1) ------------------------------ */
#define PIN_BL   46   // TFT_BL  -> R11 100R -> MP3302 EN  (HIGH = backlight on)
#define PIN_DE   47   // TFT_DE    -> CN1.34
#define PIN_VS   38   // TFT_VSYNC -> CN1.33
#define PIN_HS   39   // TFT_HSYNC -> CN1.32
#define PIN_CLK  21   // TFT_PCLK  -> R66 22R -> CN1.30 DCLK

/* --- Sensor bus / analog input (sheet 1) -------------------------------- */
#define PIN_I2C_SDA 40  // shared bus: SHT40, SGP40, SCD40, RTC, touch IC
#define PIN_I2C_SCL 41
#define PIN_CO_ADC  8   // SEN_VOUT - CO cell, conditioned by the op-amp stage

/* RGB565: R4..R0 -> CN1 R7..R3, G5..G0 -> G7..G2, B4..B0 -> B7..B3 */
#define LCD_R0 4
#define LCD_R1 3
#define LCD_R2 2
#define LCD_R3 1
#define LCD_R4 42
#define LCD_G0 10
#define LCD_G1 9
#define LCD_G2 15
#define LCD_G3 7
#define LCD_G4 6
#define LCD_G5 5
#define LCD_B0 16
#define LCD_B1 14
#define LCD_B2 13
#define LCD_B3 12
#define LCD_B4 11

/* CN1.35 RESET = RC power-on (R62/C57), CN1.31 DISP = 10k pull-up,
 * CN1.39 CS / CN1.40 OTP = 10k pull-up.  None of them need a GPIO. */

static esp_lcd_panel_handle_t lcd = nullptr;

/* --- LVGL plumbing ------------------------------------------------------ */
static lv_disp_draw_buf_t s_draw_buf;
static lv_disp_drv_t s_disp_drv;

static void disp_flush_cb(lv_disp_drv_t *drv, const lv_area_t *area, lv_color_t *color_p) {
  if (!screen_slide::captureFlush(area, color_p))
    esp_lcd_panel_draw_bitmap(lcd, area->x1, area->y1, area->x2 + 1, area->y2 + 1, color_p);
  lv_disp_flush_ready(drv);
}

/* --- Screens + button dispatch ------------------------------------------
 * Physical keys come from the touch IC as touch::Button. We do not read
 * GPIOs here. touch::poll() in loop() calls onButtonPress() once when a
 * key goes down (the "press edge"); the touch task keeps presses made while
 * the loop was busy (slide, redraw) until then.
 *
 *   Back    Ok    Right   Down
 *   Up      Left  Setting Power
 */
using ui_lang::tr;

static lv_obj_t *s_dashA = nullptr;      // circular gauges
static lv_obj_t *s_dashB = nullptr;      // trend chart
static lv_obj_t *s_dashC = nullptr;      // light glass design
static lv_obj_t *s_dashS = nullptr;      // dash A / B with the AC connected (PPTX 261109): right side split
static lv_obj_t *s_settingsScreen = nullptr;
static int s_dashIndex = 0;              // 0 = dash A, 1 = dash B, 2 = dash C, 3 = dash 4 (AC + ERV)
static bool s_okWait = false;            // dashboard OK with nothing framed: wait for 2 s vs tap
static bool s_okWaitLong = false;
static uint32_t s_okWaitAt = 0;
static constexpr uint32_t kOkMainMs = 2000;
// Dash 4 (AC + ERV split screen even without the AC) is for development only.
// Product: 3 dashboards; with the AC connected, A and B show the split screen.
#if RC_DEV_TOOLS
constexpr int kDashCount = 4;
#else
constexpr int kDashCount = 3;
#endif

static bool samsungActive();

// Set after a language change: the dashboards still show the old language
// and are rebuilt the next time one is shown.
static bool s_dashStale = false;

static void buildDashboards();
static void logLvMem(const char *what);
static void uiRefresh(const RcDto &rc);
static void refreshLocalSensors();

// slideDir: 0 = switch at once, +1 / -1 = slide in from the right / left.
static void showDashboard(int slideDir = 0) {
  if (s_dashStale) {
    buildDashboards();
    uiRefresh(RcController::instance().getState());
    refreshLocalSensors();
    logLvMem("after dashboard rebuild");
  }
  // With the Samsung AC connected, dashboards A and B both show the split
  // 냉난방 + 환기 right side (s_dashS); the left card is A's AQI gauge or B's
  // trend chart (moved into s_dashS). Otherwise the normal A / B.
  const bool ac = samsungActive();
  const bool bOnAc = ac && s_dashIndex == 1;
  ui_main_screen_samsung::show_own_aqi(!bOnAc);
  ui_main_screen_v2::dock_trend_card(bOnAc ? ui_main_screen_samsung::mid_row() : nullptr,
                                     ui_main_screen_samsung::left_card_width());
  // Dash 4: the AC + ERV split screen, reached with ▶ even without the AC.
  lv_obj_t *const dash[4] = {ac ? s_dashS : s_dashA, ac ? s_dashS : s_dashB, s_dashC, s_dashS};  // [3]: dev only
  lv_obj_t *const next = dash[s_dashIndex];
  if (slideDir && backlight::isOn()) {
    screen_slide::load(next, slideDir, plc_protocol::poll);
    // 밀림 방지: ◀ ▶ tapped while the screen moved are dropped, so one press
    // moves one screen however fast the keys are tapped. Other keys still count.
    touch::discard(touch::Button::Left);
    touch::discard(touch::Button::Right);
  } else if (lv_scr_act() != next) {
    lv_scr_load(next);
  }
}

static bool settingsIsOpen() {
  return lv_scr_act() == s_settingsScreen;
}

// Samsung AC connected (or its 통신 끊김 popup still due): dashboard A shows
// the split right side. Not connected / 연동 OFF: the normal dashboard A.
static bool samsungActive() {
  if (exhibit::on()) return true;
  // The AC screen is the start screen whenever 삼성 연동 is AUTO / ON, also
  // before an AIM answered: power on its 냉난방 card probes (user 2026-12-22).
  if (AcController::instance().linkMode() != aim::LinkMode::Off) return true;
  const auto v = ui_main_screen_samsung::link_view();
  return v == ui_main_screen_samsung::LINK_CONNECTED || v == ui_main_screen_samsung::LINK_LOST_POPUP;
}

// AIM-A19N state -> dashboard A's AC block (only on AcController events).
static void acUiSync() {
  static bool s_first = true;
  const uint32_t ev = AcController::instance().takeEvents();
  if (!ev && !s_first) return;
  s_first = false;
  ui_main_screen_samsung::set_ac(AcController::instance().snapshot());
  ui_settings_screen::ac_changed();
}

// Main dashboard (메인 화면): OK on a dashboard makes it the main one, kept in
// NVS "ui"/"home". Boot and power-on start on it.
static int s_homeDash = -1;  // -1 = not loaded yet

static int homeDashboard() {
  if (s_homeDash < 0) {
    uint16_t v = 0;
    s_homeDash = nvs_util::loadU16("ui", "home", &v) && v < kDashCount ? (int)v : 0;
  }
  return s_homeDash;
}

// Short "메인 화면으로 설정" note on top of the screen.
static void showToast(const char *text, uint32_t ms = 1500) {
  static lv_obj_t *s_toast = nullptr;
  if (s_toast) lv_obj_del(s_toast);
  s_toast = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(s_toast);
  lv_obj_set_size(s_toast, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_style_bg_color(s_toast, lv_color_hex(0x1F2937), 0);
  lv_obj_set_style_bg_opa(s_toast, LV_OPA_80, 0);
  lv_obj_set_style_radius(s_toast, 16, 0);
  lv_obj_set_style_pad_hor(s_toast, 24, 0);
  lv_obj_set_style_pad_ver(s_toast, 12, 0);
  lv_obj_clear_flag(s_toast, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_t *lbl = lv_label_create(s_toast);
  lv_label_set_text(lbl, text);
  lv_obj_set_style_text_font(lbl, &ui_font_sm, 0);
  lv_obj_set_style_text_color(lbl, lv_color_hex(0xFFFFFF), 0);
  lv_obj_align(s_toast, LV_ALIGN_BOTTOM_MID, 0, -110);
  lv_timer_t *t = lv_timer_create(
      [](lv_timer_t *) {  // runs once, then LVGL deletes the timer
        if (s_toast) lv_obj_del(s_toast);
        s_toast = nullptr;
      },
      ms, nullptr);
  lv_timer_set_repeat_count(t, 1);
}

static void setHomeDashboard(int idx) {
  if (idx != homeDashboard()) {
    s_homeDash = idx;
    nvs_util::saveU16("ui", "home", (uint16_t)idx);
  }
  printf("[UI] main dashboard -> %d\n", idx + 1);
  showToast(tr("메인 화면으로 설정", "Set as main screen"));
}

static void enterDashboard() {
  if ((s_dashIndex <= 1 && samsungActive()) || s_dashIndex == 3)
    ui_main_screen_samsung::enter_default();
  else if (s_dashIndex == 0)
    ui_main_screen::enter_default();
  else if (s_dashIndex == 2)
    ui_main_screen_v3::enter_default();
}

static void okWaitTick() {
  if (!s_okWait) return;
  if (settingsIsOpen() || !backlight::isOn()) {
    s_okWait = false;
    s_okWaitLong = false;
    return;
  }
  if (touch::isPressed(touch::Button::Ok)) {
    if (!s_okWaitLong && millis() - s_okWaitAt >= kOkMainMs) {
      s_okWaitLong = true;
      setHomeDashboard(s_dashIndex);
    }
    return;
  }
  if (!s_okWaitLong) enterDashboard();
  s_okWait = false;
  s_okWaitLong = false;
}

static void stepDashboard(int dir) {
  s_dashIndex = (s_dashIndex + kDashCount + dir) % kDashCount;
  showDashboard(dir);
}

// AC link state changed: dashboard A switches between its two forms. The
// 통신 끊김 popup is an alarm: from dashboard C it brings the screen to A.
static void samsungNav() {
  using namespace ui_main_screen_samsung;
  static int s_last = -1;
  if (settingsIsOpen()) return;  // act when back on a dashboard
  const int v = link_view();
  // New AC error while on dashboard C: back to the AC dashboard (its popup).
  if (error_popup_due() && s_dashIndex > 1 && samsungActive()) {
    printf("[NAV] AC error -> dash 0\n");
    s_dashIndex = 0;
    showDashboard();
  }
  if (v == s_last) return;
  s_last = v;
  printf("[NAV] AC link view %d (0 off, 1 connected, 2 lost+popup, 3 lost) -> ", v);
  if (v == LINK_LOST_POPUP && s_dashIndex > 1) s_dashIndex = 0;  // A and B both carry the popup
  printf("dash %d, A = %s\n", s_dashIndex, samsungActive() ? "AC split" : "ERV");
  showDashboard();
}

// Indoor AQI number 0-500 (worst sensor) and its level word / colour, both from
// the same number: 0-50 good, 51-100 moderate, 101-200 bad, 201+ very bad.
static AQI::Result refreshAirIndex(const RC::SensorCache &cache) {
  static const char *labelKo[] = {"-", "좋음", "보통", "나쁨", "매우 나쁨"};
  static const char *labelEn[] = {"-", "Good", "Moderate", "Bad", "Very bad"};
  static const uint32_t colors[] = {ui_theme::AQI_NONE, ui_theme::AQI_GOOD, ui_theme::AQI_NORMAL, ui_theme::AQI_BAD,
                                    ui_theme::AQI_VERY_BAD};
  if (exhibit::on()) {
    AQI::Result r;
    r.level = AQI::NORMAL;
    r.aqi = 72;
    const char *label = tr(labelKo[r.level], labelEn[r.level]);
    ui_main_screen::set_aqi(72, label, colors[r.level]);
    ui_main_screen_samsung::set_aqi(72, label, colors[r.level]);
    ui_main_screen_v2::set_aqi(72, label, colors[r.level]);
    ui_main_screen_v3::set_aqi(72, (int)r.level);
    return r;
  }
  const AQI::Result r = AQI::evaluate(cache);
  const int shown = r.level == AQI::NONE ? -1 : (int)std::lround(r.aqi);
  const char *label = tr(labelKo[r.level], labelEn[r.level]);
  ui_main_screen::set_aqi(shown, label, colors[r.level]);
  ui_main_screen_samsung::set_aqi(shown, label, colors[r.level]);
  ui_main_screen_v2::set_aqi(shown, label, colors[r.level]);
  ui_main_screen_v3::set_aqi(shown, (int)r.level);
  return r;
}

// ---- 24 h AQI trend (dashboard B graph) ----
// Half-hour averages. With the clock set the history is kept in NVS across
// power-offs; without it, it runs on uptime and starts empty at each boot.
static aqi_trend::Trend s_trend;
static int s_trendBase = -1;  // 0 uptime, 1 clock

static uint32_t daysFromCivil(int y, int m, int d) {  // days since 1970-01-01
  y -= m <= 2;
  const int era = y / 400;
  const int yoe = y - era * 400;
  const int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return (uint32_t)(era * 146097 + doe - 719468);
}

static void feedTrend(int aqi) {
  static uint32_t s_uiMs = 0;
  static bool s_shown = false;
  const bool clock = sensors::hasRtc() && sensors::getYear() >= 2024;
  const int minOfDay = clock ? sensors::getHour24() * 60 + sensors::getMinute() : -1;
  const uint32_t nowMin = clock ? daysFromCivil(sensors::getYear(), sensors::getMonth(), sensors::getDay()) * 1440u +
                                      (uint32_t)minOfDay
                                : millis() / 60000u;
  if (s_trendBase != (clock ? 1 : 0)) {  // boot, or the clock just got set
    s_trend.reset();
    aqi_trend::Store st;
    if (clock && nvs_util::loadBlob("aqi_trend", "h", &st, sizeof(st))) s_trend.load(st, nowMin);
    s_trendBase = clock ? 1 : 0;
  }
  const bool done = s_trend.add(nowMin, aqi);
  if (done && clock) nvs_util::saveBlob("aqi_trend", "h", &s_trend.store(), sizeof(aqi_trend::Store));
  const uint32_t ms = millis();
  if (done || !s_shown || ms - s_uiMs >= 30000) {
    int v[aqi_trend::kPoints];
    s_trend.values(v);
    ui_main_screen_v2::set_trend(v, aqi_trend::kPoints, minOfDay);
    s_uiMs = ms;
    s_shown = true;
  }
}

// ---- AI mode: 20-minute forecast (rc/AiPredict) --------------------------
// Latest local readings, sampled once a minute. The model learns all the
// time (so it is trained when AI mode is picked); the forecast panel on
// dashboards A / B / C shows only in AI mode.
static RC::SensorCache s_lastCache;
static int s_lastTvocPpb = -1;
static bool s_haveCache = false;
static int s_aiShown = -1;  // panel state on dashboard C (-1 = rebuilt, show again)

static void showAiForecast(bool aiMode) {
  const ai_predict::Forecast &f = ai_predict::forecast();
  bool valid[ai_predict::SENSOR_COUNT];
  float v[ai_predict::SENSOR_COUNT];
  for (int i = 0; i < ai_predict::SENSOR_COUNT; i++) {
    valid[i] = f.valid[i];
    v[i] = f.v[i];
  }
  // TVOC is learned in ug/m3 (the B6 value); the screen shows ppb
  if (valid[ai_predict::TVOC]) {
    if (s_lastTvocPpb > 0 && s_lastCache.tvoc > 0) v[ai_predict::TVOC] *= (float)s_lastTvocPpb / (float)s_lastCache.tvoc;
    else valid[ai_predict::TVOC] = false;
  }
  ui_main_screen::set_ai_forecast(aiMode, valid, v, f.accuracyPct, f.ready);
  ui_main_screen_v2::set_ai_forecast(aiMode, valid, v, f.accuracyPct, f.ready);
  ui_main_screen_v3::set_ai_forecast(aiMode, valid, v, f.accuracyPct, f.ready);
}

// Top-right status (dashboards A / B / C): the ERV status from uiRefresh. Outside
// AI mode, when that is the plain "필터 정상", the AI accuracy shows instead once
// the forecast is ready (the model predicts and learns all the time).
static const char *s_topStatus = nullptr;
static bool s_topStatusOk = true;
static bool s_topStatusPlain = true;  // plain "필터 정상": no error / alarm / link

static void showTopStatus(bool aiMode) {
  if (!s_topStatus) return;
  const ai_predict::Forecast &f = ai_predict::forecast();
  char buf[32];
  const char *text = s_topStatus;
  if (!aiMode && s_topStatusPlain && f.ready && f.accuracyPct >= 0) {
    snprintf(buf, sizeof(buf), tr("AI 정확도 %d%%", "AI accuracy %d%%"), f.accuracyPct);
    text = buf;
  }
  ui_dashboard_chrome::set_filter_status(text, s_topStatusOk);
  ui_main_screen_v3::set_filter_status(text, s_topStatusOk);
}

static void aiTick() {
  static uint32_t s_nextMs = 60000;  // first sample 1 min after boot (sensors settled)
  const RcDto rc = RcController::instance().getState();
  const bool aiMode = rc.uiMode() == RC::UI_AI;
  if ((int)aiMode != s_aiShown) {
    s_aiShown = aiMode;
    showAiForecast(aiMode);
    showTopStatus(aiMode);
  }
  const uint32_t now = millis();
  if ((int32_t)(now - s_nextMs) < 0 || !s_haveCache) return;
  s_nextMs = now + 60000;

  const RC::SensorCache &c = s_lastCache;
  ai_predict::Inputs in;
  in.has[ai_predict::CO2] = c.hasCo2 && c.co2 > 0;
  in.v[ai_predict::CO2] = (float)c.co2;
  in.has[ai_predict::PM25] = c.hasPm && c.pm25 >= 0;
  in.v[ai_predict::PM25] = (float)c.pm25;
  in.has[ai_predict::PM10] = c.hasPm && c.pm10 >= 0;
  in.v[ai_predict::PM10] = (float)c.pm10;
  in.has[ai_predict::TVOC] = c.hasVoc && c.tvoc >= 0;
  in.v[ai_predict::TVOC] = (float)c.tvoc;
  in.has[ai_predict::TEMP] = c.hasTemp;
  in.v[ai_predict::TEMP] = c.tempC;
  in.has[ai_predict::RH] = c.hasTemp;
  in.v[ai_predict::RH] = c.humidity;
  in.running = rc.isRunning();
  in.fan = rc.effectiveVolume();
  in.bypass = rc.effectiveBypass();
  in.clean = rc.effectiveClean();
  in.outdoorC = (float)rc.outdoorTemp;
  in.clock = sensors::hasRtc() && sensors::getYear() >= 2024;
  in.hour = in.clock ? sensors::getHour24() : 0;
  in.minute = in.clock ? sensors::getMinute() : 0;
  in.year = in.clock ? sensors::getYear() : 0;
  in.month = in.clock ? sensors::getMonth() : 0;
  in.day = in.clock ? sensors::getDay() : 0;
  ai_predict::sample(in);
  {
    // prediction log: the forecast made kHorizonMin ago vs now (rc/AiLog)
    ai_log::Meta m;
    m.aiMode = aiMode;
    m.running = in.running;
    m.fan = in.fan;
    m.bypass = in.bypass;
    m.clean = in.clean;
    m.clock = in.clock;
    if (m.clock) {
      m.year = sensors::getYear();
      m.month = sensors::getMonth();
      m.day = sensors::getDay();
      m.hour = in.hour;
      m.minute = in.minute;
    }
    ai_log::append(ai_predict::lastCheck(), m);
  }
  // AI mode: the forecast decides the mode and fan (rc/AiProtocol, in RcController).
  {
    const ai_predict::Forecast &f = ai_predict::forecast();
    RC::AiForecast a;
    a.hasCo2 = f.valid[ai_predict::CO2];
    a.co2 = f.v[ai_predict::CO2];
    a.hasPm25 = f.valid[ai_predict::PM25];
    a.pm25 = f.v[ai_predict::PM25];
    a.hasTvoc = f.valid[ai_predict::TVOC];
    a.tvoc = f.v[ai_predict::TVOC];
    a.hasTemp = f.valid[ai_predict::TEMP];
    a.tempC = f.v[ai_predict::TEMP];
    RcController::instance().setAiForecast(a);
  }
  showAiForecast(aiMode);
  showTopStatus(aiMode);  // accuracy changes once a minute
}

// Pushes the RC's own sensor readings into both dashboards (both stay
// alive, only one is on screen) and into the controller's cache for the
// B6/B7/B8 replies. TVOC on the wire is ug/m3; the dashboard shows ppb.
static void refreshLocalSensors() {
  RC::SensorCache cache;
  int tvocPpb = -1;
  if (exhibit::on()) {
    exhibit::fillSensors(cache, tvocPpb);
  } else {
  cache.hasTemp = sensors::hasTemp();
  cache.tempC = sensors::getTempC();
  cache.humidity = sensors::getHumidityPct();
  cache.hasCo2 = sensors::hasCo2();
  cache.co2 = cache.hasCo2 ? sensors::getCo2Ppm() : -1;
  cache.hasVoc = sensors::hasVocRaw();
  cache.tvoc = cache.hasVoc ? sensors::getTvocUg() : -1;
  tvocPpb = cache.hasVoc ? sensors::getTvocPpb() : -1;
  cache.hasPm = sensors::hasPm();
  cache.pm25 = cache.hasPm ? sensors::getPm25Ug() : -1;
  cache.pm10 = cache.hasPm ? sensors::getPm10Ug() : -1;
  cache.pm1 = cache.hasPm ? sensors::getPm1Ug() : -1;
  cache.hasCo = sensors::hasCo();
  cache.co = cache.hasCo ? (int)std::lround(sensors::getCoPpm()) : -1;
  }

  ui_main_screen::set_indoor(cache.hasTemp ? cache.tempC : -99.0f,
                            cache.hasTemp ? (int)(cache.humidity + 0.5f) : -1);
  ui_main_screen_samsung::set_indoor(cache.hasTemp ? cache.tempC : -99.0f,
                                     cache.hasTemp ? (int)(cache.humidity + 0.5f) : -1);
  ui_main_screen_v2::set_indoor(cache.hasTemp ? cache.tempC : -99.0f,
                               cache.hasTemp ? (int)(cache.humidity + 0.5f) : -1);
  ui_main_screen_v3::set_indoor(cache.hasTemp ? cache.tempC : -99.0f,
                               cache.hasTemp ? (int)(cache.humidity + 0.5f) : -1);
  ui_main_screen_v3::set_sensors(cache.pm25, cache.pm10, cache.co2, tvocPpb, cache.co);
  ui_dashboard_chrome::set_co2(cache.co2);
  ui_dashboard_chrome::set_tvoc(tvocPpb);
  ui_dashboard_chrome::set_pm25((float)cache.pm25);
  ui_dashboard_chrome::set_pm10((float)cache.pm10);
  ui_dashboard_chrome::set_co(cache.co);

  if (sensors::hasRtc()) {
    ui_dashboard_chrome::set_time(sensors::getYear(), sensors::getMonth(), sensors::getDay(),
                                  sensors::getHour24(), sensors::getMinute());
    ui_settings_screen::set_time(sensors::getYear(), sensors::getMonth(), sensors::getDay(),
                                 sensors::getHour24(), sensors::getMinute());
    ui_main_screen_v3::set_time(sensors::getYear(), sensors::getMonth(), sensors::getDay(),
                                sensors::getHour24(), sensors::getMinute());
  } else if (exhibit::on()) {
    ui_dashboard_chrome::set_time(2026, 12, 16, 15, 30);
    ui_settings_screen::set_time(2026, 12, 16, 15, 30);
    ui_main_screen_v3::set_time(2026, 12, 16, 15, 30);
  }
  RcController::instance().setLocalSensors(cache);
  s_lastCache = cache;
  s_lastTvocPpb = tvocPpb;
  s_haveCache = true;
  const AQI::Result aqi = refreshAirIndex(cache);
  feedTrend(aqi.level == AQI::NONE ? -1 : (int)std::lround(aqi.aqi));

  static uint32_t lastPrintMs = 0;
  uint32_t now = millis();
  if (now - lastPrintMs >= 5000) {
    lastPrintMs = now;
    printf("[SEN] indoor T=%.1fC RH=%.0f%% CO2=%d VOC=%d(idx %d) CO=%d(%dmV) PM2.5=%d PM10=%d aqi=%d\n",
           cache.hasTemp ? cache.tempC : -99.0f, cache.hasTemp ? cache.humidity : -1.0f,
           cache.hasCo2 ? cache.co2 : -1, cache.hasVoc ? cache.tvoc : -1, sensors::getVocIndex(),
           cache.co, sensors::getCoMilliVolts(),
           cache.hasPm ? cache.pm25 : -1, cache.hasPm ? cache.pm10 : -1,
           aqi.level == AQI::NONE ? -1 : (int)std::lround(aqi.aqi));
  }
}

static const char *modeBadge(const RcDto &rc) {
  static_assert(RC::UI_MODE_COUNT == 9, "ui_format mode names");
  if (!rc.isRunning()) return tr("정지", "OFF");
  if (rc.autoActive() && rc.effectiveClean()) return tr("자동 청정", "AUTO CLEAN");  // RC Table 4 result
  if (rc.aiActive()) {  // what the AI protocol picked
    if (!rc.effectiveVolume()) return tr("AI 정지", "AI STANDBY");
    if (rc.effectiveBypass()) return tr("AI 바이패스", "AI BYPASS");
    if (rc.effectiveClean()) return tr("AI 청정", "AI CLEAN");
    return tr("AI 전열", "AI VENTILATION");
  }
  return tr(ui_format::mode_ko(rc.uiMode()), ui_format::mode_en(rc.uiMode()));
}

// RcController data callback - UI task only.
static void uiRefresh(const RcDto &rc) {
  // Shown from RcDto only - the same values the next B5 carries (sleep -> low;
  // auto -> the fan / clean the ERV itself chose and reported).
  ui_main_screen::set_mode_badge(modeBadge(rc));
  ui_dashboard_chrome::set_heater(rc.heater, rc.heaterRunning);
  ui_main_screen::set_lock(rc.ahuLock);
  ui_main_screen_v2::set_lock(rc.ahuLock);
  ui_main_screen_v3::set_lock(rc.ahuLock);
  ui_main_screen_v3::set_heater(rc.heater, rc.heaterRunning);
 
#if RC_DEV_TOOLS
  // 개발용만: 전원 키 LED (운전 중 빨강, AI 노랑, 흰색 LED9 함께). 제품은 항상 꺼짐.
  //power_led::setOn(rc.isRunning(), rc.uiMode() == RC::UI_AI);
  power_led::setOn(false, false);
#endif

  // Fire alarm (E5 function bit): alarm popup over the current screen, screen woken up.
  {
    static bool s_fire = false;
    if (rc.fireAlarm && !s_fire) backlight::set(true);
    s_fire = rc.fireAlarm;
    ui_alarm::set_fire(rc.fireAlarm);
  }
  ui_main_screen_v2::set_mode_badge(modeBadge(rc));
  ui_main_screen_samsung::set_erv(rc, modeBadge(rc));
  const uint8_t vol = rc.effectiveVolume();
  ui_main_screen::set_fan_level(vol);
  ui_main_screen_v2::set_fan_level(vol);

  // Dashboard C: mode buttons, per-fan state (급기모드 = supply only,
  // 배기모드 = exhaust only, fan error bits from D5 Data4), reservation.
  static const char *modeBtn[RC::UI_MODE_COUNT] = {"전열 모드", "바이패스", "청정모드", "자동모드", "AI 모드",
                                                   "양압 모드", "음압 모드", "바이패스 양압", "바이패스 음압"};
  static const char *modeBtnEn[RC::UI_MODE_COUNT] = {"Ventilation", "Bypass", "Clean", "Auto", "AI Mode",
                                                     "Positive mode", "Negative mode", "Bypass positive",
                                                     "Bypass negative"};
  const RC::UiMode uiMode = rc.uiMode();
  // Pressure modes: "양압 모드 +8%" and a second line with both airflows
  // (+ CO2 boost) - the pressure-mode status the spec asks for.
  uint16_t supM3h = 0, exhM3h = 0;
  if (rc.pressureAirflow(supM3h, exhM3h)) {
    const RC::PressureSetup *ps = rc.pressureSetup(rc.pressure);
    const bool pos = rc.pressure == RC::PRESS_POSITIVE;
    char title[40], detail[64];
    snprintf(title, sizeof(title), "%s %c%u%%", tr(modeBtn[uiMode], modeBtnEn[uiMode]), pos ? '+' : '-',
             (unsigned)ps->offsetPct);
    if (rc.pressBoost)  // keep it inside the 178 px button
      snprintf(detail, sizeof(detail), "%s %u / %u m³/h", tr("CO₂ 부스트", "CO₂ boost"), (unsigned)supM3h,
               (unsigned)exhM3h);
    else
      snprintf(detail, sizeof(detail), "%s %u · %s %u m³/h", tr("급기", "Supply"), (unsigned)supM3h,
               tr("배기", "Exhaust"), (unsigned)exhM3h);
    ui_main_screen_v3::set_mode(title, rc.isRunning(), detail);
  } else if (rc.aiActive() && rc.isRunning()) {  // second line: what the AI picked
    static const char *fanKo[4] = {"정지", "약", "중", "강"};
    static const char *fanEn[4] = {"Off", "Low", "Mid", "High"};
    char detail[40];
    if (vol == 0)
      snprintf(detail, sizeof(detail), "%s", tr("정지", "Standby"));
    else
      snprintf(detail, sizeof(detail), "%s · %s",
               rc.effectiveBypass() ? tr("바이패스", "Bypass") : rc.effectiveClean() ? tr("청정", "Clean")
                                                                : tr("전열", "Ventilation"),
               tr(fanKo[vol & 3], fanEn[vol & 3]));
    ui_main_screen_v3::set_mode(tr(modeBtn[uiMode], modeBtnEn[uiMode]), true, detail);
  } else {
    ui_main_screen_v3::set_mode(tr(modeBtn[uiMode], modeBtnEn[uiMode]), rc.isRunning(), "");
  }
  const int fanLevel = rc.isRunning() ? vol : 0;
  ui_main_screen_v3::set_fan(fanLevel, rc.errCode & (PLC::SUPPLY_FAN_ERR | PLC::EXHAUST_FAN_ERR));
  {
    // 1 start / 2 stop timer, 3 sleep mode (8 h countdown, RC_SLEEP_MIN)
    const int type = rc.mode == RC::START_RESERVE ? 1 : rc.mode == RC::STOP_RESERVE ? 2 : rc.night ? 3 : 0;
    // minutes left, counting down; the picked value until the RC countdown is armed
    const int left = type == 3 ? RcController::instance().sleepLeftMin() : RcController::instance().reserveLeftMin();
    const int min = type == 0 ? 0 : left >= 0 ? left : type == 1 ? rc.startMin : type == 2 ? rc.stopMin : RC_SLEEP_MIN;
    ui_main_screen::set_reservation(type, min);  // A / B: hidden while no timer is set
    ui_main_screen_v2::set_reservation(type, min);
    ui_main_screen_v3::set_reservation(type, min);
  }

  // VSP for the active fan step (약/중/강) and current 전열/바이패스 set
  // (pressure modes: the setpoint table the RC sent to MAIN).
  uint8_t supplyVsp = 0;
  uint8_t exhaustVsp = 0;
  rc.currentVsp(supplyVsp, exhaustVsp);
  // "--" and an empty gauge for a fan that is stopped (OFF, 배기모드 ->
  // supply off, 급기모드 -> exhaust off).
  {
    const int sup = (fanLevel && !rc.exhaust) ? supplyVsp : 0;
    const int exh = (fanLevel && !rc.supply) ? exhaustVsp : 0;
    ui_main_screen::set_fan_vsp(sup, exh);
    ui_main_screen_v2::set_fan_vsp(sup, exh);
    ui_main_screen_v3::set_fan_vsp(sup, exh);
  }

  // Old RC error codes (SHR-L2 2.7): E1 supply fan, E2 exhaust fan, E3 both.
  const bool supErr = rc.errCode & PLC::SUPPLY_FAN_ERR;
  const bool exhErr = rc.errCode & PLC::EXHAUST_FAN_ERR;
  const char *status = tr("필터 정상", "Filter OK");
  bool statusOk = false;
  if (supErr && exhErr) status = "E3";
  else if (supErr) status = "E1";
  else if (exhErr) status = "E2";
  else if (rc.errCode & PLC::OA_FAN_ERR) status = "FAN ERR";
  else if (rc.filterReplaceDue()) // MAIN's alarm bit, or the RC's own 2,000 h count
    status = tr("필터 교체", "Replace filter");
  else if (rc.errCode & PLC::FILTER_CLEAN_ALARM) status = tr("필터 청소", "Clean filter");
  // Bath / hood interlock (E5 function bits): the ERV is boosting for it.
  else if (rc.bathLink && rc.hoodLink) status = tr("화장실·후드 연동", "Bath + hood link"), statusOk = true;
  else if (rc.bathLink) status = tr("화장실 연동", "Bath link"), statusOk = true;
  else if (rc.hoodLink) status = tr("후드 연동", "Hood link"), statusOk = true;
  else statusOk = true;
  s_topStatus = status;
  s_topStatusOk = statusOk;
  s_topStatusPlain = statusOk && !rc.bathLink && !rc.hoodLink;
  showTopStatus(rc.uiMode() == RC::UI_AI);

  if (rc.rxMask & RC::RX_D5) {
    ui_dashboard_chrome::set_weather(tr("실외 ", "Outdoor"), (float)rc.outdoorTemp);
    ui_main_screen_v3::set_weather(tr("실외 ", "Outdoor"), (float)rc.outdoorTemp);
  }
  ui_settings_screen::set_state(rc);
}

// LVGL pool use, to watch the headroom left by a rebuild.
static void logLvMem(const char *what) {
  lv_mem_monitor_t mon;
  lv_mem_monitor(&mon);
  printf("[UI] %s: LVGL pool used %u%% free %u B (largest %u B, frag %u%%)\n", what, (unsigned)mon.used_pct,
         (unsigned)mon.free_size, (unsigned)mon.free_biggest_size, (unsigned)mon.frag_pct);
}

// Builds both dashboards in the current language. The old ones are deleted
// FIRST: the LVGL pool (LV_MEM_SIZE) only fits one set of screens, so old
// and new side by side runs it out. Must not be called while a dashboard
// is the active screen.
static void buildDashboards() {
  ui_main_screen_v2::dock_trend_card(nullptr);  // back into dashboard B before the screens go
  if (s_dashA) lv_obj_del(s_dashA);
  if (s_dashB) lv_obj_del(s_dashB);
  if (s_dashC) lv_obj_del(s_dashC);
  if (s_dashS) lv_obj_del(s_dashS);
  ui_dashboard_chrome::reset();
  s_dashA = lv_obj_create(NULL);
  ui_main_screen::create(s_dashA);
  s_dashB = lv_obj_create(NULL);
  ui_main_screen_v2::create(s_dashB);
  s_dashC = lv_obj_create(NULL);
  ui_main_screen_v3::create(s_dashC);
  s_aiShown = -1;  // forecast panel built hidden
  s_dashS = lv_obj_create(NULL);
  ui_main_screen_samsung::create(s_dashS);
  const bool wifiOn = exhibit::on() || WifiController::instance().getState().connected();
  ui_dashboard_chrome::set_wifi_connected(wifiOn);
  ui_main_screen_v3::set_wifi_connected(wifiOn);
  s_dashStale = false;
}

// WifiController data callback - UI task only.
static void wifiRefresh(const WifiDto &wifi) {
  const bool wifiOn = exhibit::on() || wifi.connected();
  ui_dashboard_chrome::set_wifi_connected(wifiOn);
  ui_main_screen_v3::set_wifi_connected(wifiOn);
  ui_settings_screen::set_wifi_state(wifi);
}

// Builds the settings screen in the current language. On a rebuild
// (language change) the shown screen is swapped for an empty placeholder
// and deleted before the new one is built (same pool limit as above).
// Nothing is drawn in between, so the user only sees the new screen.
static void buildSettings() {
  lv_obj_t *placeholder = nullptr;
  if (s_settingsScreen) {
    placeholder = lv_obj_create(NULL);
    lv_scr_load(placeholder);
    lv_obj_del(s_settingsScreen);
  }
  s_settingsScreen = ui_settings_screen::create();
  ui_settings_screen::set_wifi_state(WifiController::instance().getState());
  if (placeholder) {
    lv_scr_load(s_settingsScreen);
    lv_obj_del(placeholder);
  }
}

// Language change: only the settings screen (on screen now) is rebuilt
// here, so the switch is one quick redraw. The dashboards follow when the
// user leaves settings.
static void onLanguageChanged() {
  const uint32_t t0 = millis();
  buildSettings();
  s_dashStale = true;
  ui_settings_screen::set_state(RcController::instance().getState());
  refreshLocalSensors();
  printf("[UI] settings rebuilt in %u ms\n", (unsigned)(millis() - t0));
  logLvMem("after settings rebuild");
}

// Dashboard Setting key: settings open on release, so Setting + ▲ pressed
// together (either first) can set the fan to 0 instead (appLoop).
static bool s_settingPending = false;

// Power key with a card / row framed on the dashboard: that device ON / OFF
// (AC card: the AC; 환기 card or a row of dashboard A / C: the ERV). False when
// nothing is framed (dashboard B has no frame).
static bool powerKeyOnFrame() {
  if ((s_dashIndex <= 1 && samsungActive()) || s_dashIndex == 3) {
    if (!ui_main_screen_samsung::power_key()) return false;
    printf("[KEY] Power -> framed card ON / OFF\n");
    return true;
  }
  const bool framed = (s_dashIndex == 0 && ui_main_screen::has_pick()) ||
                      (s_dashIndex == 2 && ui_main_screen_v3::has_pick());
  if (!framed) return false;
  const bool running = RcController::instance().getState().isRunning();
  const bool ok = RcController::instance().setPowerState(!running);  // refused while locked
  printf("[KEY] Power -> ERV %s%s\n", running ? "off" : "on", ok ? "" : " (refused)");
  return true;
}

static void onButtonPress(touch::Button b) {
#if RC_DEV_TOOLS
  dev_timing::key();  // key -> ERV latency log
#endif
  if (s_okWait && b != touch::Button::Ok) {
    s_okWait = false;
    s_okWaitLong = false;
  }
  // Power (any screen, user 2026-12-22): a framed card / row -> that device ON / OFF and
  // the screen stays on. Nothing framed -> only the screen light DIM / FULL, nothing is
  // switched. (Before: ERV + AC off with the screen off, ERV on with the screen on.)
  if (b == touch::Button::Power) {
    if (millis() < 2000) return;
    // Dark, or dimmed by a timer: the press only brings the screen back.
    if (!backlight::isOn() || backlight::isDim()) {
      const bool wasOff = !backlight::isOn();
      backlight::set(true);
      if (wasOff) {  // as power-on before: back on the user's main dashboard (메인 화면)
        s_dashIndex = homeDashboard();
        showDashboard();
      }
      printf("[KEY] Power -> screen on\n");
      return;
    }
    if (!settingsIsOpen() && powerKeyOnFrame()) return;
    backlight::setDim(true);  // dim, not off (user 2026-12-22); the next press brings it back
    printf("[KEY] Power -> screen dim\n");
    return;
  }

  if (settingsIsOpen()) {
    switch (b) {
      case touch::Button::Back:
        if (!ui_settings_screen::handle_back()) showDashboard();
        break;
      case touch::Button::Up:
        ui_settings_screen::handle_up();
        break;
      case touch::Button::Down:
        ui_settings_screen::handle_down();
        break;
      case touch::Button::Left:
        ui_settings_screen::handle_left();
        break;
      case touch::Button::Right:
        ui_settings_screen::handle_right();
        break;
      case touch::Button::Ok:
        ui_settings_screen::handle_ok();
        if (ui_settings_screen::take_language_changed()) onLanguageChanged();
        if (ui_settings_screen::take_go_home()) {  // 취침 set: back to the main screen
          s_dashIndex = homeDashboard();
          showDashboard();
        }
        break;
      default:
        break;
    }
    return;
  }

  // Dashboard. Setting + ▲ together: fan 0 (appLoop), ▲ not used for anything else.
  if (b == touch::Button::Up && touch::isPressed(touch::Button::Setting)) return;
  // Dashboard A's AC split form uses Up / Down / OK / Back itself.
  if (((s_dashIndex <= 1 && samsungActive()) || s_dashIndex == 3) && ui_main_screen_samsung::handle_key(b))
    return;  // A or B with the AC, or dash 4
  // Dashboard A (no AC): ▲ / ▼ frame 모드 / 풍량, ◀ ▶ change them.
  if (s_dashIndex == 0 && !samsungActive() && ui_main_screen::handle_key(b)) return;
  // Dashboard C: ▲ / ▼ pick 모드 / 풍량 / 예약; ◀ ▶ change 모드 / 풍량, OK on 예약
  // opens 예약 설정.
  if (s_dashIndex == 2) {
    const auto k = ui_main_screen_v3::handle_key(b);
    if (k == ui_main_screen_v3::KEY_USED) return;
    if (k == ui_main_screen_v3::KEY_OPEN_TIMER) {
      lv_scr_load(s_settingsScreen);
      ui_settings_screen::on_show();
      ui_settings_screen::open_timer();
      return;
    }
  }
  switch (b) {
    case touch::Button::Setting:
      s_settingPending = true;  // opens on release unless ▲ joins (appLoop)
      break;
    case touch::Button::Left:
      stepDashboard(-1);
      break;
    case touch::Button::Right:
      stepDashboard(+1);
      break;
    case touch::Button::Ok:  // tap: enter the card; 2 s: this dashboard is the main one
      s_okWait = true;
      s_okWaitLong = false;
      s_okWaitAt = millis();
      break;
    default:
      break;
  }
}

#if RC_DEV_TOOLS
// PAIR-WAIT-BEGIN
// Development build only, on trial since 2026-12-21: ◀ + ▶ (잠금) and ▲ + ▼ (heater) are held
// together for 3 s, but each key also acts on its own press, so the screen slid away and back.
// On a dashboard an arrow now waits for its partner first: it acts when it is let go or after
// kPairWaitMs, and does nothing if the partner is pressed in that time.
static constexpr uint32_t kPairWaitMs = 150;
static int s_waitKey = -1;  // arrow waiting for its partner, -1 = none
static uint32_t s_waitSince = 0;

static int pairOf(touch::Button b) {
  switch (b) {
    case touch::Button::Left: return (int)touch::Button::Right;
    case touch::Button::Right: return (int)touch::Button::Left;
    case touch::Button::Up: return (int)touch::Button::Down;
    case touch::Button::Down: return (int)touch::Button::Up;
    default: return -1;
  }
}

static void pairWaitFlush() {
  if (s_waitKey < 0) return;
  const touch::Button b = (touch::Button)s_waitKey;
  s_waitKey = -1;
  onButtonPress(b);
}

static void onTouch(touch::Button b) {
  // 뒤로 + ▼ (panelResyncTick): ▼ does nothing.
  if (!settingsIsOpen()) {
    if (b == touch::Button::Down && touch::isPressed(touch::Button::Back)) return;
    if (b == touch::Button::Back && s_waitKey == (int)touch::Button::Down) {
      s_waitKey = -1;
      return;
    }
  }
  const int pair = settingsIsOpen() ? -1 : pairOf(b);
  if (pair >= 0 && s_waitKey == pair) {  // both together: only the 3 s hold counts
    s_waitKey = -1;
    return;
  }
  pairWaitFlush();  // another key: the waiting one goes first, order kept
  // Setting + ▲ (fan 0) looks at Setting at the moment ▲ is pressed: no wait.
  if (pair < 0 || settingsIsOpen() || (b == touch::Button::Up && touch::isPressed(touch::Button::Setting))) {
    onButtonPress(b);
    return;
  }
  s_waitKey = (int)b;
  s_waitSince = millis();
}

static void pairWaitTick() {
  if (s_waitKey >= 0 && (!touch::isPressed((touch::Button)s_waitKey) || millis() - s_waitSince >= kPairWaitMs))
    pairWaitFlush();
}
// PAIR-WAIT-END

#ifdef CONFIG_LCD_RGB_RESTART_IN_VSYNC
#error "development build: use sdkconfig.esp32-s3-dev (panelResyncTick needs this option off)"
#endif
// Development build only, on trial since 2026-12-21: the picture stayed ~20 lines off for minutes
// and then came back. The driver refills two 20-line bounce buffers in turn and counts the DMA
// interrupts to know which one is next. With LCD_RGB_RESTART_IN_VSYNC it never clears that count, so
// one lost interrupt leaves every later frame one buffer off until another one is lost. With the
// option off the count is cleared every frame, and the restart asked for here still renews the DMA.
static void panelResyncTick() {
  static uint32_t s_since = 0;
  static bool s_fired = false;
  esp_lcd_rgb_panel_restart(lcd);  // done at the next vsync
  if (settingsIsOpen() || !touch::isPressed(touch::Button::Back) || !touch::isPressed(touch::Button::Down)) {
    s_since = 0;
    s_fired = false;
  } else if (s_since == 0) {
    s_since = millis();
  } else if (!s_fired && millis() - s_since >= 3000) {
    s_fired = true;
    const esp_err_t e = esp_lcd_panel_init(lcd);  // panel timing + output from the first line
    printf("[KEY] Back+Down 3s -> panel re-sync%s\n", e == ESP_OK ? "" : " (failed)");
  }
}
#endif

static void appSetup() {
  // Q5 first: USB-JTAG on GPIO19 would otherwise load PLC+ and kill 5V
  // before the panel ever comes up. Then a dim backlight so a PLC-only
  // boot is visible even if RGB init is slow.
  plc_link::holdQ5Off();
  backlight::init(PIN_BL);
  backlight::setBrightness(BL_LEVEL_PCT);

  printf("[power] GPIO19 LOW (Q5 off), backlight on\n");
#if RC_DEV_TOOLS
  printf("[DEV] DEV BUILD: test commands on (shot, aim, bl, key) - not for shipping\n");
#endif

  // Shared I2C bus - started once here, not per-module (touch_buttons.cpp
  // and sensors.cpp both just assume it's already running).
  i2c_bus::begin(PIN_I2C_SDA, PIN_I2C_SCL, 100000);

  esp_lcd_rgb_panel_config_t panel_config = {};
  panel_config.clk_src = LCD_CLK_SRC_DEFAULT;
  panel_config.timings.pclk_hz = 16000000; // 16 MHz DCLK
  panel_config.timings.h_res = 800;
  panel_config.timings.v_res = 480;
  panel_config.timings.hsync_pulse_width = 30;
  panel_config.timings.hsync_back_porch = 16;
  panel_config.timings.hsync_front_porch = 210;
  panel_config.timings.vsync_pulse_width = 13;
  panel_config.timings.vsync_back_porch = 10;
  panel_config.timings.vsync_front_porch = 22;
  panel_config.timings.flags.pclk_active_neg = 1;
  panel_config.data_width = 16;
  panel_config.in_color_format = LCD_COLOR_FMT_RGB565;
  panel_config.num_fbs = 1;
  // The LCD peripheral DMAs pixels straight out of the frame buffer every
  // PCLK; with the fb in PSRAM, anything else contending for the PSRAM bus
  // (our own LVGL draw-buffer copies, I2C/UART ISRs, flash reads) can
  // starve that DMA and show up as tearing/glitching ("buffering"). A
  // bounce buffer in fast internal SRAM absorbs that - the DMA reads from
  // it instead of PSRAM directly. 10 lines is the usual starting point in
  // Espressif's own RGB+PSRAM examples.
  panel_config.bounce_buffer_size_px = 800 * 20;
  panel_config.dma_burst_size = 64;
  panel_config.hsync_gpio_num = (gpio_num_t)PIN_HS;
  panel_config.vsync_gpio_num = (gpio_num_t)PIN_VS;
  panel_config.de_gpio_num = (gpio_num_t)PIN_DE;
  panel_config.pclk_gpio_num = (gpio_num_t)PIN_CLK;
  panel_config.disp_gpio_num = (gpio_num_t)-1;
  // LSB-first: bit0..4=B, bit5..10=G, bit11..15=R (RGB565 wire order).
  panel_config.data_gpio_nums[0] = (gpio_num_t)LCD_B0;
  panel_config.data_gpio_nums[1] = (gpio_num_t)LCD_B1;
  panel_config.data_gpio_nums[2] = (gpio_num_t)LCD_B2;
  panel_config.data_gpio_nums[3] = (gpio_num_t)LCD_B3;
  panel_config.data_gpio_nums[4] = (gpio_num_t)LCD_B4;
  panel_config.data_gpio_nums[5] = (gpio_num_t)LCD_G0;
  panel_config.data_gpio_nums[6] = (gpio_num_t)LCD_G1;
  panel_config.data_gpio_nums[7] = (gpio_num_t)LCD_G2;
  panel_config.data_gpio_nums[8] = (gpio_num_t)LCD_G3;
  panel_config.data_gpio_nums[9] = (gpio_num_t)LCD_G4;
  panel_config.data_gpio_nums[10] = (gpio_num_t)LCD_G5;
  panel_config.data_gpio_nums[11] = (gpio_num_t)LCD_R0;
  panel_config.data_gpio_nums[12] = (gpio_num_t)LCD_R1;
  panel_config.data_gpio_nums[13] = (gpio_num_t)LCD_R2;
  panel_config.data_gpio_nums[14] = (gpio_num_t)LCD_R3;
  panel_config.data_gpio_nums[15] = (gpio_num_t)LCD_R4;
  panel_config.flags.fb_in_psram = 1;

  if (esp_lcd_new_rgb_panel(&panel_config, &lcd) != ESP_OK) return;
  screen_slide::init(lcd);
#if RC_DEV_TOOLS
  screen_shot::begin(lcd);
#endif
  if (esp_lcd_panel_reset(lcd) != ESP_OK ||
      esp_lcd_panel_init(lcd) != ESP_OK) {
    return;
  }

  lv_init();

  // Partial draw buffers (40 lines each) in PSRAM. Internal SRAM was tried
  // (bench 2026-12-17): at most 0.1 s faster per dashboard, but it halved the
  // internal RAM left for Wi-Fi (128 -> 62 KB). PSRAM is not optional here -
  // esp_lcd_new_rgb_panel's own full frame buffer (~750KB) requires it.
  const uint32_t buf_lines = 40;
  const size_t buf_px = (size_t)800 * buf_lines;
  lv_color_t *buf1 = (lv_color_t *)heap_caps_malloc(buf_px * sizeof(lv_color_t), MALLOC_CAP_SPIRAM);
  lv_color_t *buf2 = (lv_color_t *)heap_caps_malloc(buf_px * sizeof(lv_color_t), MALLOC_CAP_SPIRAM);
  if (!buf1 || !buf2) {
    return;
  }
  lv_disp_draw_buf_init(&s_draw_buf, buf1, buf2, buf_px);

  lv_disp_drv_init(&s_disp_drv);
  s_disp_drv.hor_res = 800;
  s_disp_drv.ver_res = 480;
  s_disp_drv.flush_cb = disp_flush_cb;
  s_disp_drv.draw_buf = &s_draw_buf;
  lv_disp_drv_register(&s_disp_drv);

  ui_lang::load();
  ai_predict::begin();
  ai_log::begin();  // prediction vs actual log in flash + "ailog" serial commands
  buildDashboards();
  buildSettings();
  s_dashIndex = homeDashboard();  // 메인 화면
  showDashboard();
  logLvMem("boot");

  for (int i = 0; i < 5; i++) {
    lv_timer_handler();
    delay(5);
  }

  touch::init();
#if RC_DEV_TOOLS
  touch::onPress(onTouch);
#else
  touch::onPress(onButtonPress);
#endif

  sensors::init(PIN_CO_ADC);

  // Settings must be loaded before the first reply to MAIN.
  RcController::instance().init();  // also nvs_flash_init
  rc_caps::load();                   // 기기 설정 > 기능 설정 (바이패스 / 청정 있음)
  RcController::instance().setDataCallback(uiRefresh);
  plc_link::init();
  plc_protocol::init();

  // RS-485 to the monitoring PC (we answer as MAIN). Uses UART1 / GPIO17,18,48.
  // Samsung link AUTO (default) / ON: the port is only the AIM-A19N's (8E1
  // Modbus main) and the PC protocol is never started - AcController scans
  // for the AIM from 10 s after boot. OFF: PC protocol only, no AIM traffic.
  AcController::instance().init();
  weekly_scheduler::init();
  if (!AIM_SHARES_PC_PORT || AcController::instance().linkMode() == AcController::LinkMode::Off) rs485_link::init();
  if (exhibit::on()) {
    refreshLocalSensors();
    uiRefresh(RcController::instance().getState());
  }

  // After NVS (RcController::init). Connects to the saved network, if any.
  WifiController::instance().setDataCallback(wifiRefresh);
  WifiController::instance().init();
}

static void appLoop() {
  // Protocol provider's RX idle-state check, second sample: same read as
  // plc_link::init()'s boot-time log, but taken once the PLC bus has had
  // time to settle (10s in), to see whether the idle level differs from
  // the immediate post-boot reading.
  {
    static bool s_rxIdleLateDone = false;
    if (!s_rxIdleLateDone && millis() >= 10000) {
      s_rxIdleLateDone = true;
      printf("[PLC] RX pin idle state (later-boot, t=%ums): %d\n", (unsigned)millis(),
             plc_link::rxPinLevel());
    }
  }

  touch::poll();
#if RC_DEV_TOOLS
  pairWaitTick();
#endif
  okWaitTick();
  power_led::tick();

  // Settings: holding an arrow on a number (ID, VSP, timer, schedule time,
  // clock) keeps stepping it: first repeat after 500 ms, then every 150 ms,
  // faster (60 ms) after 2 s.
  {
    static const touch::Button kArrows[4] = {touch::Button::Up, touch::Button::Down, touch::Button::Left,
                                             touch::Button::Right};
    static int s_heldDir = -1;
    static uint32_t s_heldSince = 0, s_nextRepeat = 0;
    int dir = -1, count = 0;
    if (settingsIsOpen()) {
      for (int i = 0; i < 4; i++) {
        if (touch::isPressed(kArrows[i])) {
          dir = i;
          count++;
        }
      }
    }
    if (count != 1) dir = -1;  // none, or two arrows at once
    const uint32_t now = millis();
    if (dir != s_heldDir) {
      s_heldDir = dir;
      s_heldSince = now;
      s_nextRepeat = now + 500;
    } else if (dir >= 0 && (int32_t)(now - s_nextRepeat) >= 0) {
      s_nextRepeat = now + (now - s_heldSince >= 2000 ? 60 : 150);
      if (ui_settings_screen::key_repeats(dir)) onButtonPress(kArrows[dir]);
    }
  }

  // Setting + ▲ on a dashboard: fan speed 0. Setting alone: settings on release.
  if (s_settingPending) {
    if (settingsIsOpen()) {
      s_settingPending = false;
    } else if (touch::isPressed(touch::Button::Setting) && touch::isPressed(touch::Button::Up)) {
      s_settingPending = false;
      const bool ok = RcController::instance().setVolumeState("0");
      printf("[KEY] Setting+Up -> fan 0%s\n", ok ? "" : " (refused)");
    } else if (!touch::isPressed(touch::Button::Setting)) {
      s_settingPending = false;
      lv_scr_load(s_settingsScreen);
      ui_settings_screen::on_show();  // preview = live state, not the last draw
    }
  }

  // Dashboard key combos, held for 3 s (each fires once per hold):
  //   ▲ + ▼  heater use on / off (old RC 3.4)
  //   ◀ + ▶  lock / unlock (잠금). The ◀ and ▶ presses each step the dashboard
  //          once, so holding both leaves the same dashboard on screen.
  {
    struct Combo {
      touch::Button a, b;
      uint32_t startMs;
      bool fired;
    };
    static Combo s_combo[2] = {{touch::Button::Up, touch::Button::Down, 0, false},
                               {touch::Button::Left, touch::Button::Right, 0, false}};
    for (int i = 0; i < 2; i++) {
      Combo &k = s_combo[i];
      const bool held = !settingsIsOpen() && touch::isPressed(k.a) && touch::isPressed(k.b);
      if (!held) {
        k.startMs = 0;
        k.fired = false;
      } else if (k.startMs == 0) {
        k.startMs = millis();
      } else if (!k.fired && millis() - k.startMs >= 3000) {
        k.fired = true;
        RcController &rc = RcController::instance();
        const RcDto st = rc.getState();
        if (i == 0) {
          const bool on = !st.heater;
          rc.setFunctionState("heater", on);
          printf("[KEY] Up+Down 3s -> heater %s\n", on ? "ON" : "OFF");
        } else {
          const bool lock = !st.ahuLock;  // unlock is allowed while locked
          const bool ok = rc.setFunctionState("lock", lock);
          printf("[KEY] Left+Right 3s -> %s%s\n", lock ? "LOCK" : "UNLOCK", ok ? "" : " (refused)");
        }
      }
    }
  }
#if RC_DEV_TOOLS
  panelResyncTick();
#endif
  plc_protocol::poll();
  backlight::tick();

  if (exhibit::on()) {
    static uint32_t s_exSenMs = 0;
    const uint32_t now = millis();
    if (now - s_exSenMs >= 1000) {
      s_exSenMs = now;
      refreshLocalSensors();
    }
  } else if (sensors::poll()) {
    refreshLocalSensors();
  }
  aiTick();
  RcController::instance().uiTick();
  // timers switch the screen: start timer set -> dim (ERV off, countdown
  // still readable), start timer done -> full, stop timer done -> off
  if (RcController::instance().takeSleepEnded()) showToast(tr("취침 모드가 종료되었습니다", "Sleep mode ended"), 1000);
  if (const int req = RcController::instance().takeScreenRequest()) {
    if (req == 3) backlight::setDim(true);
    else backlight::set(req == 1);
  }
  WifiController::instance().uiTick();
  acUiSync();
  weekly_scheduler::tick();
#if RC_DEV_TOOLS
  vec_bench::poll();
#endif
  lv_timer_handler();
  samsungNav();
  delay(5);
}

static void appTask(void *) {
  appSetup();
  for (;;) appLoop();
}

// Prints why this boot happened - specifically so an unthrottled B5 TX
// burst (GPIO19/Q5 switching onto the PLC+ rail every ~450ms) can be told
// apart from a normal reset if the board ever brownouts during testing.
static void logResetReason() {
  esp_reset_reason_t r = esp_reset_reason();
  const char *name = "UNKNOWN";
  switch (r) {
    case ESP_RST_POWERON: name = "POWERON"; break;
    case ESP_RST_EXT: name = "EXT"; break;
    case ESP_RST_SW: name = "SW"; break;
    case ESP_RST_PANIC: name = "PANIC"; break;
    case ESP_RST_INT_WDT: name = "INT_WDT"; break;
    case ESP_RST_TASK_WDT: name = "TASK_WDT"; break;
    case ESP_RST_WDT: name = "WDT"; break;
    case ESP_RST_DEEPSLEEP: name = "DEEPSLEEP"; break;
    case ESP_RST_BROWNOUT: name = "BROWNOUT"; break;
    case ESP_RST_SDIO: name = "SDIO"; break;
    default: break;
  }
  printf("[BOOT] reset_reason=%s (%d)\n", name, (int)r);
}

extern "C" void app_main() {
  logResetReason();
  // LVGL + the sensor/protocol polling loop is stack-heavier than the
  // default main task budget - run it on its own task with real headroom.
  xTaskCreatePinnedToCore(appTask, "app", 16384, nullptr, 5, nullptr, 1);
}
