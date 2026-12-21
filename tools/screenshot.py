"""
Screen capture of the RC over the serial port (development build only).

The board must run the development build (pio run -e esp32-s3-dev -t upload).
Close the serial monitor first (the port can be opened only once). Then:

  - click PlatformIO sidebar > PROJECT TASKS > esp32-s3-dev > Custom > Screen capture
    (scripts/dev_targets.py), or
  - double-click tools/screenshot.cmd in Explorer, or
  - run it with PlatformIO's Python, which has pyserial:
    & "$env:USERPROFILE\\.platformio\\penv\\Scripts\\python.exe" tools\\screenshot.py
    ... tools\\screenshot.py --port COM7 --out shot.png --no-open --baud 115200

Default: COM7, data at 921600 baud (~1 s; falls back to 115200 if that fails),
saved as screenshots/rc_YYYYMMDD_HHMMSS.png in the project and opened.
The board is not reset (DTR/RTS stay off). Wire format: src/dev/screen_shot.h.

If the RC status screen (tools/rc_status.py) has the port open, this asks it
to take the picture instead (request file in screenshots/), so this file,
the .cmd and the sidebar button also work while the status screen runs.
"""
import argparse
import array
import base64
import datetime
import json
import os
import struct
import sys
import time
import zlib

import serial

PROJECT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CONSOLE_BAUD = 115200
# hand-over to a running rc_status.py (screenshots/ is not in git)
REQUEST = os.path.join(PROJECT, "screenshots", ".shot_request")
RESULT = os.path.join(PROJECT, "screenshots", ".shot_result")


class PortBusy(RuntimeError):
    """The port cannot be opened: trying again right away will not help."""


def receive(port, baud, answer_s=2.0):
    """Send "shot", return (w, h, packed bytes) or raise RuntimeError."""
    s = serial.Serial()
    s.port, s.baudrate, s.timeout = port, CONSOLE_BAUD, 0.02
    s.dtr = False  # DTR/RTS would reset the board
    s.rts = False
    try:
        s.open()
    except serial.SerialException as e:
        if "PermissionError" in str(e) or "denied" in str(e).lower():
            raise PortBusy(f"{port} is in use: close the serial monitor (or other upload) and try again")
        raise PortBusy(f"cannot open {port}: is the board connected? ({e})")
    try:
        s.reset_input_buffer()
        # The leading Enter clears anything half-typed in the board's console line.
        cmd = "shot" if baud == CONSOLE_BAUD else f"shot {baud}"
        s.write(f"\r\n{cmd}\r\n".encode())
        head, parts, done, pending = None, {}, False, b""
        deadline = time.time() + answer_s
        while not done and time.time() < deadline:
            pending += s.read(s.in_waiting or 1)
            *lines, pending = pending.split(b"\n")
            for raw in lines:
                line = raw.decode("ascii", "replace").strip()
                if line.startswith("@BAUD "):
                    s.baudrate = int(line.split()[1])  # board switches 100 ms after this line
                    pending = b""
                    deadline = time.time() + answer_s
                elif line.startswith("@SHOT "):
                    w, h, size, crc, count = line.split()[1:6]
                    head = (int(w), int(h), int(size), int(crc, 16), int(count))
                    parts.clear()
                    deadline = time.time() + head[2] * 14 / s.baudrate * 1.5 + 3
                elif line.startswith("@SEND"):
                    done = head is not None
                elif line.startswith("@S") and head and len(line) > 7 and line[6] == " ":
                    parts[int(line[2:6], 16)] = line[7:]
    finally:
        s.close()
    if head is None:
        raise RuntimeError("no answer: development build on the board?")
    w, h, size, crc, count = head
    missing = [i for i in range(count) if i not in parts]
    if not done or missing:
        raise RuntimeError(f"incomplete: {len(missing)} of {count} lines missing")
    try:
        data = b"".join(base64.b64decode(parts[i]) for i in range(count))
    except ValueError:
        raise RuntimeError("damaged line (base64)")
    if len(data) != size or zlib.crc32(data) != crc:
        raise RuntimeError("damaged data (size / CRC)")
    return w, h, data


def unpack(data, n):
    out = bytearray()
    i = 0
    while i < len(data):
        h = data[i]
        i += 1
        if h & 0x80:
            count = ((h & 0x7F) << 8 | data[i]) + 1
            out += data[i + 1:i + 3] * count
            i += 3
        else:
            count = h + 1
            out += data[i:i + count * 2]
            i += count * 2
    if len(out) != n * 2:
        raise RuntimeError(f"unpacked {len(out) // 2} pixels, expected {n}")
    return out


