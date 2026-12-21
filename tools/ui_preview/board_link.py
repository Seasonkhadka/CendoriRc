"""Real-board key presses for the UI preview's "실제 보드" tab (watch.py, /api/board).

Sends the development build's serial "key" command (src/rc/AiLog.cpp, RC_DEV_TOOLS)
to a CendoriRC board on USB, so its 8 touch keys can be pressed from the PC.
The product build has no "key" command: it does not answer (state "silent").

The port is opened for one command and closed again, so the serial monitor,
tools/screenshot.py and uploads can use it between presses (while one of them
holds the port, a press here answers "busy"). DTR / RTS stay low: opening the
port does not reset the board.

Press and hold: set_held() tells the board to hold the keys for HOLD_MS. The page
sends the same list again every ~0.4 s while a key is down and an empty list on
release, so the board follows the PC key as it is held. If the release is lost
(page closed, port taken), the press ends by itself after HOLD_MS: shorter than
the 2 s long press, so a lost release cannot turn a tap into a long press.

The board's screen: frame() asks for one picture with the development build's
"shot N z" command (lines: src/dev/screen_shot.h, packing: src/dev/shot_lz.h).
No key can be sent while a picture travels, and the board cannot be told to stop
one, so the page takes pictures only between keys. The tab has one screen.
"화면 불러오기" is off until turned on; while on, a picture is taken when it is
turned on and 1.3 s after each web key. There is no timed loop. "화면 스크린샷"
takes one picture of the board now, whether load is on or off. "다시 확인"
checks the USB link only (see the page script in watch.py).
Measured on the board 2026-12-18 (10 pictures each, all good):
  dark dashboard          27 KB packed   0.58 s
  light settings screen   99 KB packed   1.09 s   (the board packs for 0.15 - 0.21 s of that)
A board with firmware from before "z" answers with the plain packing, which is
read too: dashboard 68 KB, 0.9 s; settings screen 590 KB (its dithered background
has no runs), 5.6 s and more, about one picture in four damaged.

Only this file knows how a key or a picture travels. Another way (Wi-Fi) would
replace _send() and frame().
"""
import base64
import os
import re
import threading
import time
import zlib

PORT = os.environ.get("RC_BOARD_PORT", "COM7")  # platformio.ini upload_port / monitor_port
BAUD = 115200  # UART0 console (tools/screenshot.py CONSOLE_BAUD)
# "shot N" data speed: the fastest the firmware takes (screen_shot.cpp kFastMax) and the
# FTDI of COM7 makes exactly. With "z", 10 pictures each: 3000000 -> dashboard 0.58 s,
# settings 1.09 s; 2000000 -> 0.64 s, 1.32 s; none damaged at either speed.
FRAME_BAUD = 3000000
FRAME_BYTES = 800 * 480 * 2  # RGB565
FRAME_MAX_S = 30.0  # longest wait for one picture (slowest seen: 15 s, plain packing)
FRAME_BIG = 200000  # packed bytes: above this a picture takes seconds, so no second try at once
HOLD_MS = 1200  # see "Press and hold" above; the page's resend period must stay well under this
RELEASE_MS = 40  # the firmware's shortest hold: "hold for 40 ms" = let go now
ANSWER_S = 0.4  # the board answers "[KEY-SIM] ..." within a few ms

# page key name -> name in the board's "key" command
KEYS = {"Power": "power", "Setting": "set", "Left": "left", "Up": "up",
        "Down": "down", "Right": "right", "Ok": "ok", "Back": "back"}

_lock = threading.Lock()
_held = []  # keys the board was last told to hold


def _result(state, msg):
    return {"ok": state == "ok", "state": state, "msg": msg, "port": PORT}


