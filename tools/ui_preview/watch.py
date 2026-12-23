"""Interactive CendoriRC PC Firmware UI Simulator + All-Screens Gallery Server.

Tabs:
  1) 시뮬레이터 (1화면)  - Live 800x480 LVGL screen + 8 physical touch buttons
  2) 실제 보드           - The screen and the 8 buttons of a real board (development
                           build) over USB serial: board_link.py. One screen, three
                           buttons: "화면 불러오기" on/off (off by default; when
                           on, a picture when turned on and after each web key),
                           "다시 확인" (connection only), "화면 스크린샷" (one
                           picture of the board now). No timed pictures.
  3) 전체 화면 보기      - All 17 real screens at a glance (click to zoom or jump)

"설명서" (manual): a box laid over the left side of the page, opened and closed
with its tab or the H key. Its pictures are taken from the running build
(manual_shots.py), so they follow the UI.

Automatically rebuilds & refreshes whenever files in src/ui/ are saved.

Usage:
    python tools/ui_preview/watch.py [--no-browser] [--port 8765]

Started again while a preview already runs (8765..8784): no second copy, the
running one is opened in the browser.

Startup: browser + simulator first; gallery PNGs are built once in the
background (not on each tab switch). Unchanged sources reuse the cached exe.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import importlib
import json
import os
import shutil
import socket
import subprocess
import sys
import threading
import time
import urllib.request
import webbrowser

from PIL import Image

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
BASE = os.path.join(ROOT, "tools", "ui_preview")
GALLERY_DIR = os.path.join(BASE, "out", "gallery")
sys.path.insert(0, BASE)
import board_link  # noqa: E402
import build_sim  # noqa: E402
import ui_diff  # noqa: E402

WATCH_DIRS = [
    os.path.join(ROOT, "src", "ui"),
    os.path.join(BASE, "drafts"),
    os.path.join(BASE, "sim_main.cpp"),
    os.path.join(BASE, "build_sim.py"),
    os.path.abspath(__file__),  # the gallery / draft lists below: re-read on save
    os.path.join(BASE, "scenarios.py"),  # scenario tests: rerun on save
    os.path.join(BASE, "manual_shots.py"),  # pictures of the manual box: taken again on save
]

GALLERY_ITEMS = [
    # (id, group, title, desc)
    ("ac_auto",      "삼성 냉난방 + 환기", "화면 4 · 자동 (AUTO)",         "자동 단일 막대바 (2/3) + 환기"),
    ("ac_cool_low",  "삼성 냉난방 + 환기", "화면 4 · 냉방 · 약",           "3단계 바람세기 (약 / 중 / 강)"),
    ("ac_heat_mid",  "삼성 냉난방 + 환기", "화면 4 · 난방 · 중",           "난방 모드 + 중풍 선택"),
    ("ac_cool_edit", "삼성 냉난방 + 환기", "화면 4 · 냉방 편집 중",        "바람세기 슬롯 포커스 + 하단 키 힌트"),
    ("ac_trend",     "삼성 냉난방 + 환기", "화면 2 · 트렌드 + 냉난방/환기", "좌측 24시간 트렌드 + 우측 냉난방/환기"),

    ("dash_a",       "기본 대시보드",     "화면 1 · 원형 AQI (AC 미연동)", "원형 AQI 게이지 + 환기 단독"),
    ("dash_b",       "기본 대시보드",     "화면 2 · 24h 트렌드 (AC 미연동)", "24시간 AQI 트렌드 + 환기 단독"),
    ("dash_c",       "기본 대시보드",     "화면 3 · 화이트 글래스",        "라이트 테마 대시보드"),

    ("set_air",      "설정 화면",         "설정 · 환기 설정",             "운전/모드/풍량 설정"),
    ("set_ac_auto",  "설정 화면",         "설정 · 냉난방 설정 (자동)",     "자동 모드 바람세기 표시"),
    ("set_ac_cool",  "설정 화면",         "설정 · 냉난방 설정 (냉방)",     "냉방 모드 약/중/강 선택"),
    ("set_sched",    "설정 화면",         "설정 · 예약 설정",             "타이머 / 주간 예약"),
    ("set_wifi",     "설정 화면",         "설정 · 네트워크 설정",         "Wi-Fi 연결 및 설정 모드"),
    ("set_filter",   "설정 화면",         "설정 · 필터 상태",             "필터 잔여 시간 / 초기화"),
    ("set_clock",    "설정 화면",         "설정 · 시간 설정",             "RTC 날짜 / 시각 설정"),
    ("set_lang",     "설정 화면",         "설정 · 언어 설정",             "한국어 / English 전환"),
    ("set_eng",      "설정 화면",         "설정 · 기기 설정",             "엔지니어 메뉴 (PIN)"),
    ("eng_id",       "기기 설정",         "기기 설정 · ID",               "Device ID"),
    ("eng_vsp",      "기기 설정",         "기기 설정 · VSP",              "Motor VSP"),
    ("eng_pin",      "기기 설정",         "기기 설정 · PIN",              "Change PIN"),
    ("eng_ac",       "기기 설정",         "기기 설정 · 삼성 연동",         "Samsung A/C"),
    ("eng_modes",    "기기 설정",         "기기 설정 · 기능 설정",         "Unit modes"),
]

# Unapproved design drafts — displayed ONLY in the dedicated "시안 (미채용)" tab.
DRAFT_ITEMS = [
    ("draft_clock",        "시계 시안 (미채용)",            "분 단위 아날로그 시계 + 시:분:초 숫자", "초침 없음 · 바늘은 1분마다, 숫자는 1초마다 바뀜"),
    ("draft_clean_bad",    "클린 다크 시안 (미채용)",       "시안 · 나쁨 (AQI 156)",          "Wi-Fi 미연결 · 외기 27°C · 29.7°C / 37% · 냉방 약"),
    ("draft_clean_normal", "클린 다크 시안 (미채용)",       "시안 · 보통 (AQI 72)",           "Wi-Fi 연결됨 · 외기 27°C · 23.5°C / 44% · 자동"),
    ("draft_clean_good",   "클린 다크 시안 (미채용)",       "시안 · 좋음 (AQI 38)",           "Wi-Fi 연결됨 · 외기 22°C · 23.5°C / 44% · 자동"),
]

FRAME_BYTES = 800 * 480 * 2

sim_lock = threading.Lock()
state = {
    "mode": "dev",  # "release": the user's copy (port 8765), only changed by deploy.py
    "version": 0,
    "gallery_ver": 0,
    "frame_seq": 0,
    "building": False,
    "last_ok": None,
    "last_duration": 0.0,
    "error": "",
    "meta": {},
    "gallery": [
        {"id": i, "group": g, "title": t, "desc": d}
        for (i, g, t, d) in GALLERY_ITEMS
    ],
    "drafts": [
        {"id": i, "group": g, "title": t, "desc": d}
        for (i, g, t, d) in DRAFT_ITEMS
    ],
    "diffs": {},
    "manual": {"ver": 0, "rings": {}},  # pictures of the manual box: ver 0 = not ready yet
    "gallery_ready": False,
    "sim_ready": False,
    "wait": "잠시만 기다려 주세요. 시뮬레이터를 준비하고 있습니다.",
}
sim_proc = None
sim_exe_path = None
build_seq = 0
rebuild_busy = False
rebuild_pending = False
latest_fb = bytes(FRAME_BYTES)


def snapshot_mtimes():
    snap = {}
    for target in WATCH_DIRS:
        if os.path.isfile(target):
            try:
                snap[target] = os.path.getmtime(target)
            except OSError:
                pass
        elif os.path.isdir(target):
            for dirpath, _, filenames in os.walk(target):
                for fn in filenames:
                    if fn.endswith((".cpp", ".h", ".c")):
                        p = os.path.join(dirpath, fn)
                        try:
                            snap[p] = os.path.getmtime(p)
                        except OSError:
                            pass
    return snap


def stop_sim_locked():
    global sim_proc
    if sim_proc is not None:
        try:
            sim_proc.stdin.write(b"QUIT\n")
            sim_proc.stdin.flush()
            sim_proc.wait(timeout=1.5)
        except Exception:
            try:
                sim_proc.kill()
                sim_proc.wait(timeout=1.0)
            except Exception:
                pass
        sim_proc = None


def cleanup_stale_exes():
    if not os.path.isdir(build_sim.BUILD):
        return
    for fn in os.listdir(build_sim.BUILD):
        if fn.startswith("ui_sim_") and fn.endswith(".exe"):
            p = os.path.join(build_sim.BUILD, fn)
            if p != sim_exe_path:
                try:
                    os.remove(p)
                except OSError:
                    pass


def send_cmd_locked(cmd_line):
    global latest_fb, sim_proc
    if sim_proc is None or sim_proc.poll() is not None:
        # Auto-recover if the simulator subprocess ever exited unexpectedly
        if sim_exe_path and os.path.exists(sim_exe_path) and cmd_line != "INIT":
            print("[sim] subprocess not running — auto-restarting...", flush=True)
            try:
                start_sim_locked(sim_exe_path)
            except Exception as e:
                print(f"[sim] auto-restart failed: {e}", flush=True)
                return False
        else:
            return False
    try:
        sim_proc.stdin.write((cmd_line + "\n").encode("utf-8"))
        sim_proc.stdin.flush()
        header = ""
        for _ in range(64):
            raw = sim_proc.stdout.readline()
            if not raw:
                raise RuntimeError("Simulator closed stdout while waiting for FRAME")
            line = raw.decode("utf-8", errors="replace").strip()
            if line.startswith("FRAME "):
                header = line
                break
            if line:
                print(f"[sim-out] {line}", flush=True)
        if not header.startswith("FRAME "):
            raise RuntimeError("Did not receive FRAME header from simulator")
        meta = json.loads(header[6:])
        buf = bytearray()
        while len(buf) < FRAME_BYTES:
            chunk = sim_proc.stdout.read(FRAME_BYTES - len(buf))
            if not chunk:
                raise RuntimeError("Simulator closed stdout early")
            buf.extend(chunk)
        latest_fb = bytes(buf)
        state["meta"] = meta
        state["frame_seq"] += 1
        return True
    except Exception as e:
        print(f"[sim] error during '{cmd_line}': {e}", flush=True)
        stop_sim_locked()
        return False


def start_sim_locked(exe_path):
    global sim_proc, sim_exe_path
    stop_sim_locked()
    sim_exe_path = exe_path
    sim_proc = subprocess.Popen(
        [exe_path],
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        cwd=ROOT,
    )
    if not send_cmd_locked("INIT"):
        err = ""
        try:
            err = sim_proc.stderr.read().decode("utf-8", errors="replace") if sim_proc else ""
        except Exception:
            pass
        raise RuntimeError(f"Simulator failed to initialize.\n{err}")


def gallery_png_ids():
    ids = [x[0] for x in GALLERY_ITEMS] + [x[0] for x in DRAFT_ITEMS]
    return ids + [i + "_en" for i in ids]


def gallery_pngs_ready():
    if not os.path.isdir(GALLERY_DIR):
        return False
    for item_id in gallery_png_ids():
        if not os.path.isfile(os.path.join(GALLERY_DIR, f"{item_id}.png")):
            return False
    return True


def publish_gallery_lists(diff_map=None):
    def rows(items, suffix, group_suffix):
        return [
            {"id": i + suffix, "group": g + group_suffix, "title": t, "desc": d}
            for (i, g, t, d) in items
        ]

    with sim_lock:
        if diff_map is not None:
            state["diffs"] = diff_map
        state["gallery"] = rows(GALLERY_ITEMS, "", "") + rows(GALLERY_ITEMS, "_en", " · English")
        state["drafts"] = rows(DRAFT_ITEMS, "", "") + rows(DRAFT_ITEMS, "_en", " · English")
        state["gallery_ver"] += 1
        state["gallery_ready"] = True


def render_gallery(exe_path):
    os.makedirs(GALLERY_DIR, exist_ok=True)
    res = subprocess.run([exe_path, "--gallery", GALLERY_DIR], cwd=ROOT, capture_output=True, text=True)
    if res.returncode != 0:
        print(f"[gallery] failed: {res.stderr}", flush=True)
        return False

    def convert_one(item_id):
        ppm = os.path.join(GALLERY_DIR, f"{item_id}.ppm")
        png = os.path.join(GALLERY_DIR, f"{item_id}.png")
        if os.path.exists(ppm):
            with Image.open(ppm) as im:
                im.save(png)
            os.remove(ppm)

    with ThreadPoolExecutor(max_workers=os.cpu_count() or 4) as ex:
        list(ex.map(convert_one, gallery_png_ids()))

    ids = [x[0] for x in GALLERY_ITEMS]
    if not os.path.isdir(ui_diff.BASELINE_DIR) or not any(
        f.endswith(".png") for f in os.listdir(ui_diff.BASELINE_DIR)
    ):
        ui_diff.save_baseline(GALLERY_DIR, ui_diff.BASELINE_DIR)
    diff_rows = ui_diff.compare_all(ids, GALLERY_DIR, ui_diff.BASELINE_DIR, ui_diff.DIFF_DIR)
    diff_map = {r["id"]: r for r in diff_rows if r["status"] == "changed"}
    if diff_map:
        summary = ", ".join(f"{k}({v['pct']}%)" for k, v in diff_map.items())
        print(f"[diff] {len(diff_map)} screen(s) changed vs baseline: {summary}", flush=True)
    publish_gallery_lists(diff_map)
    return True


def reload_item_lists():
    """Re-reads GALLERY_ITEMS / DRAFT_ITEMS from this file, so adding or removing a
    gallery screen or a draft (시안) shows without restarting the server."""
    global GALLERY_ITEMS, DRAFT_ITEMS
    import ast
    try:
        with open(os.path.abspath(__file__), encoding="utf-8") as f:
            tree = ast.parse(f.read())
        found = {}
        for node in tree.body:
            if isinstance(node, ast.Assign) and len(node.targets) == 1 and isinstance(node.targets[0], ast.Name):
                name = node.targets[0].id
                if name in ("GALLERY_ITEMS", "DRAFT_ITEMS"):
                    found[name] = ast.literal_eval(node.value)
        if "GALLERY_ITEMS" in found:
            GALLERY_ITEMS = found["GALLERY_ITEMS"]
        if "DRAFT_ITEMS" in found:
            DRAFT_ITEMS = found["DRAFT_ITEMS"]
    except Exception as e:  # keep the lists already loaded
        print(f"[sim] item lists not re-read: {e}", flush=True)


def run_scenarios_async(exe):
    """Key-behaviour scenario tests (scenarios.py) on the new build, in the
    background. A failure shows in the page's red box (state["error"])."""
    def work():
        try:
            import scenarios
            importlib.reload(scenarios)
            passed, failed, lines = scenarios.run(exe, quiet=True)
        except Exception as e:
            passed, failed, lines = 0, 1, [f"ERROR scenarios: {e}"]
        print(f"[test] scenarios: {passed} passed, {failed} failed", flush=True)
        for ln in lines:
            if not ln.startswith("PASS"):
                print(f"[test] {ln}", flush=True)
        with sim_lock:
            state["tests"] = {"passed": passed, "failed": failed, "lines": lines}
            if failed:
                state["error"] = "Scenario test FAILED (tools/ui_preview/scenarios.py):\n" + "\n".join(
                    ln for ln in lines if not ln.startswith("PASS"))
    threading.Thread(target=work, daemon=True).start()


