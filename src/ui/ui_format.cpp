#include "ui_format.h"
#include "ui_lang.h"

#include <stdio.h>

using ui_lang::tr;

namespace ui_format {

void vsp(char *buf, size_t n, int units) {
  if (units <= 0) {
    snprintf(buf, n, "--");
    return;
  }
  const int cv = units * 5;
  snprintf(buf, n, "%d.%02dV", cv / 100, cv % 100);
}

int hour12(int hour24) { return hour24 % 12 == 0 ? 12 : hour24 % 12; }

const char *ampm(int hour24) { return hour24 < 12 ? "AM" : "PM"; }

void clock(char *buf, size_t n, int hour24, int minute) {
  snprintf(buf, n, "%02d:%02d %s", hour12(hour24), minute, ampm(hour24));
}

void datetime(char *buf, size_t n, int year, int month, int day, int hour24, int minute) {
  snprintf(buf, n, "%04d/%02d/%02d %02d:%02d %s", year, month, day, hour12(hour24), minute, ampm(hour24));
}

const char *timer_name(int type) {
  return type == 1 ? tr("가동예약", "Start timer") : type == 2 ? tr("정지예약", "Stop timer") : tr("취침 모드", "Sleep");
}

void timer_row(lv_obj_t *row, lv_obj_t *label, int type, int minutes) {
  if (!row || !label) return;
  if (type < 1 || type > 3) {
    lv_obj_set_style_opa(row, LV_OPA_TRANSP, 0);
    return;
  }
  char buf[32];
  snprintf(buf, sizeof(buf), "%s %d:%02d", timer_name(type), minutes / 60, minutes % 60);
  lv_label_set_text(label, buf);
  lv_obj_set_style_opa(row, LV_OPA_COVER, 0);
}

namespace {
constexpr int kModes = 9;
const char *const kModeKo[kModes] = {"전열 모드", "바이패스", "청정", "자동", "AI 모드",
                                     "양압 모드", "음압 모드", "바이패스 양압", "바이패스 음압"};
const char *const kModeEn[kModes] = {"VENTILATION", "BYPASS", "CLEAN", "AUTO", "AI",
                                     "POSITIVE", "NEGATIVE", "BYPASS POSITIVE", "BYPASS NEGATIVE"};
}  // namespace

const char *mode_ko(int m) { return m >= 0 && m < kModes ? kModeKo[m] : ""; }
const char *mode_en(int m) { return m >= 0 && m < kModes ? kModeEn[m] : ""; }

} // namespace ui_format