def _send(cmd, expect):
    """One console line to the board; "ok" only when the board answers with `expect`."""
    try:
        import serial
    except ImportError:
        return _result("nolib", "pyserial이 없습니다. (pip install pyserial)")
    s = serial.Serial()
    s.port, s.baudrate, s.timeout = PORT, BAUD, 0.02
    s.dtr = False  # DTR / RTS would reset the board
    s.rts = False
    try:
        s.open()
    except serial.SerialException as e:
        if "PermissionError" in str(e) or "denied" in str(e).lower():
            return _result("busy", f"{PORT} 포트를 다른 프로그램이 쓰고 있습니다. 시리얼 모니터를 닫아 주세요.")
        return _result("none", f"{PORT} 포트가 없습니다. 보드의 USB 연결을 확인해 주세요.")
    try:
        s.reset_input_buffer()
        s.write(f"\r\n{cmd}\r\n".encode("ascii"))  # the leading Enter clears a half-typed line
        s.flush()
        buf = b""
        deadline = time.time() + ANSWER_S
        while time.time() < deadline:
            buf += s.read(s.in_waiting or 1)
            if expect in buf:
                return _result("ok", f"개발 보드 ({PORT})")
    except serial.SerialException:
        return _result("none", f"{PORT} 포트가 끊겼습니다. 보드의 USB 연결을 확인해 주세요.")
    finally:
        s.close()
    return _result("silent", "보드가 답하지 않습니다. 개발용 펌웨어가 들어 있는지 확인해 주세요.")


def _command(keys, ms):
    if len(keys) == 1:
        return f"key hold {KEYS[keys[0]]} {ms}", b"[KEY-SIM] hold"
    return f"key combo {KEYS[keys[0]]} {KEYS[keys[1]]} {ms}", b"[KEY-SIM] combo"


def check():
    """Is a development-build board answering? Presses nothing ("key" alone prints its usage line)."""
    with _lock:
        return _send("key", b"[KEY-SIM] usage")


def set_held(names):
    """Make the board hold exactly these keys (page names, two at most); [] lets go."""
    global _held
    keys = []
    for n in names:
        if n in KEYS and n not in keys:
            keys.append(n)
    keys = keys[:2]  # the board's "key combo" takes two keys
    with _lock:
        if keys:
            res = _send(*_command(keys, HOLD_MS))
            _held = keys  # kept even on an error: the release below is still tried
        elif _held:
            res = _send(*_command(_held, RELEASE_MS))
            _held = []
        else:
            res = _result("ok", f"개발 보드 ({PORT})")
        res["held"] = list(_held)
        return res


_SHOT_HEAD = re.compile(rb"@SHOT (\d+) (\d+) (\d+) ([0-9A-Fa-f]{8}) (\d+)( z)?")
_SHOT_LINE = re.compile(rb"@S([0-9A-Fa-f]{4}) ([A-Za-z0-9+/=]+)")


