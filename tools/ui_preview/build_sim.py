"""Incremental builder for the interactive CendoriRC PC firmware UI simulator.

Uses GCC -MMD -MF header dependency tracking so editing one UI .cpp file
recompiles ONLY that file (~0.6s), while header edits automatically recompile
every .cpp that includes that header.
"""
from concurrent.futures import ThreadPoolExecutor
import glob
import os
import shlex
import subprocess
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
BASE = os.path.join(ROOT, "tools", "ui_preview")
BUILD = os.path.join(BASE, "build")
SHIMS = os.path.join(BASE, "shims")
LVGL_DIR = os.path.join(ROOT, ".pio", "libdeps", "esp32-s3-devkitc-1", "lvgl")

GCC = "gcc"
GPP = "g++"
AR = "ar"

COMMON_INC = [
    f"-I{SHIMS}",
    f"-I{BASE}",
    f"-I{os.path.join(ROOT, 'include')}",
    f"-I{os.path.join(ROOT, 'src')}",
    f"-I{LVGL_DIR}",
    f"-I{os.path.join(LVGL_DIR, 'src')}",
    "-DLV_CONF_INCLUDE_SIMPLE",
]

SIM_CPP_SOURCES = [
    os.path.join(ROOT, "src", "ui", "ui_main_screen.cpp"),
    os.path.join(ROOT, "src", "ui", "ui_main_screen_v2.cpp"),
    os.path.join(ROOT, "src", "ui", "ui_main_screen_v3.cpp"),
    os.path.join(ROOT, "src", "ui", "ui_main_screen_samsung.cpp"),
    os.path.join(ROOT, "src", "ui", "ui_settings_screen.cpp"),
    *sorted(glob.glob(os.path.join(BASE, "drafts", "*.cpp"))),
    os.path.join(ROOT, "src", "ui", "ui_dashboard_chrome.cpp"),
    os.path.join(ROOT, "src", "ui", "ui_ai_panel.cpp"),
    os.path.join(ROOT, "src", "ui", "ui_alarm.cpp"),
    os.path.join(ROOT, "src", "ui", "ui_soft_bg.cpp"),
    os.path.join(ROOT, "src", "ui", "ui_widgets.cpp"),
    os.path.join(ROOT, "src", "ui", "ui_icons.cpp"),
    os.path.join(ROOT, "src", "ui", "ui_format.cpp"),
    os.path.join(ROOT, "src", "ui", "ui_erv_pick.cpp"),
    os.path.join(ROOT, "src", "rc", "RcDto.cpp"),
    os.path.join(ROOT, "src", "rc", "RcPressure.cpp"),
    os.path.join(ROOT, "src", "rc", "PlcService.cpp"),
    os.path.join(ROOT, "src", "aim", "AcState.cpp"),
    os.path.join(ROOT, "src", "sched", "WeeklySchedule.cpp"),
    os.path.join(BASE, "sim_main.cpp"),
]


def parse_depfile(dep_path):
    """Parse a GCC -MMD .d file into a list of prerequisite file paths."""
    if not os.path.exists(dep_path):
        return None
    try:
        with open(dep_path, "r", encoding="utf-8", errors="ignore") as f:
            raw = f.read()
        # Join line continuations and strip target before ": "
        raw = raw.replace("\\\r\n", " ").replace("\\\n", " ")
        colon = raw.find(": ")
        if colon < 0:
            return None
        rest = raw[colon + 2 :].strip()
        # Windows paths contain backslashes; use posix=False to keep them intact
        return [tok.strip('"') for tok in shlex.split(rest, posix=False) if tok]
    except OSError:
        return None


def needs_build(src, obj, check_deps=False):
    if not os.path.exists(obj):
        return True
    obj_mtime = os.path.getmtime(obj)
    if os.path.getmtime(src) > obj_mtime:
        return True
    if check_deps:
        deps = parse_depfile(obj + ".d")
        if deps is None:
            return True
        for dep in deps:
            if not os.path.exists(dep) or os.path.getmtime(dep) > obj_mtime:
                return True
    return False