# ---- pictures of the manual box ("설명서") -----------------------------------
# Taken from the build that is shown (manual_shots.py, about 30 s, in the
# background). The page gets them from /manual/<name>.png once state["manual"]
# has a new "ver".
MANUAL_DIR = os.path.join(BASE, "out", "manual")
manual_lock = threading.Lock()
manual_seq = 0


def make_manual_async(exe, out_dir, copy_exe):
    """copy_exe: run a copy of the build (work copy: the next build overwrites
    the file, and a running program cannot be overwritten on Windows)."""
    global manual_seq
    manual_seq += 1
    my_seq = manual_seq

    def work():
        global MANUAL_DIR
        with manual_lock:  # one run at a time
            if my_seq != manual_seq:
                return  # a newer build is waiting: its pictures are the ones wanted
            try:
                import manual_shots
                importlib.reload(manual_shots)
                done = os.path.join(out_dir, "shots.json")
                newest = max(os.path.getmtime(exe), os.path.getmtime(manual_shots.__file__))
                if os.path.isfile(done) and os.path.getmtime(done) >= newest:
                    with open(done, encoding="utf-8") as f:
                        rings = json.load(f)
                else:
                    print("[manual] taking the pictures of the manual box...", flush=True)
                    run_exe = exe
                    if copy_exe:
                        os.makedirs(out_dir, exist_ok=True)
                        run_exe = os.path.join(out_dir, "_sim.exe")
                        shutil.copy2(exe, run_exe)
                    rings = manual_shots.make(run_exe, out_dir)
            except Exception as e:
                print(f"[manual] pictures not made: {e}", flush=True)
                return
            with sim_lock:
                MANUAL_DIR = out_dir
                state["manual"] = {"ver": int(time.time()), "rings": rings}
            print(f"[manual] pictures ready ({len(rings)})", flush=True)

    threading.Thread(target=work, daemon=True).start()


def rebuild_and_restart(reason="initial"):
    global build_seq, rebuild_busy, rebuild_pending
    with sim_lock:
        if rebuild_busy:
            rebuild_pending = True
            return
        rebuild_busy = True
        rebuild_pending = False
        build_seq += 1
        state["building"] = True
        state["sim_ready"] = False
        state["wait"] = "잠시만 기다려 주세요. 시뮬레이터를 준비하고 있습니다."
    t0 = time.time()
    print(f"[sim] Building ({reason})...", flush=True)
    try:
        importlib.reload(build_sim)
        reload_item_lists()

        def before_link():
            with sim_lock:
                stop_sim_locked()

        exe, rebuilt = build_sim.build_sim(
            force_cpp=False,
            out_exe=build_sim.CACHED_EXE,
            before_link=before_link,
        )
        with sim_lock:
            if rebuilt or sim_proc is None or sim_proc.poll() is not None:
                start_sim_locked(exe)
            cleanup_stale_exes()
            state["building"] = False
            state["sim_ready"] = True
            state["wait"] = ""
            state["version"] += 1
            state["last_duration"] = round(time.time() - t0, 2)
            state["last_ok"] = time.strftime("%H:%M:%S")
            state["error"] = ""
            print(f"[sim] Ready in {state['last_duration']:.2f}s (v{state['version']})", flush=True)

        if rebuilt or not gallery_pngs_ready():
            with sim_lock:
                state["gallery_ready"] = False
            print("[gallery] Rendering all screens (once at server start)...", flush=True)
            if not render_gallery(exe):
                raise RuntimeError("Gallery render failed")
            print("[gallery] Ready", flush=True)
        else:
            print("[gallery] Unchanged, reusing PNGs", flush=True)
            publish_gallery_lists()
        run_scenarios_async(exe)
        make_manual_async(exe, os.path.join(BASE, "out", "manual"), copy_exe=True)
    except Exception as e:
        with sim_lock:
            state["building"] = False
            state["last_duration"] = round(time.time() - t0, 2)
            state["error"] = str(e)
            if sim_proc is None or sim_proc.poll() is not None:
                state["sim_ready"] = False
                state["wait"] = "잠시만 기다려 주세요"
            print(f"[sim] Build FAILED ({state['last_duration']:.2f}s)", flush=True)
    finally:
        again = False
        with sim_lock:
            rebuild_busy = False
            if rebuild_pending:
                rebuild_pending = False
                again = True
        if again:
            rebuild_and_restart("queued")


# ---- release mode (the user's preview, port 8765) --------------------------
# The user's preview never compiles: it runs the build that deploy.py copied to
# out/release/v<N>/ and switches to a new one only when deploy.py writes
# out/release/current.json. Work in progress (and its build errors) stays on
# the work preview (--dev, port 8766), so the user can keep using this one.
RELEASE_ROOT = os.path.join(BASE, "out", "release")
RELEASE_PTR = os.path.join(RELEASE_ROOT, "current.json")
release_cur = None  # info of the running release


def read_release_ptr():
    try:
        with open(RELEASE_PTR, encoding="utf-8") as f:
            return json.load(f)
    except (OSError, ValueError):
        return None


def load_release(info):
    """Start the simulator of one deployed version. Raises if it does not start."""
    global GALLERY_DIR, GALLERY_ITEMS, DRAFT_ITEMS, release_cur
    d = os.path.join(RELEASE_ROOT, info["dir"])
    exe = os.path.join(d, "ui_sim.exe")
    with sim_lock:
        start_sim_locked(exe)
        GALLERY_DIR = os.path.join(d, "gallery")
        GALLERY_ITEMS = [tuple(x) for x in info["gallery_items"]]
        DRAFT_ITEMS = [tuple(x) for x in info["draft_items"]]
        release_cur = info
        state.update(building=False, sim_ready=True, wait="", error="",
                     version=info["version"], last_ok=info["time"], last_duration=0)
    publish_gallery_lists({})
    print(f"[release] running v{info['version']} ({info['time']})", flush=True)
    make_manual_async(exe, os.path.join(d, "manual"), copy_exe=False)


def release_loop():
    """Switch to a newly deployed version; restart the simulator if it exits.
    Nothing here is shown as an error: on trouble the previous version keeps running."""
    seen = None
    while True:
        info = read_release_ptr()
        if info and info.get("dir") != seen:
            seen = info.get("dir")
            prev = release_cur
            try:
                load_release(info)
            except Exception as e:
                print(f"[release] v{info.get('version')} did not start ({e}); keeping the previous one", flush=True)
                if prev:
                    try:
                        load_release(prev)
                    except Exception:
                        pass
        elif not info and release_cur is None:
            with sim_lock:
                state["wait"] = "아직 배포된 버전이 없습니다. (tools/ui_preview/deploy.py)"
        else:
            with sim_lock:
                dead = sim_proc is not None and sim_proc.poll() is not None
            if dead and release_cur:
                print("[release] simulator exited, restarting", flush=True)
                try:
                    load_release(release_cur)
                except Exception:
                    pass
        time.sleep(2.0)


def watcher_loop():
    prev = snapshot_mtimes()
    while True:
        time.sleep(0.7)
        cur = snapshot_mtimes()
        if cur != prev:
            changed = [
                os.path.relpath(k, ROOT)
                for k in set(cur) | set(prev)
                if cur.get(k) != prev.get(k)
            ]
            prev = cur
            rebuild_and_restart(", ".join(changed[:3]))


