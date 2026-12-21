"""Build and run the local PC LVGL UI preview renderer (no board needed).

Usage:
    python tools/ui_preview/render.py
Outputs 800x480 PNG images in tools/ui_preview/out/.
"""
from concurrent.futures import ThreadPoolExecutor
import glob
import os
import subprocess
import sys

from PIL import Image

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
BASE = os.path.join(ROOT, "tools", "ui_preview")
BUILD = os.path.join(BASE, "build")
OUT = os.path.join(BASE, "out")
SHIMS = os.path.join(BASE, "shims")
LVGL_DIR = os.path.join(ROOT, ".pio", "libdeps", "esp32-s3-devkitc-1", "lvgl")

GCC = "gcc"
GPP = "g++"
AR = "ar"

COMMON_INC = [
    f"-I{SHIMS}",
    f"-I{os.path.join(ROOT, 'include')}",
    f"-I{os.path.join(ROOT, 'src')}",
    f"-I{LVGL_DIR}",
    f"-I{os.path.join(LVGL_DIR, 'src')}",
    "-DLV_CONF_INCLUDE_SIMPLE",
]

UI_SOURCES = [
    os.path.join(ROOT, "src", "ui", "ui_main_screen_samsung.cpp"),
    os.path.join(ROOT, "src", "ui", "ui_dashboard_chrome.cpp"),
    os.path.join(ROOT, "src", "ui", "ui_widgets.cpp"),
    os.path.join(ROOT, "src", "ui", "ui_icons.cpp"),
    os.path.join(ROOT, "src", "ui", "ui_format.cpp"),
    os.path.join(ROOT, "src", "rc", "RcDto.cpp"),
    os.path.join(ROOT, "src", "rc", "RcPressure.cpp"),
    os.path.join(ROOT, "src", "rc", "PlcService.cpp"),
    os.path.join(ROOT, "src", "aim", "AcState.cpp"),
    os.path.join(ROOT, "src", "ui", "fonts", "ui_font_xs.c"),
    os.path.join(ROOT, "src", "ui", "fonts", "ui_font_sm.c"),
    os.path.join(ROOT, "src", "ui", "fonts", "ui_font_md.c"),
    os.path.join(ROOT, "src", "ui", "fonts", "ui_font_xxl.c"),
    os.path.join(BASE, "preview_main.cpp"),
]


def needs_build(src, obj):
    return not os.path.exists(obj) or os.path.getmtime(src) > os.path.getmtime(obj)


def compile_one(args):
    src, obj, is_cpp = args
    os.makedirs(os.path.dirname(obj), exist_ok=True)
    cmd = [GPP if is_cpp else GCC, "-O2", "-c", src, "-o", obj] + COMMON_INC
    if is_cpp:
        cmd.append("-std=gnu++17")
    res = subprocess.run(cmd, capture_output=True, text=True)
    if res.returncode != 0:
        raise RuntimeError(f"Compile failed for {src}:\n{res.stdout}\n{res.stderr}")
    return obj


def build_lvgl_archive():
    lib = os.path.join(BUILD, "liblvgl.a")
    lvgl_src = os.path.join(LVGL_DIR, "src")
    c_files = glob.glob(os.path.join(lvgl_src, "**", "*.c"), recursive=True)
    jobs = []
    objs = []
    for src in c_files:
        rel = os.path.relpath(src, lvgl_src)
        obj = os.path.join(BUILD, "lvgl", rel + ".o")
        objs.append(obj)
        if needs_build(src, obj):
            jobs.append((src, obj, False))
    if jobs or not os.path.exists(lib):
        if jobs:
            print(f"Compiling {len(jobs)} LVGL files (cached for next runs)...")
            with ThreadPoolExecutor(max_workers=os.cpu_count() or 4) as ex:
                list(ex.map(compile_one, jobs))
        print("Archiving liblvgl.a...")
        if os.path.exists(lib):
            os.remove(lib)
        # Archive in chunks so Windows command-line length limit is never hit
        chunk = 80
        for i in range(0, len(objs), chunk):
            subprocess.run([AR, "rcs", lib] + objs[i : i + chunk], check=True)
    return lib


def main():
    if not os.path.isdir(LVGL_DIR):
        print(f"ERROR: LVGL not found at {LVGL_DIR}. Run `pio run` once first.", file=sys.stderr)
        sys.exit(1)

    os.makedirs(BUILD, exist_ok=True)
    os.makedirs(OUT, exist_ok=True)

    lvgl_lib = build_lvgl_archive()

    ui_objs = []
    jobs = []
    for src in UI_SOURCES:
        if not os.path.exists(src):
            continue
        name = os.path.relpath(src, ROOT).replace(os.sep, "_") + ".o"
        obj = os.path.join(BUILD, "ui", name)
        ui_objs.append(obj)
        # Always recompile UI C++ files so header changes (ui_ac_text.h etc.) are picked up
        if src.endswith(".cpp") or needs_build(src, obj):
            jobs.append((src, obj, src.endswith(".cpp")))

    if jobs:
        print(f"Compiling {len(jobs)} UI/preview files...")
        with ThreadPoolExecutor(max_workers=os.cpu_count() or 4) as ex:
            list(ex.map(compile_one, jobs))

    exe = os.path.join(BUILD, "ui_preview.exe")
    print("Linking ui_preview.exe...")
    subprocess.run([GPP, "-O2", "-o", exe] + ui_objs + [lvgl_lib, "-lm"], check=True)

    print("Running ui_preview.exe...")
    subprocess.run([exe, OUT], check=True)

    pngs = []
    for ppm in sorted(glob.glob(os.path.join(OUT, "*.ppm"))):
        png = os.path.splitext(ppm)[0] + ".png"
        with Image.open(ppm) as im:
            im.save(png)
        os.remove(ppm)
        pngs.append(png)

    print(f"Done! {len(pngs)} PNG previews saved to {OUT}:")
    for p in pngs:
        print("  ", p)


if __name__ == "__main__":
    main()