def compile_one(args):
    src, obj, is_cpp, emit_dep = args
    os.makedirs(os.path.dirname(obj), exist_ok=True)
    cmd = [GPP if is_cpp else GCC, "-O2", "-c", src, "-o", obj] + COMMON_INC
    if is_cpp:
        cmd.extend(["-std=gnu++17", "-include", os.path.join(SHIMS, "sim_compat.h")])
    if emit_dep:
        cmd.extend(["-MMD", "-MF", obj + ".d"])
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
        if needs_build(src, obj, check_deps=False):
            jobs.append((src, obj, False, False))
    if jobs or not os.path.exists(lib):
        if jobs:
            print(f"Compiling {len(jobs)} LVGL files...", flush=True)
            with ThreadPoolExecutor(max_workers=os.cpu_count() or 4) as ex:
                list(ex.map(compile_one, jobs))
        print("Archiving liblvgl.a...", flush=True)
        if os.path.exists(lib):
            os.remove(lib)
        chunk = 80
        for i in range(0, len(objs), chunk):
            subprocess.run([AR, "rcs", lib] + objs[i : i + chunk], check=True)
    return lib


CACHED_EXE = os.path.join(BUILD, "ui_sim.exe")


def exe_is_current(exe, objs, lvgl_lib):
    if not os.path.exists(exe) or not os.path.exists(lvgl_lib):
        return False
    t = os.path.getmtime(exe)
    if os.path.getmtime(lvgl_lib) > t:
        return False
    for obj in objs:
        if not os.path.exists(obj) or os.path.getmtime(obj) > t:
            return False
    return True


def build_sim(force_cpp=False, out_exe=None, before_link=None):
    """Compile/link the PC simulator.

    Returns (exe_path, rebuilt). rebuilt is False when the cached exe is
    already newer than every object and nothing was compiled.
    before_link() runs only when a new link is about to start (stop the
    running sim first so Windows can overwrite the exe).
    """
    if not os.path.isdir(LVGL_DIR):
        raise RuntimeError(f"LVGL not found at {LVGL_DIR}. Run `pio run` once first.")

    os.makedirs(BUILD, exist_ok=True)
    lvgl_lib = build_lvgl_archive()

    # One copy per image name: a file in src/ui/img (what the firmware uses) wins
    # over a same-named one in tools/ui_preview/assets (a draft copy), else the
    # link fails with "multiple definition".
    c_assets, seen = [], set()
    for p in (sorted(glob.glob(os.path.join(ROOT, "src", "ui", "fonts", "*.c")))
              + sorted(glob.glob(os.path.join(ROOT, "src", "ui", "img", "*.c")))
              + sorted(glob.glob(os.path.join(BASE, "assets", "*.c")))):
        name = os.path.basename(p).lower()
        if name not in seen:
            seen.add(name)
            c_assets.append(p)
    all_sources = [p for p in SIM_CPP_SOURCES if os.path.exists(p)] + c_assets

    objs = []
    jobs = []
    for src in all_sources:
        name = os.path.relpath(src, ROOT).replace(os.sep, "_") + ".o"
        obj = os.path.join(BUILD, "sim", name)
        objs.append(obj)
        is_cpp = src.endswith(".cpp")
        if (is_cpp and force_cpp) or needs_build(src, obj, check_deps=is_cpp):
            jobs.append((src, obj, is_cpp, is_cpp))

    if jobs:
        print(f"Compiling {len(jobs)} changed file(s)...", flush=True)
        with ThreadPoolExecutor(max_workers=os.cpu_count() or 4) as ex:
            list(ex.map(compile_one, jobs))
    else:
        print("All object files up to date.", flush=True)

    exe = out_exe or CACHED_EXE
    if not jobs and exe_is_current(exe, objs, lvgl_lib):
        print(f"Simulator up to date, skip link ({os.path.basename(exe)}).", flush=True)
        return exe, False

    if before_link:
        before_link()
    print(f"Linking {os.path.basename(exe)}...", flush=True)
    res = subprocess.run(
        [GPP, "-O2", "-o", exe] + objs + [lvgl_lib, "-lm"],
        capture_output=True,
        text=True,
    )
    if res.returncode != 0:
        raise RuntimeError(f"Link failed:\n{res.stdout}\n{res.stderr}")
    return exe, True


if __name__ == "__main__":
    force = "--force" in sys.argv
    exe, rebuilt = build_sim(force_cpp=force)
    print(f"Built {exe}" + ("" if rebuilt else " (cached)"))