HTML = """<!doctype html>
<html lang="ko">
<head>
<meta charset="utf-8">
<title>CendoriRC 실제 펌웨어 UI 시뮬레이터</title>
<style>
  :root { color-scheme: dark; }
  * { box-sizing: border-box; user-select: none; }
  body {
    margin: 0;
    min-height: 100vh;
    display: flex;
    flex-direction: column;
    font-family: "Malgun Gothic", system-ui, sans-serif;
    background: radial-gradient(circle at top, #131f33 0%, #090e17 70%);
    color: #e6eef8;
  }
  header {
    position: sticky;
    top: 0;
    z-index: 20;
    display: flex;
    align-items: center;
    justify-content: space-between;
    gap: 12px;
    padding: 10px 20px;
    background: rgba(15, 23, 38, 0.95);
    backdrop-filter: blur(8px);
    border-bottom: 1px solid #22324a;
  }
  .left-bar { display: flex; align-items: center; gap: 14px; }
  h1 { margin: 0; font-size: 15px; font-weight: 700; letter-spacing: -0.2px; }
  .tabs {
    display: inline-flex;
    background: #0d1524;
    border: 1px solid #263954;
    border-radius: 10px;
    padding: 3px;
    gap: 3px;
  }
  .tab-btn {
    border: none;
    background: transparent;
    color: #94a3b8;
    font-family: inherit;
    font-size: 12px;
    font-weight: 700;
    padding: 6px 13px;
    border-radius: 7px;
    cursor: pointer;
    transition: background 0.12s, color 0.12s;
  }
  .tab-btn:hover { color: #e2e8f0; }
  .tab-btn.active {
    background: #1b4460;
    color: #e0f2fe;
    box-shadow: 0 0 0 1px #38bdf8 inset;
  }
  .screen-badge {
    padding: 3px 10px;
    border-radius: 999px;
    font-size: 12px;
    font-weight: 600;
    background: #1b2c45;
    border: 1px solid #2f4a70;
    color: #bae6fd;
  }
  .meta { display: flex; align-items: center; gap: 8px; font-size: 12px; color: #9ab0ca; }
  .pill { padding: 4px 10px; border-radius: 999px; font-size: 12px; font-weight: 600; background: #143242; color: #7deefa; }
  .pill.busy { background: #3b2d12; color: #fbbf24; }
  .pill.err { background: #44161e; color: #f87171; }
  .top-btn {
    background: #1d314d;
    color: #e6eef8;
    border: 1px solid #35547a;
    border-radius: 8px;
    padding: 5px 11px;
    cursor: pointer;
    font-size: 12px;
    font-family: inherit;
  }
  .top-btn:hover { background: #274268; }
  .top-btn.on { background: #0e4a5c; border-color: #38bdf8; color: #e0f2fe; }
  #errbox {
    display: none;
    margin: 12px 20px 0;
    padding: 12px 14px;
    background: #2a1218;
    border: 1px solid #991b1b;
    border-radius: 10px;
    color: #fecaca;
    white-space: pre-wrap;
    font-family: Consolas, monospace;
    font-size: 12px;
    max-height: 220px;
    overflow: auto;
  }

  /* Tab panels */
  .panel { display: none; flex: 1; }
  .panel.active { display: flex; flex-direction: column; }

  /* Simulator tab */
  .stage {
    flex: 1;
    display: flex;
    flex-direction: column;
    align-items: center;
    justify-content: center;
    padding: 18px 16px 24px;
    gap: 14px;
  }
  .device {
    background: linear-gradient(180deg, #1b2230 0%, #101520 100%);
    border: 1px solid #2e3b52;
    border-radius: 24px;
    padding: 18px 22px 20px;
    box-shadow: 0 28px 70px rgba(0, 0, 0, 0.65), inset 0 1px 0 rgba(255, 255, 255, 0.06);
    display: flex;
    flex-direction: column;
    align-items: center;
    gap: 18px;
  }
  .bezel {
    padding: 8px;
    background: #05070b;
    border-radius: 12px;
    border: 1px solid #263144;
    box-shadow: inset 0 0 18px rgba(0, 0, 0, 0.9);
    position: relative;
  }
  #lcd, #rlcd {
    display: block;
    width: 800px;
    height: 480px;
    border-radius: 6px;
    background: #000;
    image-rendering: pixelated;
  }
  .off-overlay {
    display: none;
    position: absolute;
    inset: 8px;
    border-radius: 6px;
    background: rgba(0, 0, 0, 0.85);
    align-items: center;
    justify-content: center;
    flex-direction: column;
    gap: 6px;
    color: #475569;
    font-size: 14px;
    pointer-events: none;
  }
  .off-overlay.show { display: flex; }

  .keypad {
    width: 800px;
    display: flex;
    align-items: center;
    justify-content: space-between;
    padding: 8px 18px;
    background: rgba(9, 13, 21, 0.72);
    border: 1px solid #233045;
    border-radius: 16px;
  }
  .kp-group { display: flex; align-items: center; gap: 14px; }
  .kp-ud { display: flex; flex-direction: column; align-items: center; gap: 8px; }
  .key {
    min-width: 78px;
    height: 54px;
    border-radius: 12px;
    border: 1px solid #2d3f59;
    background: linear-gradient(180deg, #1d293b 0%, #131c2b 100%);
    color: #e2e8f0;
    display: flex;
    flex-direction: column;
    align-items: center;
    justify-content: center;
    gap: 2px;
    cursor: pointer;
    font-family: inherit;
    transition: transform 0.05s ease, border-color 0.08s ease, box-shadow 0.08s ease, background 0.08s ease;
    box-shadow: 0 3px 10px rgba(0, 0, 0, 0.35), inset 0 1px 0 rgba(255, 255, 255, 0.06);
  }
  .key.sm { min-width: 78px; height: 36px; border-radius: 10px; flex-direction: row; gap: 6px; }
  .key:hover { border-color: #4f79a8; background: linear-gradient(180deg, #24354c 0%, #182336 100%); }
  .key.active, .key:active {
    transform: translateY(1px) scale(0.98);
    border-color: #38bdf8;
    background: linear-gradient(180deg, #15435e 0%, #0d2b3e 100%);
    box-shadow: 0 0 16px rgba(56, 189, 248, 0.45);
    color: #ffffff;
  }
  .key.power { border-color: #4b3140; }
  .key.power.on { border-color: #38bdf8; }
  .key.power .ico { color: #f87171; }
  .key.power.on .ico { color: #38bdf8; }
  .key.ok { min-width: 84px; border-color: #2f5b78; background: linear-gradient(180deg, #1a374c 0%, #112636 100%); }
  .key .ico { font-size: 17px; line-height: 1; font-weight: 700; }
  .key.sm .ico { font-size: 14px; }
  .key .lbl { font-size: 11px; color: #94a3b8; font-weight: 600; }
  .key.active .lbl { color: #e0f2fe; }
  .hints { font-size: 12px; color: #7c93b0; text-align: center; }
  .hints kbd {
    display: inline-block; padding: 1px 6px; border-radius: 5px;
    background: #162235; border: 1px solid #2b3f5e; color: #cbd5e1;
    font-family: Consolas, monospace; font-size: 11px;
  }

  /* Real board tab: the simulator's frame; the screen is a picture from the board */
  .board-head { width: 800px; display: flex; align-items: center; gap: 10px; }
  .board-msg { flex: 1; font-size: 13px; color: #9ab0ca; }

  /* All-screens gallery tab */
  .gallery-wrap {
    padding: 18px 22px 42px;
    display: flex;
    flex-direction: column;
    gap: 24px;
    max-width: 1760px;
    width: 100%;
    margin: 0 auto;
  }
  .group-title {
    margin: 0 0 12px;
    font-size: 14px;
    font-weight: 700;
    color: #7deefa;
    display: flex;
    align-items: center;
    gap: 8px;
  }
  .group-title::after {
    content: "";
    flex: 1;
    height: 1px;
    background: #1f314a;
  }
  .grid {
    display: grid;
    grid-template-columns: repeat(auto-fill, minmax(420px, 1fr));
    gap: 16px;
  }
  .card {
    background: #111b2b;
    border: 1px solid #22344d;
    border-radius: 14px;
    overflow: hidden;
    transition: border-color 0.12s, transform 0.12s;
  }
  .card.changed { border-color: #f59e0b; box-shadow: 0 0 0 1px rgba(245, 158, 11, 0.35); }
  .card:hover { border-color: #38bdf8; }
  .diff-bar {
    display: flex;
    align-items: center;
    justify-content: space-between;
    gap: 12px;
    padding: 10px 14px;
    background: #111b2b;
    border: 1px solid #243752;
    border-radius: 12px;
    font-size: 12px;
    color: #cbd5e1;
  }
  .diff-badge {
    display: inline-block;
    padding: 2px 7px;
    border-radius: 999px;
    background: #452809;
    border: 1px solid #f59e0b;
    color: #fcd34d;
    font-size: 11px;
    font-weight: 700;
    margin-left: 6px;
  }
  .card-actions { display: flex; align-items: center; gap: 6px; flex-shrink: 0; }
  .diff-btn {
    background: #3d1d34;
    color: #f9a8d4;
    border: 1px solid #db2777;
    border-radius: 7px;
    padding: 5px 8px;
    font-size: 11px;
    font-weight: 700;
    font-family: inherit;
    cursor: pointer;
  }
  .diff-btn:hover { background: #5a2248; color: #fff; }
  .card-head {
    display: flex;
    align-items: center;
    justify-content: space-between;
    gap: 8px;
    padding: 9px 12px;
    border-bottom: 1px solid #1c2c42;
  }
  .card-info { display: flex; flex-direction: column; gap: 2px; min-width: 0; }
  .card-title { font-size: 13px; font-weight: 700; color: #f1f5f9; }
  .card-desc { font-size: 11px; color: #8da2bc; }
  .jump-btn {
    flex-shrink: 0;
    background: #16374f;
    color: #bae6fd;
    border: 1px solid #2f6c92;
    border-radius: 7px;
    padding: 5px 10px;
    font-size: 11px;
    font-weight: 700;
    font-family: inherit;
    cursor: pointer;
  }
  .jump-btn:hover { background: #1e4d6f; color: #fff; }
  .card img { display: block; width: 100%; height: auto; background: #000; cursor: zoom-in; }

  /* 1:1 Zoom modal */
  #modal {
    display: none;
    position: fixed;
    inset: 0;
    z-index: 60;
    background: rgba(0, 0, 0, 0.86);
    align-items: center;
    justify-content: center;
    flex-direction: column;
    gap: 10px;
    cursor: zoom-out;
  }
  #modal img {
    width: 800px;
    height: 480px;
    border: 1px solid #38bdf8;
    border-radius: 8px;
    image-rendering: pixelated;
  }
  #modal span { color: #cbd5e1; font-size: 13px; }
  .panel { position: relative; }
  .wait-overlay {
    display: none;
    position: absolute;
    inset: 0;
    z-index: 12;
    background: rgba(9, 14, 23, 0.72);
    align-items: center;
    justify-content: center;
  }
  .wait-overlay.show { display: flex; }
  .wait-card {
    background: #152033;
    border: 1px solid #38bdf8;
    border-radius: 14px;
    padding: 18px 22px;
    max-width: 360px;
    text-align: center;
    color: #e0f2fe;
    box-shadow: 0 12px 40px rgba(0, 0, 0, 0.45);
  }
  .wait-card b { display: block; font-size: 16px; margin-bottom: 6px; }
  .wait-card span { font-size: 13px; color: #93c5fd; }
  .bezel .wait-overlay { border-radius: 6px; inset: 8px; }

  /* 설명서 (manual): a box laid over the left side. It is position: fixed, so opening
     and closing it moves nothing else on the page. Up to 460 px wide: on a 1920 px
     window that is the empty space left of the screen frame. */
  :root { --guide-w: clamp(330px, calc((100vw - 900px) / 2), 460px); }
  #errbox { position: relative; z-index: 32; }  /* a build error stays on top of the box */
  .guide-tab {
    position: fixed;
    left: 0;
    top: 50%;
    transform: translateY(-50%);
    z-index: 31;
    display: flex;
    flex-direction: column;
    align-items: center;
    gap: 8px;
    padding: 14px 6px;
    border: 1px solid #38bdf8;
    border-left: none;
    border-radius: 0 12px 12px 0;
    background: #12344a;
    color: #e0f2fe;
    font-family: inherit;
    font-size: 13px;
    font-weight: 700;
    cursor: pointer;
    box-shadow: 4px 0 18px rgba(0, 0, 0, 0.45);
  }
  /* The slide is only for opening / closing by hand (toggleGuide), not for a page load. */
  body.guide-anim .guide-tab { transition: left 0.18s ease; }
  body.guide-anim .guide { transition: transform 0.18s ease; }
  .guide-tab:hover { background: #1b4a66; }
  .guide-tab .gt-txt { writing-mode: vertical-rl; letter-spacing: 3px; }
  .guide-tab .gt-key { font-size: 10px; font-weight: 600; color: #93c5fd; }
  body.guide-open .guide-tab { left: var(--guide-w); }
  .guide {
    position: fixed;
    left: 0;
    top: 53px;
    bottom: 0;
    z-index: 30;
    width: var(--guide-w);
    transform: translateX(-104%);
    display: flex;
    flex-direction: column;
    background: rgba(12, 19, 32, 0.98);
    border-right: 1px solid #2b415f;
    box-shadow: 8px 0 30px rgba(0, 0, 0, 0.5);
  }
  body.guide-open .guide { transform: none; }
  .guide-head {
    display: flex;
    align-items: baseline;
    gap: 8px;
    padding: 11px 14px 9px;
    border-bottom: 1px solid #1f314a;
  }
  .guide-head b { font-size: 15px; }
  .guide-head span { flex: 1; font-size: 11px; color: #7c93b0; }
  .guide-body { flex: 1; overflow-y: auto; padding: 10px 12px 18px; display: flex; flex-direction: column; gap: 10px; }
  .g-sec > summary {
    list-style: none;
    display: flex;
    align-items: center;
    gap: 8px;
    padding: 9px 12px;
    border-radius: 10px;
    background: #16263b;
    border: 1px solid #2b415f;
    font-size: 13.5px;
    font-weight: 700;
    color: #7deefa;
    cursor: pointer;
  }
  .g-sec > summary::-webkit-details-marker { display: none; }
  .g-sec > summary::before { content: "▸"; color: #7c93b0; }
  .g-sec[open] > summary::before { content: "▾"; }
  .g-sec > summary .g-count { margin-left: auto; font-size: 11px; font-weight: 600; color: #9ab0ca; }
  .g-sec.dev > summary { color: #fcd34d; }
  .g-list { display: flex; flex-direction: column; gap: 9px; padding: 9px 0 2px; }
  .g-card {
    background: #111b2b;
    border: 1px solid #22344d;
    border-radius: 12px;
    padding: 10px 11px 11px;
    display: flex;
    flex-direction: column;
    gap: 8px;
    transition: border-color 0.12s;
  }
  .g-card:hover { border-color: #fbbf24; }
  .g-title { font-size: 13.5px; font-weight: 700; color: #f1f5f9; }
  .g-steps { display: flex; flex-wrap: wrap; align-items: flex-start; gap: 5px 7px; }
  .g-step { display: flex; flex-direction: column; align-items: center; gap: 3px; }
  .g-caps { display: flex; align-items: center; gap: 3px; min-height: 28px; }
  .g-step i { font-style: normal; font-size: 11px; color: #9ab0ca; }
  .g-next { color: #7c93b0; font-size: 14px; font-weight: 700; line-height: 28px; }
  .g-or { align-self: stretch; width: 1px; margin: 0 7px; background: #2b415f; }
  .kc {
    min-width: 30px;
    height: 28px;
    padding: 0 6px;
    border-radius: 7px;
    border: 1px solid #38bdf8;
    background: linear-gradient(180deg, #15435e 0%, #0d2b3e 100%);
    color: #fff;
    font-size: 13px;
    font-weight: 700;
    display: inline-flex;
    align-items: center;
    justify-content: center;
  }
  .kc.kb { border-color: #2b3f5e; background: #162235; color: #cbd5e1; font-family: Consolas, monospace; font-size: 12px; min-width: 26px; height: 24px; }
  .kc.chip { border-color: #35547a; background: #1d314d; font-size: 11.5px; font-weight: 600; padding: 0 9px; }
  .kc.chip.on { border-color: #38bdf8; background: #0e4a5c; }
  .g-plus { color: #cbd5e1; font-size: 13px; font-weight: 700; }
  .g-hold {
    margin-left: 3px;
    padding: 2px 7px;
    border-radius: 999px;
    background: #452809;
    border: 1px solid #f59e0b;
    color: #fcd34d;
    font-size: 11px;
    font-weight: 700;
  }
  .g-kb { display: flex; align-items: center; gap: 4px; font-size: 11px; color: #7c93b0; }
  .g-shots { display: flex; gap: 5px; }
  .g-shot {
    flex: 1;
    position: relative;
    aspect-ratio: 800 / 480;
    border-radius: 8px;
    overflow: hidden;
    border: 1px solid #263144;
    background: #05070b;
    cursor: zoom-in;
    display: flex;
    align-items: center;
    justify-content: center;
    font-size: 11px;
    color: #475569;
  }
  .g-shot img { display: none; position: absolute; inset: 0; width: 100%; height: 100%; }
  .g-shot.ready img { display: block; }
  .g-shot .g-tag {
    position: absolute; left: 5px; top: 5px; padding: 1px 6px; border-radius: 999px;
    background: rgba(5, 7, 11, 0.78); color: #e0f2fe; font-size: 10px; font-weight: 700;
  }
  .g-ring {
    position: absolute;
    border: 2px solid #fbbf24;
    border-radius: 7px;
    box-shadow: 0 0 0 2px rgba(0, 0, 0, 0.55), 0 0 12px rgba(251, 191, 36, 0.75);
    pointer-events: none;
  }
  .g-flow { display: flex; flex-wrap: wrap; align-items: center; gap: 5px; font-size: 11.5px; }
  .g-box { padding: 6px 9px; border-radius: 8px; border: 1px solid #35547a; background: #16263b; color: #e6eef8; text-align: center; line-height: 1.35; }
  .g-box b { display: block; font-size: 13px; color: #7deefa; }
  .g-box.warn { border-color: #991b1b; background: #2a1218; color: #fecaca; }
  .g-box.good { border-color: #2f6c92; }
  .g-note { font-size: 11.5px; color: #9ab0ca; line-height: 1.55; }
  .g-foot { font-size: 11px; color: #5b7090; padding: 2px 4px; }
  /* A manual entry under the mouse: the keys / buttons it is about light up on the page */
  .guide-hl { outline: 2px solid #fbbf24 !important; outline-offset: 2px; box-shadow: 0 0 18px rgba(251, 191, 36, 0.55) !important; }
</style>
</head>
<body>
<header>
  <div class="left-bar">
    <h1>CendoriRC UI 워크스페이스</h1>
    <div class="tabs">
      <button id="tab-sim" class="tab-btn active" onclick="switchTab('sim')">시뮬레이터 (1화면)</button>
      <button id="tab-board" class="tab-btn" onclick="switchTab('board')">실제 보드</button>
      <button id="tab-all" class="tab-btn" onclick="switchTab('all')">전체 화면 보기</button>
      <button id="tab-draft" class="tab-btn" onclick="switchTab('draft')">시안 (미채용)</button>
    </div>
    <span id="screenBadge" class="screen-badge">초기화 중...</span>
  </div>
  <div class="meta">
    <span id="status" class="pill">연결 중...</span>
    <span id="updated"></span>
    <button id="acBtn" class="top-btn on" onclick="toggleAcLink()">AC 연동: ON</button>
    <button class="top-btn" id="rebuildBtn" onclick="triggerRebuild()">다시 빌드</button>
  </div>
</header>
<pre id="errbox"></pre>

<!-- TAB 1: Interactive Single-Screen Simulator -->
<section id="panel-sim" class="panel active">
  <div class="stage">
    <div class="device">
      <div class="bezel">
        <canvas id="lcd" width="800" height="480"></canvas>
        <div id="offOverlay" class="off-overlay">
          <span>LCD OFF (전원 꺼짐)</span>
          <span style="font-size:12px;color:#334155;">전원 버튼(P)을 눌러 켜기</span>
        </div>
        <div id="waitSim" class="wait-overlay show">
          <div class="wait-card">
            <b>잠시만 기다려 주세요</b>
            <span id="waitSimMsg">시뮬레이터를 준비하고 있습니다.</span>
          </div>
        </div>
      </div>

      <div class="keypad">
        <div class="kp-group">
          <button id="btn-Power" class="key power on" data-btn="Power">
            <span class="ico">⏻</span><span class="lbl">전원</span>
          </button>
          <button id="btn-Setting" class="key" data-btn="Setting">
            <span class="ico">⚙</span><span class="lbl">설정</span>
          </button>
        </div>

        <div class="kp-group">
          <button id="btn-Left" class="key" data-btn="Left">
            <span class="ico">◀</span><span class="lbl">왼</span>
          </button>
          <div class="kp-ud">
            <button id="btn-Up" class="key sm" data-btn="Up">
              <span class="ico">▲</span><span class="lbl">위</span>
            </button>
            <button id="btn-Down" class="key sm" data-btn="Down">
              <span class="ico">▼</span><span class="lbl">아래</span>
            </button>
          </div>
          <button id="btn-Right" class="key" data-btn="Right">
            <span class="ico">▶</span><span class="lbl">오른쪽</span>
          </button>
        </div>

        <div class="kp-group">
          <button id="btn-Ok" class="key ok" data-btn="Ok" title="짧게: 칸으로 들어가기 · 테두리 없이 2초: 메인 화면 (기기 켜기 / 끄기는 칸을 고른 뒤 전원)">
            <span class="ico">OK</span><span class="lbl">짧게 들어가기</span>
          </button>
          <button id="btn-Back" class="key" data-btn="Back">
            <span class="ico">↩</span><span class="lbl">뒤돌아가기</span>
          </button>
        </div>
      </div>
    </div>

    <div class="hints">
      키보드 단축키: <kbd>P</kbd> 전원 · <kbd>S</kbd> 설정 · <kbd>←</kbd> <kbd>↑</kbd> <kbd>↓</kbd> <kbd>→</kbd> 방향 · <kbd>Enter</kbd> OK (짧게: 들어가기 · 테두리 없이 2초: 메인) · <kbd>Esc</kbd> 뒤돌아가기 · <kbd>H</kbd> 설명서
    </div>
  </div>
</section>

<!-- TAB: Real board - screen and 8 keys of a development-build board on USB (board_link.py) -->
<section id="panel-board" class="panel">
  <div class="stage">
    <div class="device">
      <div class="board-head">
        <span id="boardState" class="pill busy">확인 중</span>
        <span id="boardMsg" class="board-msg"></span>
        <button id="boardLiveBtn" class="top-btn" onclick="boardToggleLive()">화면 불러오기: OFF</button>
        <button class="top-btn" onclick="boardRefresh()">다시 확인</button>
        <button class="top-btn" onclick="boardShot()">화면 스크린샷</button>
      </div>

      <div class="bezel">
        <canvas id="rlcd" width="800" height="480"></canvas>
        <div id="waitBoard" class="wait-overlay show">
          <div class="wait-card">
            <b>보드 화면</b>
            <span id="waitBoardMsg">화면 스크린샷을 누르거나, 화면 불러오기를 켜면 가져옵니다.</span>
          </div>
        </div>
      </div>

      <div class="keypad">
        <div class="kp-group">
          <button id="rbtn-Power" class="key power" data-rbtn="Power">
            <span class="ico">⏻</span><span class="lbl">전원</span>
          </button>
          <button id="rbtn-Setting" class="key" data-rbtn="Setting">
            <span class="ico">⚙</span><span class="lbl">설정</span>
          </button>
        </div>

        <div class="kp-group">
          <button id="rbtn-Left" class="key" data-rbtn="Left">
            <span class="ico">◀</span><span class="lbl">왼</span>
          </button>
          <div class="kp-ud">
            <button id="rbtn-Up" class="key sm" data-rbtn="Up">
              <span class="ico">▲</span><span class="lbl">위</span>
            </button>
            <button id="rbtn-Down" class="key sm" data-rbtn="Down">
              <span class="ico">▼</span><span class="lbl">아래</span>
            </button>
          </div>
          <button id="rbtn-Right" class="key" data-rbtn="Right">
            <span class="ico">▶</span><span class="lbl">오른쪽</span>
          </button>
        </div>

        <div class="kp-group">
          <button id="rbtn-Ok" class="key ok" data-rbtn="Ok" title="짧게: 선택/편집 · 2초 길게: 에어컨 전원">
            <span class="ico">OK</span><span class="lbl">선택·2초AC</span>
          </button>
          <button id="rbtn-Back" class="key" data-rbtn="Back">
            <span class="ico">↩</span><span class="lbl">뒤돌아가기</span>
          </button>
        </div>
      </div>
    </div>

    <div class="hints">
      USB로 연결된 개발 보드의 화면과 버튼입니다. 「화면 불러오기」는 켜고 끌 수 있습니다. 켜면 지금 화면을 한 번 가져오고, 이 페이지의 버튼을 누른 뒤 약 2초 뒤에 다시 가져옵니다. 보드를 손으로 직접 누르면 웹은 모릅니다 — 그때는 화면 스크린샷입니다.<br>
      「화면 스크린샷」은 불러오기와 관계없이 지금 보드 화면을 한 번만 가져옵니다. 「다시 확인」은 연결만 다시 봅니다. 사진 한 장은 약 1초입니다. 그동안 누른 버튼은 사진이 끝난 뒤에 들어갑니다.<br><br>
      키보드 단축키: <kbd>P</kbd> 전원 · <kbd>S</kbd> 설정 · <kbd>←</kbd> <kbd>↑</kbd> <kbd>↓</kbd> <kbd>→</kbd> 방향 · <kbd>Enter</kbd> OK · <kbd>Esc</kbd> 뒤돌아가기 · 두 키 함께 누르기는 키보드로 · <kbd>H</kbd> 설명서
    </div>
  </div>
</section>

<!-- TAB 2: All-Screens Gallery (17 real firmware screens only) -->
<section id="panel-all" class="panel">
  <div id="waitGal" class="wait-overlay show">
    <div class="wait-card">
      <b>잠시만 기다려 주세요</b>
      <span>전체 화면을 준비하고 있습니다.</span>
    </div>
  </div>
  <div id="galleryWrap" class="gallery-wrap"></div>
</section>

<!-- TAB 3: Unapproved Design Drafts (separated from real firmware & gallery) -->
<section id="panel-draft" class="panel">
  <div id="waitDraft" class="wait-overlay show">
    <div class="wait-card">
      <b>잠시만 기다려 주세요</b>
      <span>시안 화면을 준비하고 있습니다.</span>
    </div>
  </div>
  <div id="draftWrap" class="gallery-wrap"></div>
</section>

<!-- 설명서 (manual): laid over the left side, opened / closed with the tab or the H key.
     The entries are built by the script below (GUIDE). -->
<button id="guideTab" class="guide-tab" onclick="toggleGuide(); this.blur()" title="설명서 열기 / 닫기 (키보드 H)">
  <span id="guideArrow">▶</span><span class="gt-txt">설명서</span><span class="gt-key">H</span>
</button>
<aside id="guide" class="guide">
  <div class="guide-head">
    <b>설명서</b>
    <span>그림을 누르면 크게 보입니다</span>
    <button class="top-btn" onclick="toggleGuide(false); this.blur()">닫기 ◀</button>
  </div>
  <div id="guideBody" class="guide-body"></div>
</aside>

<div id="modal" onclick="this.style.display='none'">
  <img id="modalImg" alt="">
  <span id="modalCap"></span>
</div>

<script>
const canvas = document.getElementById('lcd');
const ctx = canvas.getContext('2d');
const imgData = ctx.createImageData(800, 480);

const R5 = new Uint8Array(32), G6 = new Uint8Array(64), B5 = new Uint8Array(32);
for (let i = 0; i < 32; i++) { R5[i] = (i * 255 + 15) / 31 | 0; B5[i] = R5[i]; }
for (let i = 0; i < 64; i++) { G6[i] = (i * 255 + 31) / 63 | 0; }

let activeTab = 'sim';
let curSeq = -1;
let curGalVer = -1;
let acLinkOn = true;
let curManualVer = 0;
let holdTimer = null;
let held = [];  // simulator keys held now, in press order (two together: ◀ + ▶ 3 s, 설정 + ▲ ...)
let busyKey = false;
let liveBusy = false;
let jumpWait = false;
let lastStatus = { building: true, sim_ready: false, gallery_ready: false, wait: '' };

function switchTab(tab) {
  pressEndAll();  // a key held while the tab changes is let go
  boardUpAll();
  activeTab = tab;
  for (const t of ['sim', 'board', 'all', 'draft']) {
    document.getElementById('tab-' + t).classList.toggle('active', tab === t);
    document.getElementById('panel-' + t).classList.toggle('active', tab === t);
  }
  document.getElementById('screenBadge').style.display = tab === 'sim' ? '' : 'none';
  clearTimeout(boardFrameTimer);
  if (tab === 'board') boardRefresh();
}

function openZoom(src, title) {
  document.getElementById('modalImg').src = src;
  document.getElementById('modalCap').textContent = title + ' (1:1 실제 크기 800×480 · 클릭해서 닫기)';
  document.getElementById('modal').style.display = 'flex';
}

function renderGallery(items, ver, diffs) {
  const wrap = document.getElementById('galleryWrap');
  wrap.innerHTML = '';
  const diffKeys = Object.keys(diffs || {});

  const bar = document.createElement('div');
  bar.className = 'diff-bar';
  bar.innerHTML = diffKeys.length
    ? `<span>기준선 대비 <strong style="color:#fcd34d">${diffKeys.length}개 화면</strong> 변경됨: ${diffKeys.join(', ')}</span>`
    : `<span>기준선 대비 모든 화면 동일 (변경 없음)</span>`;
  const saveBtn = document.createElement('button');
  saveBtn.className = 'top-btn';
  saveBtn.textContent = '현재 17개 화면을 기준선으로 저장';
  saveBtn.onclick = async () => {
    await fetch('/api/save-baseline', { method: 'POST' });
    poll();
  };
  bar.appendChild(saveBtn);
  wrap.appendChild(bar);

  const groups = new Map();
  for (const it of items) {
    if (!groups.has(it.group)) groups.set(it.group, []);
    groups.get(it.group).push(it);
  }
  document.getElementById('tab-all').textContent = diffKeys.length
    ? `전체 화면 보기 (${items.length} · 변경 ${diffKeys.length})`
    : `전체 화면 보기 (${items.length})`;
  for (const [grp, list] of groups.entries()) {
    const sec = document.createElement('div');
    sec.innerHTML = `<h2 class="group-title">${grp} (${list.length})</h2>`;
    const grid = document.createElement('div');
    grid.className = 'grid';
    for (const it of list) {
      const d = (diffs || {})[it.id];
      const src = `/gallery/${encodeURIComponent(it.id)}.png?v=${ver}`;
      const card = document.createElement('div');
      card.className = d ? 'card changed' : 'card';
      const head = document.createElement('div');
      head.className = 'card-head';
      const badge = d ? `<span class="diff-badge">변경 ${d.pct}%</span>` : '';
      head.innerHTML = `<div class="card-info"><span class="card-title">${it.title}${badge}</span><span class="card-desc">${it.desc}</span></div>`;
      const acts = document.createElement('div');
      acts.className = 'card-actions';
      if (d) {
        const dbtn = document.createElement('button');
        dbtn.className = 'diff-btn';
        dbtn.textContent = 'Diff';
        dbtn.onclick = () => openZoom(`/diff/${encodeURIComponent(it.id)}_diff.png?v=${ver}`, `${it.title} · 변경 영역 (${d.pct}%)`);
        acts.appendChild(dbtn);
      }
      const btn = document.createElement('button');
      btn.className = 'jump-btn';
      btn.textContent = '시뮬레이터로 열기';
      btn.onclick = async () => {
        switchTab('sim');
        await sendAction('JUMP ' + it.id);
      };
      acts.appendChild(btn);
      head.appendChild(acts);
      const img = document.createElement('img');
      img.src = src;
      img.alt = it.title;
      img.loading = 'lazy';
      img.onclick = () => openZoom(src, it.title);
      card.appendChild(head);
      card.appendChild(img);
      grid.appendChild(card);
    }
    sec.appendChild(grid);
    wrap.appendChild(sec);
  }
}

function renderDrafts(items, ver) {
  const wrap = document.getElementById('draftWrap');
  wrap.innerHTML = '';
  document.getElementById('tab-draft').textContent = `시안 (${items.length})`;

  const bar = document.createElement('div');
  bar.className = 'diff-bar';
  bar.innerHTML = `<span><strong style="color:#7deefa">미채용 디자인 시안</strong> · 실제 펌웨어(<code>src/</code>)와 시뮬레이터 기본 4화면에는 포함되지 않습니다. (클릭 시 1:1 800×480 확대)</span>`;
  wrap.appendChild(bar);

  const groups = new Map();
  for (const it of items) {
    if (!groups.has(it.group)) groups.set(it.group, []);
    groups.get(it.group).push(it);
  }
  for (const [grp, list] of groups.entries()) {
    const sec = document.createElement('div');
    sec.innerHTML = `<h2 class="group-title">${grp} (${list.length})</h2>`;
    const grid = document.createElement('div');
    grid.className = 'grid';
    for (const it of list) {
      const src = `/gallery/${encodeURIComponent(it.id)}.png?v=${ver}`;
      const card = document.createElement('div');
      card.className = 'card';
      const head = document.createElement('div');
      head.className = 'card-head';
      head.innerHTML = `<div class="card-info"><span class="card-title">${it.title}</span><span class="card-desc">${it.desc}</span></div>`;
      const acts = document.createElement('div');
      acts.className = 'card-actions';
      const btn = document.createElement('button');
      btn.className = 'jump-btn';
      btn.textContent = '시뮬레이터로 테스트';
      btn.onclick = async () => {
        switchTab('sim');
        await sendAction('JUMP ' + it.id);
      };
      acts.appendChild(btn);
      head.appendChild(acts);
      const img = document.createElement('img');
      img.src = src;
      img.alt = it.title;
      img.loading = 'lazy';
      img.onclick = () => openZoom(src, it.title);
      card.appendChild(head);
      card.appendChild(img);
      grid.appendChild(card);
    }
    sec.appendChild(grid);
    wrap.appendChild(sec);
  }
}

function drawRgb565(buf, c = ctx, img = imgData) {  // default: the simulator's screen
  const src = new Uint16Array(buf);
  const dst = img.data;
  for (let i = 0, j = 0; i < src.length; i++, j += 4) {
    const p = src[i];
    dst[j]     = R5[(p >> 11) & 31];
    dst[j + 1] = G6[(p >> 5) & 63];
    dst[j + 2] = B5[p & 31];
    dst[j + 3] = 255;
  }
  c.putImageData(img, 0, 0);
}

async function fetchFrame() {
  const r = await fetch('/api/frame', { cache: 'no-store' });
  if (!r.ok) return;
  const buf = await r.arrayBuffer();
  if (buf.byteLength === 800 * 480 * 2) drawRgb565(buf);
}

function applyWaitOverlays(s) {
  const simOn = !s.sim_ready || s.building || jumpWait;
  const galOn = !s.gallery_ready;
  const waitSim = document.getElementById('waitSim');
  const waitGal = document.getElementById('waitGal');
  const waitDraft = document.getElementById('waitDraft');
  const waitSimMsg = document.getElementById('waitSimMsg');
  if (waitSimMsg) {
    waitSimMsg.textContent = jumpWait
      ? '다른 화면으로 옮기는 중입니다.'
      : (s.wait || '시뮬레이터를 준비하고 있습니다.');
  }
  if (waitSim) waitSim.classList.toggle('show', simOn);
  if (waitGal) waitGal.classList.toggle('show', galOn);
  if (waitDraft) waitDraft.classList.toggle('show', galOn);
}

function applyStatus(s) {
  lastStatus = s;
  const st = document.getElementById('status');
  const err = document.getElementById('errbox');
  applyWaitOverlays(s);
  if (s.mode === 'release') {  // the user's copy: no compile errors, but AC / keys still work
    st.textContent = s.sim_ready ? `배포 버전 v${s.version} (${s.last_ok})` : '잠시만 기다려 주세요';
    st.className = s.sim_ready ? 'pill' : 'pill busy';
    document.getElementById('updated').textContent = '';
    err.style.display = 'none';
    const rb = document.getElementById('rebuildBtn');
    if (rb) rb.textContent = '처음 상태로';
  } else if (s.error && !s.sim_ready) {
    st.textContent = '컴파일 오류';
    st.className = 'pill err';
  } else if (s.building || !s.sim_ready) {
    st.textContent = '잠시만 기다려 주세요';
    st.className = 'pill busy';
  } else if (!s.gallery_ready) {
    st.textContent = '시뮬레이터 준비됨 · 전체 화면 준비 중';
    st.className = 'pill busy';
  } else if (s.error) {
    st.textContent = '컴파일 오류';
    st.className = 'pill err';
  } else {
    st.textContent = '작업용 · 실시간 감시 중 (저장 시 자동 반영)';
    st.className = 'pill';
  }
  if (s.mode !== 'release') {
    document.getElementById('updated').textContent = s.last_ok ? `v${s.version} (${s.last_ok}, ${s.last_duration}s)` : '';
    if (s.error) { err.style.display = 'block'; err.textContent = s.error; }
    else { err.style.display = 'none'; }
  }

  const m = s.meta || {};
  if (m.screen) document.getElementById('screenBadge').textContent = m.screen;
  const pwrBtn = document.getElementById('btn-Power');
  const offOv = document.getElementById('offOverlay');
  if (m.backlight === false) {
    pwrBtn.classList.remove('on');
    offOv.classList.add('show');
  } else {
    pwrBtn.classList.add('on');
    offOv.classList.remove('show');
  }
  if (typeof m.ac_link === 'boolean') {
    acLinkOn = m.ac_link;
    const acBtn = document.getElementById('acBtn');
    acBtn.textContent = `AC 연동: ${acLinkOn ? 'ON' : 'OFF'}`;
    acBtn.className = acLinkOn ? 'top-btn on' : 'top-btn';
  }
  if (s.manual && s.manual.ver > 0 && s.manual.ver !== curManualVer) {
    curManualVer = s.manual.ver;
    applyGuideShots(s.manual);
  }
  if (s.gallery_ver !== curGalVer && s.gallery_ver > 0 && s.gallery) {
    curGalVer = s.gallery_ver;
    renderGallery(s.gallery, s.gallery_ver, s.diffs || {});
    renderDrafts(s.drafts || [], s.gallery_ver);
  }
}

async function sendAction(cmd) {
  if (busyKey && cmd === 'TICK') return;
  const isJump = cmd.startsWith('JUMP ');
  if (isJump) {
    jumpWait = true;
    applyWaitOverlays(lastStatus);
  }
  busyKey = true;
  try {
    const r = await fetch('/api/cmd', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ cmd }),
    });
    if (!r.ok) return;
    const s = await r.json();
    applyStatus(s);
    if (s.frame_seq !== curSeq) {
      curSeq = s.frame_seq;
      await fetchFrame();
    }
  } finally {
    busyKey = false;
    if (isJump) {
      jumpWait = false;
      applyWaitOverlays(lastStatus);
    }
  }
}

// Each held key gets its own DOWN and its own UP. (Before, only the last key
// pressed was remembered: with two keys down, the first one never got its UP
// and stayed pressed in the simulator.)
function pressStart(btn) {
  if (held.includes(btn)) return;
  held.push(btn);
  const el = document.getElementById('btn-' + btn);
  if (el) el.classList.add('active');
  sendAction('DOWN ' + btn);
  if (!holdTimer) holdTimer = setInterval(() => sendAction('TICK'), 150);
}

function pressEnd(btn) {
  const i = held.indexOf(btn);
  if (i < 0) return;
  held.splice(i, 1);
  if (!held.length) {
    clearInterval(holdTimer);
    holdTimer = null;
  }
  const el = document.getElementById('btn-' + btn);
  if (el) el.classList.remove('active');
  sendAction('UP ' + btn);
}

function pressEndAll() {
  for (const b of held.slice()) pressEnd(b);
}

document.querySelectorAll('.key[data-btn]').forEach(el => {
  const btn = el.dataset.btn;
  el.addEventListener('pointerdown', e => {
    e.preventDefault();
    el.setPointerCapture(e.pointerId);
    pressStart(btn);
  });
  el.addEventListener('pointerup', e => {
    e.preventDefault();
    pressEnd(btn);
  });
  el.addEventListener('pointercancel', () => pressEnd(btn));
});

// ---- "실제 보드" tab: screen and 8 keys of a real board over USB (/api/board, board_link.py) ----
// Keys: the page sends the list of keys held now. While a key is down the list is sent again
// every 400 ms (the board holds a key for 1.2 s per message), and an empty list lets go.
// Screen: no key can be sent while a picture travels (dashboard ~0.6 s, settings screen ~1.1 s;
// 6 s and more from a board whose firmware has no "shot N z" yet). A picture every few seconds
// loaded the board enough to disturb its display (2026-12-21), so there is no timed loop:
//   "화면 불러오기" off (default): no picture
//   "화면 불러오기" on: one picture when turned on, then one 1.3 s after a web key is let go.
//     1.3 s: a dashboard slide ends 1.0 - 1.25 s after the key. A second picture right after
//     the first, or a picture at 0.8 s, made the last part of the slide slower and Hangul on
//     the web copy look broken (measured 2026-12-18: move 312-341 ms -> 323-411 ms).
//   "화면 스크린샷": one picture of the board now on the same screen, whether load is on or off
//   tab open / "다시 확인": connection check only, no picture
//   a key on the board itself is not seen here: use 화면 스크린샷
const rctx = document.getElementById('rlcd').getContext('2d');
const rimg = rctx.createImageData(800, 480);
let boardHeld = [];            // keys held now (two at most: the board's "key combo")
let boardQueue = Promise.resolve();  // one request at a time, in order: a release never overtakes its press
let boardWaiting = 0;
let boardAlive = null;
let boardOk = false;           // the board answered last time
let boardLastMsg = '';
let boardLiveOn = false;       // "화면 불러오기": pictures after web keys, off until turned on
let boardOwedLive = false;     // a load picture was asked for (turned on, or web key let go while on)
let boardOwedShot = false;     // "화면 스크린샷": one picture, independent of load on/off
let boardHasPic = false;       // a picture is on the one screen (keep it when load is off)
let boardTookMs = 900;         // how long the last picture took
let boardFrameTimer = null;

function boardLiveLabel() {
  const btn = document.getElementById('boardLiveBtn');
  btn.textContent = boardLiveOn ? '화면 불러오기: ON' : '화면 불러오기: OFF';
  btn.className = boardLiveOn ? 'top-btn on' : 'top-btn';
}

function boardShowNeedPic() {
  if (boardHasPic) return;
  document.getElementById('waitBoardMsg').textContent =
    '화면 스크린샷을 누르거나, 화면 불러오기를 켜면 가져옵니다.';
  document.getElementById('waitBoard').classList.add('show');
}

function boardShow(r) {
  boardOk = !!r.ok;
  boardLastMsg = r.msg || '';
  const st = document.getElementById('boardState');
  st.textContent = r.ok ? '연결됨' : '연결 안 됨';
  st.className = r.ok ? 'pill' : 'pill err';
  document.getElementById('boardMsg').textContent = boardLastMsg;
  if (!r.ok) {  // the picture on the page is old now: say why over it
    document.getElementById('waitBoardMsg').textContent = r.msg || '보드와 연결되지 않았습니다.';
    document.getElementById('waitBoard').classList.add('show');
  } else if (!boardLiveOn) {
    boardShowNeedPic();
  }
}

function boardFrameSoon(ms) {
  clearTimeout(boardFrameTimer);
  boardFrameTimer = setTimeout(boardFrame, ms);
}

function boardWantPicture() {
  return boardOwedShot || (boardOwedLive && boardLiveOn);
}

// One picture when asked, always on the one screen. Screenshot first if both are waiting.
function boardFrame() {
  if (activeTab !== 'board') return;
  if (!boardWantPicture()) return;
  if (boardHeld.length || boardWaiting) return boardFrameSoon(200);    // keys go first
  if (!boardOk) {
    const msg = boardLastMsg || '보드와 연결되지 않았습니다.';
    document.getElementById('waitBoardMsg').textContent = msg;
    document.getElementById('waitBoard').classList.add('show');
    boardOwedShot = false;
    boardOwedLive = false;
    return;
  }
  if (boardOwedShot) boardOwedShot = false;
  else boardOwedLive = false;
  boardWaiting++;
  boardQueue = boardQueue.then(async () => {
    const t0 = performance.now();
    const msg = document.getElementById('boardMsg');
    const slow = setTimeout(() => {
      msg.textContent = '화면을 가져오는 중입니다. 지금 누른 버튼은 끝난 뒤에 들어갑니다.';
    }, 1500);
    let drawn = false;
    try {
      const r = await fetch('/api/board/frame', { cache: 'no-store' });
      const type = r.headers.get('Content-Type') || '';
      if (r.ok && type.startsWith('application/octet-stream')) {
        const buf = await r.arrayBuffer();
        if (buf.byteLength === 800 * 480 * 2) {
          drawRgb565(buf, rctx, rimg);
          document.getElementById('waitBoard').classList.remove('show');
          boardHasPic = true;
          drawn = true;
        }
      } else if (r.ok) {
        const j = await r.json();
        if (j.state !== 'badframe') boardShow(j);  // badframe: keep the old picture
        else if (!boardHasPic) {
          document.getElementById('waitBoardMsg').textContent = '화면을 가져오지 못했습니다. 화면 스크린샷을 다시 눌러 주세요.';
          document.getElementById('waitBoard').classList.add('show');
        }
      }
    } catch (e) {
      boardShow({ ok: false, msg: '서버 꺼짐' });
    } finally {
      clearTimeout(slow);
      msg.textContent = boardLastMsg;
      const took = performance.now() - t0;
      if (drawn || took > 2500) boardTookMs = took;
      boardWaiting--;
      if (boardOwedShot) boardFrameSoon(400);
      else if (boardOwedLive && boardLiveOn) boardFrameSoon(boardTookMs > 2500 ? 3000 : 1300);
    }
  });
}

function boardPost(body) {
  const text = JSON.stringify(body);  // the state now, not when the queue gets to it
  boardWaiting++;
  boardQueue = boardQueue.then(async () => {
    try {
      const r = await fetch('/api/board', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: text,
      });
      boardShow(r.ok ? await r.json() : { ok: false, msg: '미리보기를 다시 시작해 주세요.' });
    } catch (e) {
      boardShow({ ok: false, msg: '서버 꺼짐' });
    } finally {
      boardWaiting--;
    }
  });
}

function boardSync() {
  boardPost({ held: boardHeld });
  if (!boardHeld.length && boardLiveOn) {  // let go: show what the web key did
    boardOwedLive = true;
    boardFrameSoon(boardTookMs > 2500 ? 3000 : 1300);
  }
  clearInterval(boardAlive);
  boardAlive = boardHeld.length
    ? setInterval(() => { if (!boardWaiting) boardPost({ held: boardHeld }); }, 400)
    : null;
}

function boardDown(btn) {
  if (boardHeld.includes(btn) || boardHeld.length >= 2) return;
  boardHeld.push(btn);
  document.getElementById('rbtn-' + btn).classList.add('active');
  boardSync();
}

function boardUp(btn) {
  const i = boardHeld.indexOf(btn);
  if (i < 0) return;
  boardHeld.splice(i, 1);
  document.getElementById('rbtn-' + btn).classList.remove('active');
  boardSync();
}

function boardUpAll() {
  if (!boardHeld.length) return;
  for (const b of boardHeld) document.getElementById('rbtn-' + b).classList.remove('active');
  boardHeld = [];
  boardSync();
}

function boardCheck() {
  boardPost({ check: true });
}

function boardRefresh() {  // tab opened, or "다시 확인": is the board there (no picture)
  boardCheck();
}

function boardToggleLive() {
  boardLiveOn = !boardLiveOn;
  boardLiveLabel();
  if (boardLiveOn) {
    boardCheck();
    boardOwedLive = true;
    if (!boardHasPic) {
      document.getElementById('waitBoardMsg').textContent = '화면을 가져오는 중입니다.';
      document.getElementById('waitBoard').classList.add('show');
    }
    boardFrameSoon(50);
  } else {
    boardOwedLive = false;
    boardShowNeedPic();
  }
}

function boardShot() {  // one picture of the board now, whether load is on or off
  boardCheck();
  boardOwedShot = true;
  if (!boardHasPic) {
    document.getElementById('waitBoardMsg').textContent = '현재 보드 화면을 가져오는 중입니다.';
    document.getElementById('waitBoard').classList.add('show');
  }
  boardFrameSoon(50);
}

document.querySelectorAll('.key[data-rbtn]').forEach(el => {
  const btn = el.dataset.rbtn;
  el.addEventListener('pointerdown', e => {
    e.preventDefault();
    el.setPointerCapture(e.pointerId);
    boardDown(btn);
  });
  el.addEventListener('pointerup', e => {
    e.preventDefault();
    boardUp(btn);
  });
  el.addEventListener('pointercancel', () => boardUp(btn));
});

// ---- 설명서 (manual box) -----------------------------------------------------
// Two groups: what a user cannot easily tell from the screen, and what only
// developers know. Short on purpose: key caps and a picture first, one line of text.
//   steps: k = keys, plus = pressed together, hold = how long, l = word under the keys,
//          or = a dividing line before this step instead of "→" (another choice, not the next step)
//   kb:    the same keys on the keyboard (the mouse presses one key at a time)
//   shots: [picture name in /manual/ (manual_shots.py), small label]
//   flow:  boxes and words in a row; els: page elements lit up while the mouse is on the entry
const KC = { Power: '⏻', Setting: '⚙', Left: '◀', Up: '▲', Down: '▼', Right: '▶', Ok: 'OK', Back: '↩' };
const GUIDE = [
  { id: 'user', title: '화면만 봐서는 알기 어려운 것', open: true, items: [
    { t: '값은 OK를 눌러야 바뀝니다',
      steps: [{ k: ['Up', 'Down'], l: '칸 고르기' }, { k: ['Left', 'Right'], l: '값 바꾸기' }, { k: ['Ok'], l: '적용' }],
      shots: [['pick']],
      n: 'OK 전에는 기기로 보내지 않습니다. ↩ 는 취소.' },
    { t: '화면 넘기기 · 메인 화면 정하기',
      steps: [{ k: ['Left', 'Right'], l: '화면 1 ~ 4' }, { k: ['Ok'], hold: '2초', l: '이 화면을 메인으로', or: true }],
      shots: [['dash1', '1'], ['dash2', '2'], ['dash3', '3'], ['dash4', '4']],
      n: '아무 칸도 고르지 않았을 때입니다 (골랐으면 ↩ 먼저). 짧게 누르면 칸으로 들어갑니다. 꺼진 화면을 켜면 메인 화면부터 나옵니다.' },
    { t: '에어컨 · 환기 켜기 / 끄기',
      steps: [{ k: ['Up'], l: '에어컨 칸 (환기는 ▼)' }, { k: ['Power'], l: '켜기 / 끄기' }],
      shots: [['ac_card']],
      n: '고른 칸의 기기만 켜지고 꺼집니다. 화면은 꺼지지 않습니다. 화면 1 · 3에서는 줄을 고른 뒤 전원이 환기입니다.' },
    { t: '전원 버튼: 칸을 안 골랐을 때',
      steps: [{ k: ['Power'], l: '화면 어둡게' }, { k: ['Power'], l: '다시 밝게' }],
      n: '기기는 그대로 돌아갑니다.' },
    { t: '잠금',
      steps: [{ k: ['Left', 'Right'], plus: true, hold: '3초' }], kb: ['←', '→'],
      shots: [['lock']],
      n: '같은 방법으로 풉니다. 잠긴 동안은 전원 · 모드 · 풍량이 바뀌지 않습니다.' },
    { t: '히터 사용 켜기 / 끄기',
      steps: [{ k: ['Up', 'Down'], plus: true, hold: '3초' }], kb: ['↑', '↓'],
      shots: [['heater']],
      n: '히터 표시는 본체가 히터 가동을 알려 줄 때만 위쪽 줄에 보입니다 (사용만 켜진 동안은 안 보임). 시뮬레이터는 켜면 바로 가동으로 봅니다.' },
    { t: '화면이 밀렸을 때 다시 맞춤',
      steps: [{ k: ['Down', 'Back'], plus: true, hold: '3초' }], kb: ['↓', 'Esc'],
      n: '시뮬에서는 안내만 나옵니다. 실제 화면 밀림을 고치는 것은 개발용 보드입니다. 설정이 열려 있으면 안 됩니다. 코드는 3초지만 실제 기기는 4~5초 눌러야 할 때가 있습니다.' },
    { t: '풍량 0 (바람 멈춤)',
      steps: [{ k: ['Setting', 'Up'], plus: true, l: '함께' }], kb: ['S', '↑'],
      shots: [['fan0']],
      n: '설정만 눌렀다 떼면 설정 화면이 열립니다.' },
    { t: '기기 설정 들어가기 (PIN)',
      steps: [{ k: ['Setting'], l: '설정' }, { k: ['Down'], l: '기기 설정까지' }, { k: ['Ok'], l: 'PIN 칸' }, { k: ['Ok'], l: '0000 확인' }],
      shots: [['pin', 'PIN'], ['eng', '들어간 뒤']],
      n: '처음 PIN 은 0000 입니다 (PIN 설정에서 바꿈). 안에는 ID · VSP · PIN · 삼성 연동 · 기능 설정.' },
  ] },
];

function gEl(tag, cls, text) {
  const e = document.createElement(tag);
  if (cls) e.className = cls;
  if (text != null) e.textContent = text;
  return e;
}

function guideSteps(steps) {
  const row = gEl('div', 'g-steps');
  steps.forEach((st, i) => {
    if (i) row.appendChild(st.or ? gEl('span', 'g-or') : gEl('span', 'g-next', '→'));
    const box = gEl('div', 'g-step');
    const caps = gEl('div', 'g-caps');
    st.k.forEach((k, j) => {
      if (j && st.plus) caps.appendChild(gEl('span', 'g-plus', '+'));
      caps.appendChild(gEl('span', 'kc', KC[k]));
    });
    if (st.hold) caps.appendChild(gEl('span', 'g-hold', st.hold));
    box.appendChild(caps);
    if (st.l) box.appendChild(gEl('i', '', st.l));
    row.appendChild(box);
  });
  return row;
}

function guideShots(list, title) {
  const row = gEl('div', 'g-shots');
  for (const [name, tag] of list) {
    const d = gEl('div', 'g-shot', '그림 준비 중');
    d.dataset.shot = name;
    const img = gEl('img');
    img.alt = title;
    d.appendChild(img);
    if (tag) d.appendChild(gEl('span', 'g-tag', tag));
    const ring = gEl('span', 'g-ring');
    ring.style.display = 'none';
    d.appendChild(ring);
    d.onclick = () => {
      if (d.classList.contains('ready')) openZoom(img.src, title + (tag ? ' · ' + tag : ''));
    };
    row.appendChild(d);
  }
  return row;
}

function guideFlow(flow) {
  const row = gEl('div', 'g-flow');
  for (const f of flow) {
    if (typeof f === 'string') {
      row.appendChild(gEl('span', 'g-next', f));
      continue;
    }
    const box = gEl('div', 'g-box' + (f.c ? ' ' + f.c : ''));
    if (f.b) box.appendChild(gEl('b', '', f.b));
    box.appendChild(document.createTextNode(f.t));
    row.appendChild(box);
  }
  return row;
}

function buildGuide() {
  const body = document.getElementById('guideBody');
  let saved = null;
  try { saved = JSON.parse(localStorage.getItem('guideSecs') || 'null'); } catch (e) {}
  for (const sec of GUIDE) {
    const det = gEl('details', 'g-sec ' + sec.id);
    det.open = Array.isArray(saved) ? saved.includes(sec.id) : sec.open;
    const sum = gEl('summary', '', sec.title);
    sum.appendChild(gEl('span', 'g-count', sec.items.length + '개'));
    det.appendChild(sum);
    const list = gEl('div', 'g-list');
    for (const it of sec.items) {
      const card = gEl('div', 'g-card');
      card.appendChild(gEl('div', 'g-title', it.t));
      if (it.steps) card.appendChild(guideSteps(it.steps));
      if (it.kb) {
        const kb = gEl('div', 'g-kb', '두 키는 키보드로 ');
        it.kb.forEach((k, j) => {
          if (j) kb.appendChild(gEl('span', 'g-plus', '+'));
          kb.appendChild(gEl('span', 'kc kb', k));
        });
        card.appendChild(kb);
      }
      if (it.chips) {
        const row = gEl('div', 'g-caps');
        for (const [text, cls] of it.chips) row.appendChild(gEl('span', 'kc chip ' + cls, text));
        card.appendChild(row);
      }
      if (it.flow) card.appendChild(guideFlow(it.flow));
      if (it.shots) card.appendChild(guideShots(it.shots, it.t));
      if (it.n) card.appendChild(gEl('div', 'g-note', it.n));
      // While the mouse is on an entry, the keys / buttons it is about light up on the page.
      const ids = (it.els || []).slice();
      for (const st of it.steps || []) for (const k of st.k) ids.push('btn-' + k, 'rbtn-' + k);
      const light = on => ids.forEach(id => {
        const e = document.getElementById(id);
        if (e) e.classList.toggle('guide-hl', on);
      });
      card.addEventListener('mouseenter', () => light(true));
      card.addEventListener('mouseleave', () => light(false));
      list.appendChild(card);
    }
    det.appendChild(list);
    det.addEventListener('toggle', () => {
      const open = GUIDE.filter(g => document.querySelector('.g-sec.' + g.id).open).map(g => g.id);
      try { localStorage.setItem('guideSecs', JSON.stringify(open)); } catch (e) {}
    });
    sum.addEventListener('click', () => setTimeout(() => sum.blur(), 0));  // Enter / Space stay the OK key
    body.appendChild(det);
  }
  body.appendChild(gEl('div', 'g-foot', '그림은 지금 보이는 버전의 화면을 자동으로 찍은 것입니다.'));
}

function applyGuideShots(man) {  // the pictures of this build are ready (or were taken again)
  document.querySelectorAll('.g-shot').forEach(d => {
    const name = d.dataset.shot;
    d.querySelector('img').src = `/manual/${name}.png?v=${man.ver}`;
    d.classList.add('ready');
    const ring = d.querySelector('.g-ring');
    const box = (man.rings || {})[name];
    if (box) {
      ring.style.left = (box[0] * 100) + '%';
      ring.style.top = (box[1] * 100) + '%';
      ring.style.width = ((box[2] - box[0]) * 100) + '%';
      ring.style.height = ((box[3] - box[1]) * 100) + '%';
      ring.style.display = '';
    } else {
      ring.style.display = 'none';
    }
  });
}

function setGuide(open) {
  document.body.classList.toggle('guide-open', open);
  document.getElementById('guideArrow').textContent = open ? '◀' : '▶';
}

function toggleGuide(on) {
  const open = typeof on === 'boolean' ? on : !document.body.classList.contains('guide-open');
  document.body.classList.add('guide-anim');
  setGuide(open);
  try { localStorage.setItem('guideOpen', open ? '1' : '0'); } catch (e) {}
}

function placeGuide() {  // the box starts right under the top bar
  document.getElementById('guide').style.top = document.querySelector('header').offsetHeight + 'px';
}

buildGuide();
placeGuide();
window.addEventListener('resize', placeGuide);
{
  let was = null;
  try { was = localStorage.getItem('guideOpen'); } catch (e) {}
  // First visit: open when the window has room for the box beside the screen frame.
  setGuide(was === null ? window.innerWidth >= 1600 : was === '1');
}

const KEY_MAP = {
  'p': 'Power', 'P': 'Power',
  's': 'Setting', 'S': 'Setting', 'm': 'Setting', 'M': 'Setting',
  'ArrowLeft': 'Left',
  'ArrowUp': 'Up',
  'ArrowDown': 'Down',
  'ArrowRight': 'Right',
  'Enter': 'Ok', ' ': 'Ok',
  'Escape': 'Back', 'Backspace': 'Back',
};
// The letter keys by position too: with the Korean input mode on, e.key is not 'p' / 's'.
const CODE_MAP = { 'KeyP': 'Power', 'KeyS': 'Setting', 'KeyM': 'Setting' };

window.addEventListener('keydown', e => {
  if (document.getElementById('modal').style.display === 'flex') {
    if (e.key === 'Escape') document.getElementById('modal').style.display = 'none';
    return;
  }
  if (e.code === 'KeyH' && !e.ctrlKey && !e.altKey && !e.metaKey) {  // 설명서 열기 / 닫기
    if (!e.repeat) toggleGuide();
    return;
  }
  if (activeTab !== 'sim' && activeTab !== 'board') return;
  const btn = KEY_MAP[e.key] || CODE_MAP[e.code];
  if (!btn) return;
  e.preventDefault();
  if (e.repeat) return;
  if (activeTab === 'board') boardDown(btn);
  else pressStart(btn);
});
window.addEventListener('keyup', e => {
  if (activeTab !== 'sim' && activeTab !== 'board') return;
  const btn = KEY_MAP[e.key] || CODE_MAP[e.code];
  if (!btn) return;
  e.preventDefault();
  if (activeTab === 'board') boardUp(btn);
  else pressEnd(btn);
});
window.addEventListener('blur', () => {
  pressEndAll();
  boardUpAll();
});

async function toggleAcLink() {
  await sendAction('AC_LINK ' + (acLinkOn ? '0' : '1'));
}

async function triggerRebuild() {
  await fetch('/api/rebuild', { method: 'POST' });
  poll();
}

async function poll() {
  try {
    const r = await fetch('/api/status', { cache: 'no-store' });
    const s = await r.json();
    applyStatus(s);
    if (s.frame_seq !== curSeq && s.frame_seq > 0) {
      curSeq = s.frame_seq;
      await fetchFrame();
    }
  } catch (e) {
    const st = document.getElementById('status');
    st.textContent = '서버 꺼짐';
    st.className = 'pill err';
  }
}

async function liveTick() {
  if (activeTab !== 'sim' || held.length || busyKey || liveBusy) return;
  liveBusy = true;
  try {
    await sendAction('TICK');
  } finally {
    liveBusy = false;
  }
}

poll();
setInterval(poll, 700);
setInterval(liveTick, 80);
</script>
</body>
</html>
"""


