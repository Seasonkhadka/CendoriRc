"""
Automated virtual button driver & screenshot tester for a real CendoriRC board
running the development build (`pio run -e esp32-s3-dev -t upload`).

Lets you (or an AI agent) operate the physical device over UART0 without
manually pressing buttons, and capture real LCD screenshots at any step.

Examples (run with PlatformIO's Python which includes pyserial):
  $py = "$env:USERPROFILE\\.platformio\\penv\\Scripts\\python.exe"

  # Tap a single button:
  & $py tools\\rc_key.py set

  # Open Settings -> move down to AC Settings -> capture screenshot -> exit:
  & $py tools\\rc_key.py set down shot:ac_settings.png back

  # Long-press OK for 2.2s (toggle Samsung AC power) and capture:
  & $py tools\\rc_key.py hold:ok:2200 wait:500 shot:ac_power.png

  # Combo press (Up+Down 3.1s = heater toggle, Set+Up 300ms = fan 0):
  & $py tools\\rc_key.py combo:up+down:3100 wait:400 shot:heater.png

  # Walk all 4 dashboards and capture each one:
  & $py tools\\rc_key.py shot:d1.png right shot:d2.png right shot:d3.png right shot:d4.png

  # Mix raw serial commands (bl, aim, etc.):
  & $py tools\\rc_key.py "raw:bl 50" wait:300 shot:dim.png "raw:bl reset"

Actions:
  power | set | left | up | down | right | ok | back     Short tap
  hold:<btn>:<ms>                                        Long press (40..10000 ms)
  combo:<btn1>+<btn2>[:<ms>]                             Simultaneous press (default 3100 ms)
  wait:<ms>                                              Pause while printing board logs
  shot[:<path>]                                          Capture 800x480 PNG (default screenshots/)
  raw:<serial command>                                   Send raw console line (e.g. "raw:bl 40")
"""
import argparse
import datetime
import os
import sys
import time

import serial

TOOLS_DIR = os.path.dirname(os.path.abspath(__file__))
PROJECT = os.path.dirname(TOOLS_DIR)
sys.path.insert(0, TOOLS_DIR)
import screenshot  # noqa: E402

VALID_BTNS = {
    "power": "power", "pwr": "power",
    "set": "set", "setting": "set",
    "left": "left", "l": "left",
    "up": "up", "u": "up",
    "down": "down", "d": "down",
    "right": "right", "r": "right",
    "ok": "ok", "enter": "ok",
    "back": "back", "esc": "back",
}


def open_serial(port):
    s = serial.Serial()
    s.port = port
    s.baudrate = screenshot.CONSOLE_BAUD
    s.timeout = 0.05
    s.dtr = False
    s.rts = False
    try:
        s.open()
    except serial.SerialException as e:
        if "PermissionError" in str(e) or "denied" in str(e).lower():
            raise RuntimeError(f"{port} is in use: close the serial monitor (e.g. rc_status.py) first")
        raise RuntimeError(f"cannot open {port}: {e}")
    return s


def drain_logs(s, duration_s, show_log):
    deadline = time.time() + duration_s
    buf = b""
    while time.time() < deadline:
        chunk = s.read(s.in_waiting or 1)
        if chunk:
            buf += chunk
            while b"\n" in buf:
                line, buf = buf.split(b"\n", 1)
                if show_log:
                    text = line.decode("utf-8", errors="replace").rstrip("\r")
                    if text:
                        print(f"  | {text}", flush=True)
    if show_log and buf.strip():
        print(f"  | {buf.decode('utf-8', errors='replace').rstrip()}", flush=True)


def send_line(s, cmd):
    s.write(f"\r\n{cmd}\r\n".encode("utf-8"))
    s.flush()


def capture_png(port, baud, out_arg):
    if out_arg:
        out = out_arg if os.path.isabs(out_arg) else os.path.join(PROJECT, "screenshots", out_arg)
    else:
        out = os.path.join(
            PROJECT, "screenshots", datetime.datetime.now().strftime("rc_%Y%m%d_%H%M%S.png")
        )
    out = os.path.abspath(out)
    speeds = [baud, baud, screenshot.CONSOLE_BAUD] if baud != screenshot.CONSOLE_BAUD else [screenshot.CONSOLE_BAUD] * 2
    last_err = None
    for i, sp in enumerate(speeds):
        try:
            w, h, data = screenshot.receive(port, sp)
            os.makedirs(os.path.dirname(out), exist_ok=True)
            screenshot.write_png(out, w, h, screenshot.unpack(data, w * h))
            print(f"[shot] saved {out} ({w}x{h})", flush=True)
            return out
        except screenshot.PortBusy as e:
            raise RuntimeError(str(e))
        except (RuntimeError, serial.SerialException) as e:
            last_err = e
            if i < len(speeds) - 1:
                time.sleep(0.3)
    raise RuntimeError(f"screenshot failed: {last_err}")