def write_png(path, w, h, rgb565):
    r5 = [(v * 527 + 23) >> 6 for v in range(32)]
    g6 = [(v * 259 + 33) >> 6 for v in range(64)]
    px = array.array("H")
    px.frombytes(bytes(rgb565))
    if sys.byteorder != "little":
        px.byteswap()
    rgb = bytearray(w * h * 3)
    rgb[0::3] = bytes(r5[v >> 11] for v in px)
    rgb[1::3] = bytes(g6[(v >> 5) & 63] for v in px)
    rgb[2::3] = bytes(r5[v & 31] for v in px)
    raw = b"".join(b"\x00" + bytes(rgb[y * w * 3:(y + 1) * w * 3]) for y in range(h))

    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))

    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        f.write(chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)))
        f.write(chunk(b"IDAT", zlib.compress(raw, 6)))
        f.write(chunk(b"IEND", b""))


def capture(port, baud=921600, out=None, log=print):
    """Take a picture and write the PNG: returns (path, seconds).
    Raises PortBusy (port not free) or RuntimeError (no / bad answer)."""
    out = os.path.abspath(out or os.path.join(
        PROJECT, "screenshots", datetime.datetime.now().strftime("rc_%Y%m%d_%H%M%S.png")))
    t0 = time.time()
    # Fast twice, then the plain console speed (always works if the board answers at all).
    speeds = [baud, baud, CONSOLE_BAUD] if baud != CONSOLE_BAUD else [CONSOLE_BAUD] * 2
    for i, sp in enumerate(speeds):
        try:
            log(f"capturing from {port} at {sp} baud ...")
            w, h, data = receive(port, sp)
            break
        except PortBusy:
            raise
        except (RuntimeError, serial.SerialException) as e:
            log(f"  failed: {e}")
            if i == len(speeds) - 1:
                raise RuntimeError(str(e))
            time.sleep(0.3)  # let a transfer the PC gave up on finish on the board
    t1 = time.time()
    os.makedirs(os.path.dirname(out), exist_ok=True)
    write_png(out, w, h, unpack(data, w * h))
    log(f"saved {out} ({w}x{h}) in {time.time() - t0:.1f} s "
        f"(serial {t1 - t0:.1f} s, png {time.time() - t1:.1f} s)")
    return out, time.time() - t0


def ask_status_screen(out, open_png, pickup_s=3.0, done_s=40.0):
    """Port busy: let a running rc_status.py take the picture.
    Returns its answer ("OK ..." / "ERR ..."), or None if nothing picked the request up."""
    os.makedirs(os.path.dirname(REQUEST), exist_ok=True)
    try:
        os.remove(RESULT)  # an old answer nobody read
    except OSError:
        pass
    with open(REQUEST + ".tmp", "w", encoding="utf-8") as f:
        json.dump({"out": out, "open": open_png}, f)
    os.replace(REQUEST + ".tmp", REQUEST)
    t = time.time()
    while os.path.exists(REQUEST):
        if time.time() - t > pickup_s:
            try:
                os.remove(REQUEST)
            except OSError:
                pass
            return None
        time.sleep(0.1)
    t = time.time()
    while time.time() - t < done_s:
        try:
            with open(RESULT, encoding="utf-8") as f:
                answer = f.read().strip()
            os.remove(RESULT)
            return answer
        except OSError:
            time.sleep(0.1)
    return "ERR the RC status screen did not answer"


def main():
    ap = argparse.ArgumentParser(description="RC screen capture (development build)")
    ap.add_argument("--port", default="COM7")
    ap.add_argument("--baud", type=int, default=921600, help="data speed (115200 = no switch)")
    ap.add_argument("--out", help="PNG path (default screenshots/rc_<time>.png)")
    ap.add_argument("--no-open", action="store_true", help="do not open the PNG afterwards")
    a = ap.parse_args()
    out = os.path.abspath(a.out) if a.out else None
    try:
        path, _ = capture(a.port, a.baud, out, log=lambda m: print(m, flush=True))
    except PortBusy as e:
        print(f"{a.port} is busy: asking the RC status screen ...", flush=True)
        answer = ask_status_screen(out, not a.no_open)
        if answer is None:
            print(f"  FAILED: {e}")
            return 1
        print(answer)
        return 0 if answer.startswith("OK") else 1
    except RuntimeError as e:
        print(f"  FAILED: {e}")
        return 1
    if not a.no_open and hasattr(os, "startfile"):
        os.startfile(path)  # default image viewer
    return 0


if __name__ == "__main__":
    sys.exit(main())