class Handler(BaseHTTPRequestHandler):
    def log_message(self, fmt, *args):
        pass

    def _send_json(self, obj, code=200):
        data = json.dumps(obj, ensure_ascii=False).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        path = self.path.split("?", 1)[0]
        if path == "/" or path == "/index.html":
            data = HTML.encode("utf-8")
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)
            return
        if path == "/api/status":
            with sim_lock:
                snap = dict(state)
            self._send_json(snap)
            return
        if path == "/api/frame":
            with sim_lock:
                data = latest_fb
            self.send_response(200)
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Cache-Control", "no-store")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)
            return
        if path == "/api/board/frame":  # "실제 보드" tab: the board's screen now (RGB565), or why not (JSON)
            data, res = board_link.frame()
            if data is None:
                self._send_json(res)
                return
            self.send_response(200)
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Cache-Control", "no-store")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)
            return
        if path.startswith("/gallery/"):
            name = os.path.basename(path[9:])
            full = os.path.join(GALLERY_DIR, name)
            if os.path.isfile(full):
                with open(full, "rb") as f:
                    data = f.read()
                self.send_response(200)
                self.send_header("Content-Type", "image/png")
                self.send_header("Cache-Control", "no-store")
                self.send_header("Content-Length", str(len(data)))
                self.end_headers()
                self.wfile.write(data)
                return
        if path.startswith("/manual/"):  # pictures of the manual box
            name = os.path.basename(path[8:])
            full = os.path.join(MANUAL_DIR, name)
            if name.endswith(".png") and os.path.isfile(full):
                with open(full, "rb") as f:
                    data = f.read()
                self.send_response(200)
                self.send_header("Content-Type", "image/png")
                self.send_header("Cache-Control", "no-store")
                self.send_header("Content-Length", str(len(data)))
                self.end_headers()
                self.wfile.write(data)
                return
        if path.startswith("/diff/"):
            name = os.path.basename(path[6:])
            full = os.path.join(ui_diff.DIFF_DIR, name)
            if os.path.isfile(full):
                with open(full, "rb") as f:
                    data = f.read()
                self.send_response(200)
                self.send_header("Content-Type", "image/png")
                self.send_header("Cache-Control", "no-store")
                self.send_header("Content-Length", str(len(data)))
                self.end_headers()
                self.wfile.write(data)
                return
        self.send_error(404)

    def do_POST(self):
        path = self.path.split("?", 1)[0]
        if path == "/api/save-baseline":
            ui_diff.save_baseline(GALLERY_DIR, ui_diff.BASELINE_DIR)
            with sim_lock:
                state["diffs"] = {}
                state["gallery_ver"] += 1
                snap = dict(state)
            self._send_json(snap)
            return
        if path == "/api/cmd":
            length = int(self.headers.get("Content-Length", "0"))
            raw = self.rfile.read(length) if length > 0 else b"{}"
            try:
                body = json.loads(raw.decode("utf-8"))
                cmd = str(body.get("cmd", "")).strip()
            except Exception:
                self.send_error(400)
                return
            with sim_lock:
                if cmd and not state["building"]:
                    send_cmd_locked(cmd)
                snap = dict(state)
            self._send_json(snap)
            return
        if path == "/api/board":  # "실제 보드" tab: keys of a real board on USB
            length = int(self.headers.get("Content-Length", "0"))
            raw = self.rfile.read(length) if length > 0 else b"{}"
            try:
                body = json.loads(raw.decode("utf-8"))
                held = [str(x) for x in (body.get("held") or [])]
                check = bool(body.get("check"))
            except Exception:
                self.send_error(400)
                return
            self._send_json(board_link.check() if check else board_link.set_held(held))
            return
        if path == "/api/rebuild":
            if state["mode"] == "release":  # no compiling here: restart the deployed build
                if release_cur:
                    threading.Thread(target=load_release, args=(release_cur,), daemon=True).start()
            else:
                threading.Thread(target=rebuild_and_restart, args=("manual",), daemon=True).start()
            self.send_response(202)
            self.end_headers()
            return
        self.send_error(404)


