/*
 * Test-only features, compiled into the development build only.
 *
 * platformio.ini builds the same sources twice:
 *   esp32-s3-devkitc-1   product build (default): RC_DEV_TOOLS 0, none of this is in the firmware
 *   esp32-s3-dev         development build: -DRC_DEV_TOOLS=1
 *
 * Development-only serial commands (UART0, 115200, one line + Enter):
 *   shot                 screen capture; run tools/screenshot.py on the PC (dev/screen_shot.h),
 *                        or type it in the esp32-s3-dev serial monitor (monitor/filter_rcshot.py);
 *                        "shot N z" = smaller packing, used by the UI preview's "실제 보드" tab
 *   aim off / aim auto   Samsung link off / auto (PLC health test, AUTO again at boot)
 *   bl / bl N / bl freq HZ / bl dim / bl full / bl reset   backlight level / PWM frequency test
 *   key <btn> / key hold <btn> <ms> / key combo <b1> <b2> [ms]   virtual touch key injection (tools/rc_key.py)
 *   vec / vec sweep / vec <n> <period_ms> [sec]   vector-tick draw-load bench (n lines, period)
 *   ai table             learned "usual CO2 change by hour" table and the rule's recent errors (rc/AiRule)
 *
 * Development-only log: "[DEV] ctrl B5 sent: key +.. ms, change +.. ms" each time
 * a control change reaches the ERV (dev/dev_timing.h).
 * Development-only log: "[CMD] ERV mode bypass", "[CMD] AC fan 3", ... for every
 * control command the UI sends (RcController / AcController) - same text as the
 * simulator's trace used by tools/ui_preview/scenarios.py.
 *
 * Development-only forecast rule (rc/AiRule, on trial since 2026-12-18, changed 2026-12-21). CO2: when the
 * learned model is not the more accurate one, "3-min mean + capped rise + the usual change at that hour,
 * learned on site" instead of "no change". TVOC: always newest value + capped rise. PM2.5 / PM10: always
 * the 7-min median. Log line "[AI] rule: ..." once a minute.
 *
 * Development-only panel re-sync (on trial since 2026-12-21, main.cpp panelResyncTick): the picture sometimes
 * stayed ~20 lines off for minutes. 뒤로 + ▼ held 3 s on a dashboard starts the panel output again by hand.
 *
 * The development build prints "[DEV] DEV BUILD" at boot. The screen layout is the same (only the
 * CO2 / TVOC / PM forecast numbers follow the rule above).
 * Ship only the product build, and do the last test before shipping on it.
 */
#pragma once

#ifndef RC_DEV_TOOLS
#define RC_DEV_TOOLS 0
#endif

// Forecast rule only (rc/AiRule), without the test features above: on in the development build and in
// esp32-s3-trial (restaurant test device), off in the product build.
#ifndef RC_AI_RULE
#define RC_AI_RULE RC_DEV_TOOLS
#endif