def parse_action(token):
    low = token.strip().lower()
    if low in VALID_BTNS:
        return ("tap", VALID_BTNS[low])
    if low.startswith("hold:"):
        parts = low.split(":")
        if len(parts) != 3 or parts[1] not in VALID_BTNS:
            raise ValueError(f"invalid hold syntax: {token} (use hold:<btn>:<ms>)")
        return ("hold", VALID_BTNS[parts[1]], int(parts[2]))
    if low.startswith("combo:"):
        parts = low.split(":")
        if len(parts) not in (2, 3) or "+" not in parts[1]:
            raise ValueError(f"invalid combo syntax: {token} (use combo:<b1>+<b2>[:<ms>])")
        b1, b2 = parts[1].split("+", 1)
        if b1 not in VALID_BTNS or b2 not in VALID_BTNS:
            raise ValueError(f"unknown button in combo: {token}")
        ms = int(parts[2]) if len(parts) == 3 else 3100
        return ("combo", VALID_BTNS[b1], VALID_BTNS[b2], ms)
    if low.startswith("wait:"):
        return ("wait", int(low.split(":", 1)[1]))
    if low == "shot":
        return ("shot", "")
    if low.startswith("shot:"):
        return ("shot", token.strip().split(":", 1)[1])
    if low.startswith("raw:"):
        return ("raw", token.strip().split(":", 1)[1])
    raise ValueError(
        f"unknown action '{token}'. Use power|set|left|up|down|right|ok|back, "
        f"hold:<btn>:<ms>, combo:<b1>+<b2>[:<ms>], wait:<ms>, shot[:<file>], raw:<cmd>"
    )


def main():
    ap = argparse.ArgumentParser(description="Drive a real CendoriRC board over serial (dev build)")
    ap.add_argument("actions", nargs="+", help="Sequence of button/wait/shot/raw actions")
    ap.add_argument("--port", default="COM7", help="Serial port (default COM7)")
    ap.add_argument("--delay", type=int, default=400, help="Default wait after each tap in ms (default 400)")
    ap.add_argument("--baud", type=int, default=921600, help="Screenshot data baud (default 921600)")
    ap.add_argument("--quiet", action="store_true", help="Do not echo live board serial logs")
    args = ap.parse_args()

    parsed = [parse_action(t) for t in args.actions]
    show_log = not args.quiet

    s = open_serial(args.port)
    try:
        for act in parsed:
            kind = act[0]
            if kind == "tap":
                btn = act[1]
                print(f"[key] tap {btn}", flush=True)
                send_line(s, f"key {btn}")
                drain_logs(s, max(args.delay, 150) / 1000.0, show_log)
            elif kind == "hold":
                _, btn, ms = act
                print(f"[key] hold {btn} {ms}ms", flush=True)
                send_line(s, f"key hold {btn} {ms}")
                drain_logs(s, (ms + max(args.delay, 250)) / 1000.0, show_log)
            elif kind == "combo":
                _, b1, b2, ms = act
                print(f"[key] combo {b1}+{b2} {ms}ms", flush=True)
                send_line(s, f"key combo {b1} {b2} {ms}")
                drain_logs(s, (ms + max(args.delay, 250)) / 1000.0, show_log)
            elif kind == "wait":
                ms = act[1]
                print(f"[wait] {ms}ms", flush=True)
                drain_logs(s, ms / 1000.0, show_log)
            elif kind == "raw":
                cmd = act[1]
                print(f"[raw] {cmd}", flush=True)
                send_line(s, cmd)
                drain_logs(s, max(args.delay, 250) / 1000.0, show_log)
            elif kind == "shot":
                out_name = act[1]
                s.close()
                try:
                    capture_png(args.port, args.baud, out_name)
                finally:
                    s = open_serial(args.port)
    finally:
        if s and s.is_open:
            s.close()
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Exception as e:
        print(f"ERROR: {e}", file=sys.stderr)
        sys.exit(1)