class PreviewServer(ThreadingHTTPServer):
    # Python's HTTP server sets SO_REUSEADDR, and on Windows that lets a second
    # preview open a port the first one is still listening on: two servers on
    # one port, and the browser may wait forever on the wrong one. On Windows
    # the port is taken alone, so a busy port moves us to the next one.
    allow_reuse_address = os.name != "nt"

    def server_bind(self):
        if os.name == "nt" and hasattr(socket, "SO_EXCLUSIVEADDRUSE"):
            self.socket.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
        super().server_bind()


def running_preview(first_port, mode, count=20):
    """URL of a preview (this program, same mode) already answering on one of the ports, or None."""
    no_proxy = urllib.request.build_opener(urllib.request.ProxyHandler({}))
    for p in range(first_port, first_port + count):
        try:
            with no_proxy.open(f"http://127.0.0.1:{p}/api/status", timeout=1.0) as r:
                body = r.read()
                if r.status == 200 and b'"gallery_ver"' in body:
                    if json.loads(body.decode("utf-8")).get("mode", "dev") == mode:
                        return f"http://127.0.0.1:{p}"
        except (OSError, ValueError):
            continue
    return None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--dev", action="store_true",
                    help="work preview: rebuild on save, show errors and tests (default port 8766)")
    ap.add_argument("--port", type=int, default=None)
    ap.add_argument("--no-browser", action="store_true")
    args = ap.parse_args()
    release = not args.dev
    if args.port is None:
        args.port = 8765 if release else 8766
    state["mode"] = "release" if release else "dev"

    url = running_preview(args.port, state["mode"])
    if url:
        print(f"\n  The UI preview is already running at {url} - opening that one (no second copy).")
        if not args.no_browser:
            webbrowser.open(url)
        return

    state["building"] = True
    state["sim_ready"] = False
    state["gallery_ready"] = False
    state["wait"] = "잠시만 기다려 주세요. 시뮬레이터를 준비하고 있습니다."

    server = None
    port = args.port
    for p in range(args.port, args.port + 20):
        try:
            server = PreviewServer(("127.0.0.1", p), Handler)
            port = p
            break
        except OSError:
            continue
    if server is None:
        print("ERROR: Could not bind a local port.", file=sys.stderr)
        sys.exit(1)

    url = f"http://127.0.0.1:{port}"
    if release:
        print(f"\n  CendoriRC UI preview (deployed version) running at {url}")
        print("  Changes only with tools/ui_preview/deploy.py (Ctrl+C to stop)\n", flush=True)
    else:
        print(f"\n  CendoriRC UI Workspace - WORK copy (rebuilds on save) running at {url}")
        print("  Watching src/ui/ ... Save any UI file to auto-rebuild & reload (Ctrl+C to stop)\n", flush=True)
    if not args.no_browser:
        webbrowser.open(url)
    if release:
        threading.Thread(target=release_loop, daemon=True).start()
    else:
        threading.Thread(target=rebuild_and_restart, args=("startup",), daemon=True).start()
        threading.Thread(target=watcher_loop, daemon=True).start()
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print("\nStopping simulator...")
    finally:
        with sim_lock:
            stop_sim_locked()


if __name__ == "__main__":
    main()
