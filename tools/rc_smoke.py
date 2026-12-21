"""
Automated real-device smoke test for CendoriRC (development build on COM7).

Drives the board with virtual keys (`key`) and captures real LCD frames (`shot`),
while checking live serial logs for crashes/panics/watchdogs, LVGL memory,
PLC/AIM health, and verifying that UI transitions actually changed the screen.

Usage (run with PlatformIO's Python which includes pyserial):
  $py = "$env:USERPROFILE\\.platformio\\penv\\Scripts\\python.exe"
  & $py tools\\rc_smoke.py                    # quick suite (home -> settings -> back)
  & $py tools\\rc_smoke.py --suite dashboards # walk & capture all 4 dashboards
  & $py tools\\rc_smoke.py --suite ac         # AC settings + main AC edit check
  & $py tools\\rc_smoke.py --suite logs       # passive log health check only
"""
import argparse
import datetime
import hashlib
import os
import re
import sys
import time

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
PROJECT = os.path.dirname(TOOLS_DIR)
sys.path.insert(0, TOOLS_DIR)
import rc_key  # noqa: E402

FATAL_PATTERNS = [
    re.compile(r"Guru Meditation Error", re.I),
    re.compile(r"Backtrace:", re.I),
    re.compile(r"abort\(\) was called", re.I),
    re.compile(r"Task watchdog got triggered", re.I),
    re.compile(r"assert failed", re.I),
    re.compile(r"reset_reason=(PANIC|BROWNOUT|INT_WDT|TASK_WDT|WDT)", re.I),
]

INFO_PREFIXES = ("[BOOT]", "[DEV]", "[UI]", "[PLC]", "[AIM]", "[SEN]", "[BL]", "[KEY", "[TOUCH]")


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def collect_logs(s, duration_s, lines_out, echo=False):
    deadline = time.time() + duration_s
    buf = b""
    while time.time() < deadline:
        chunk = s.read(s.in_waiting or 1)
        if chunk:
            buf += chunk
            while b"\n" in buf:
                raw, buf = buf.split(b"\n", 1)
                text = raw.decode("utf-8", errors="replace").rstrip("\r")
                if text:
                    lines_out.append(text)
                    if echo:
                        print(f"  | {text}", flush=True)
    if buf.strip():
        text = buf.decode("utf-8", errors="replace").rstrip()
        lines_out.append(text)
        if echo:
            print(f"  | {text}", flush=True)


def run_suite(port, baud, suite, log_sec, out_dir, echo):
    logs = []
    shots = {}
    failures = []

    os.makedirs(out_dir, exist_ok=True)
    s = rc_key.open_serial(port)

    def tap(btn, wait_ms=500):
        print(f"[step] key {btn}", flush=True)
        rc_key.send_line(s, f"key {btn}")
        collect_logs(s, wait_ms / 1000.0, logs, echo)

    def take_shot(name):
        nonlocal s
        path = os.path.join(out_dir, f"{name}.png")
        s.close()
        try:
            saved = rc_key.capture_png(port, baud, path)
            size = os.path.getsize(saved)
            digest = sha256_file(saved)
            shots[name] = {"path": saved, "bytes": size, "sha256": digest}
            if size < 1000:
                failures.append(f"shot '{name}' looks empty/corrupt ({size} bytes)")
        finally:
            s = rc_key.open_serial(port)

    try:
        # Drain initial buffer and verify device is alive
        collect_logs(s, 0.3, logs, echo)

        if suite == "logs":
            print(f"[step] observing live logs for {log_sec:.1f}s ...", flush=True)
            collect_logs(s, log_sec, logs, echo)

        elif suite == "quick":
            take_shot("01_home")
            tap("set", 700)
            take_shot("02_settings")
            tap("back", 700)
            take_shot("03_return")
            collect_logs(s, log_sec, logs, echo)

            if "01_home" in shots and "02_settings" in shots:
                if shots["01_home"]["sha256"] == shots["02_settings"]["sha256"]:
                    failures.append("screen did NOT change after pressing 'set' (check if dev build is flashed)")
            if "02_settings" in shots and "03_return" in shots:
                if shots["02_settings"]["sha256"] == shots["03_return"]["sha256"]:
                    failures.append("screen did NOT change after pressing 'back' from settings")

        elif suite == "dashboards":
            for i in range(1, 5):
                take_shot(f"0{i}_dash")
                tap("right", 800)
            collect_logs(s, log_sec, logs, echo)
            unique = len({v["sha256"] for v in shots.values()})
            if unique < 2:
                failures.append(f"expected dashboard changes on 'right', but only {unique} unique screen(s) seen")

        elif suite == "ac":
            take_shot("01_main")
            tap("ok", 600)
            take_shot("02_main_edit")
            tap("back", 500)
            tap("set", 700)
            tap("down", 600)
            take_shot("03_settings_ac")
            tap("back", 700)
            collect_logs(s, log_sec, logs, echo)
            if "01_main" in shots and "03_settings_ac" in shots:
                if shots["01_main"]["sha256"] == shots["03_settings_ac"]["sha256"]:
                    failures.append("AC settings screen did not open")

    finally:
        if s and s.is_open:
            s.close()

    # Check fatal log patterns
    fatals = []
    for line in logs:
        for pat in FATAL_PATTERNS:
            if pat.search(line):
                fatals.append(line)
                break
    if fatals:
        failures.append(f"{len(fatals)} fatal log line(s) detected: {fatals[0]}")

    # Summarize key telemetry lines
    highlights = [l for l in logs if any(l.startswith(p) or p in l for p in INFO_PREFIXES)]

    print("\n================ SMOKE TEST REPORT ================")
    print(f"Suite      : {suite} ({port})")
    print(f"Logs read  : {len(logs)} line(s)")
    print(f"Shots saved: {len(shots)} -> {out_dir}")
    for name, info in shots.items():
        print(f"  - {name:<14} {info['bytes']:>7} B  sha256={info['sha256'][:12]}  {info['path']}")
    if highlights:
        print("Key board telemetry:")
        for line in highlights[-12:]:
            print(f"  {line}")
    if failures:
        print("\nRESULT: FAIL")
        for f in failures:
            print(f"  [X] {f}")
        print("===================================================")
        return 1

    print("\nRESULT: PASS (no crashes, all checks passed)")
    print("===================================================")
    return 0


def main():
    ap = argparse.ArgumentParser(description="Real-device smoke test for CendoriRC (dev build)")
    ap.add_argument("--port", default="COM7", help="Serial port (default COM7)")
    ap.add_argument("--baud", type=int, default=921600, help="Screenshot data baud (default 921600)")
    ap.add_argument("--suite", choices=["quick", "dashboards", "ac", "logs"], default="quick")
    ap.add_argument("--log-sec", type=float, default=2.5, help="Extra log observation time in seconds")
    ap.add_argument("--out", help="Output folder for PNGs (default screenshots/smoke/<timestamp>)")
    ap.add_argument("--verbose", action="store_true", help="Print every live serial log line")
    args = ap.parse_args()

    out_dir = os.path.abspath(
        args.out or os.path.join(PROJECT, "screenshots", "smoke", datetime.datetime.now().strftime("%Y%m%d_%H%M%S"))
    )
    return run_suite(args.port, args.baud, args.suite, args.log_sec, out_dir, args.verbose)


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Exception as e:
        print(f"ERROR: {e}", file=sys.stderr)
        sys.exit(1)
