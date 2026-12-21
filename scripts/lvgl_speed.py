"""
Experiment (development build only, env:esp32-s3-dev): compile the LVGL
library with -O2 (speed) instead of the project's -Os.

The whole firmware is -Os because GCC 15 on Windows hits an internal compiler
error in esp_lcd_panel_rgb.c at -O2 (sdkconfig.defaults). LVGL is a separate
library, so only its files get -O2 here; -O2 comes after -Os and wins
(checked in a verbose build: LVGL "-Os ... -O2", src/ "-Os").
Goal: faster dashboard drawing (bench 2026-12-17 at 240 MHz: 0.38-0.49 s).
"""
Import("env")  # noqa: F821 (PlatformIO / SCons)

for lb in env.GetLibBuilders():  # noqa: F821
    if lb.name.lower().startswith("lvgl"):
        lb.env.Append(CCFLAGS=["-O2"])
        print("[lvgl_speed] %s: -O2" % lb.name)