def _unpack_lz(data):
    """Packed picture of "shot N z" (src/dev/shot_lz.h) -> RGB565 bytes, or None if it is not one whole screen."""
    out = bytearray()
    i = 0
    dist = 0  # of the last copy, in bytes
    try:
        while i < len(data):
            h = data[i]
            i += 1
            if h < 0x80:  # h + 1 pixels as they are
                n = (h + 1) * 2
                if i + n > len(data):
                    return None
                out += data[i:i + n]
                i += n
                continue
            same = not (h & 0x40)  # copy at the same distance as the copy before
            n = h & 0x3F
            if n == 0x3F:
                n = data[i] | data[i + 1] << 8
                i += 2
            else:
                n += 2 if same else 4
            if not same:
                dist = (data[i] | data[i + 1] << 8) * 2
                i += 2
            n *= 2
            if not n or not dist or dist > len(out) or len(out) + n > FRAME_BYTES:
                return None
            if dist >= n:
                at = len(out) - dist
                out += out[at:at + n]
            else:  # the copy reaches into itself: the last pixels again and again
                out += (bytes(out[-dist:]) * (n // dist + 1))[:n]
    except IndexError:
        return None
    return bytes(out) if len(out) == FRAME_BYTES else None


def _unpack(data):
    """Packed picture of plain "shot" (screen_shot.h) -> RGB565 bytes, or None if it is not one whole screen."""
    out = bytearray()
    i = 0
    try:
        while i < len(data):
            h = data[i]
            i += 1
            if h & 0x80:  # a run: count, then one pixel
                out += data[i + 1:i + 3] * (((h & 0x7F) << 8 | data[i]) + 1)
                i += 3
            else:  # h + 1 pixels as they are
                out += data[i:i + (h + 1) * 2]
                i += (h + 1) * 2
    except IndexError:
        return None
    return bytes(out) if len(out) == FRAME_BYTES else None


def _grab(serial):
    """One "shot FRAME_BAUD z". Returns (pixels or None, big): big = the picture was a slow one.

    A board whose firmware does not know "z" yet answers with the plain packing: read too.
    Reads until the board is done or the line has gone quiet, so the next command never
    meets a board that is still sending at the fast speed. Raises SerialException for the port."""
    s = serial.Serial()
    s.port, s.baudrate, s.timeout = PORT, BAUD, 0.02
    s.dtr = False  # DTR / RTS would reset the board
    s.rts = False
    s.open()
    head, parts, done, fast = None, {}, False, False
    try:
        s.reset_input_buffer()
        s.write(f"\r\nshot {FRAME_BAUD} z\r\n".encode("ascii"))
        buf = b""
        start = good = time.time()  # good: when the last line of the answer came
        while not done and time.time() < start + FRAME_MAX_S:
            # No answer to the command (1 s), or the picture stopped (1.5 s: before its first
            # line the board needs up to ~0.4 s for the check sum of a big picture). Only lines
            # of the picture count: the board's other log lines keep coming all the time.
            if time.time() - good > (1.5 if fast else 1.0):
                break
            chunk = s.read(s.in_waiting or 1)
            if not chunk:
                continue
            *lines, buf = (buf + chunk).split(b"\n")
            for ln in lines:
                if not fast:
                    m = re.search(rb"@BAUD (\d+)", ln)
                    if m:  # the board switches 100 ms after this line
                        s.baudrate = int(m.group(1))
                        fast, buf, good = True, b"", time.time()
                        break
                    continue
                if b"@SEND" in ln:
                    done = True
                    break
                mh = _SHOT_HEAD.search(ln) if head is None else None
                ml = _SHOT_LINE.search(ln)
                if mh:
                    head = (int(mh.group(3)), int(mh.group(4), 16), int(mh.group(5)), bool(mh.group(6)))
                elif ml and head:
                    parts[int(ml.group(1), 16)] = ml.group(2)
                if mh or ml:  # also with the first line missed: wait for the board to finish
                    good = time.time()
    finally:
        s.close()
    if head is None:
        return None, False
    size, crc, count, lz = head
    big = size > FRAME_BIG
    if not done or any(i not in parts for i in range(count)):
        return None, big
    try:
        data = b"".join(base64.b64decode(parts[i]) for i in range(count))
    except ValueError:
        return None, big
    if len(data) != size or zlib.crc32(data) != crc:
        return None, big
    return (_unpack_lz(data) if lz else _unpack(data)), big


def frame():
    """The board's screen now: (800x480 RGB565 little-endian bytes, result) or (None, result).

    State "badframe" = the picture did not arrive whole (the page keeps the old one and
    tries again later); "busy" / "none" = the port, as for a key."""
    try:
        import serial
    except ImportError:
        return None, _result("nolib", "pyserial이 없습니다. (pip install pyserial)")
    with _lock:
        for _ in range(2):  # a small picture that arrived damaged: once more
            try:
                px, big = _grab(serial)
            except serial.SerialException as e:
                if "PermissionError" in str(e) or "denied" in str(e).lower():
                    return None, _result("busy", f"{PORT} 포트를 다른 프로그램이 쓰고 있습니다. 시리얼 모니터를 닫아 주세요.")
                return None, _result("none", f"{PORT} 포트가 없습니다. 보드의 USB 연결을 확인해 주세요.")
            if px is not None:
                return px, _result("ok", f"개발 보드 ({PORT})")
            if big:
                break
            time.sleep(0.2)
        return None, _result("badframe", "보드 화면을 가져오지 못했습니다.")
