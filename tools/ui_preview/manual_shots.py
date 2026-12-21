"""Pictures for the manual box of the UI preview (watch.py, "설명서").

Runs one simulator build, presses the keys of each manual entry and saves the
screen as it then looks (800x480 PNG). The pictures are taken from the build
itself, so they follow the UI when it changes: watch.py calls make() for every
build it shows (work copy: after each build; user's copy: once per deployed
version).

By hand:
    python tools/ui_preview/manual_shots.py [ui_sim.exe] [out_dir]

The simulator keeps nothing on disk, so this run changes nothing in a preview
that is open at the same time.
"""
import glob
import json
import os
import subprocess
import sys
import time

from PIL import Image

BASE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(BASE, "..", ".."))
W, H = 800, 480
FRAME_BYTES = W * H * 2


class Sim:
    def __init__(self, exe):
        self.p = subprocess.Popen([exe], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  stderr=subprocess.DEVNULL, cwd=ROOT)
        self.meta = {}
        self.fb = b""
        self.cmd("INIT")

    def cmd(self, line):
        self.p.stdin.write((line + "\n").encode())
        self.p.stdin.flush()
        for _ in range(200):
            raw = self.p.stdout.readline()
            if not raw:
                raise RuntimeError("simulator exited")
            text = raw.decode("utf-8", "replace").strip()
            if text.startswith("FRAME "):
                self.meta = json.loads(text[6:])
                buf = bytearray()
                while len(buf) < FRAME_BYTES:
                    chunk = self.p.stdout.read(FRAME_BYTES - len(buf))
                    if not chunk:
                        raise RuntimeError("simulator exited mid-frame")
                    buf += chunk
                self.fb = bytes(buf)
                return self.meta
        raise RuntimeError("no FRAME from simulator")

    def tap(self, *keys, gap=0.12):
        for k in keys:
            self.cmd("TAP " + k)
            time.sleep(gap)

    def wait(self, seconds):
        end = time.time() + seconds
        while time.time() < end:  # LVGL timers (slides, toasts) keep running
            time.sleep(0.08)
            self.cmd("TICK")

    def hold(self, keys, seconds):
        """Keys pressed together (in this order) and held."""
        for k in keys:
            self.cmd("DOWN " + k)
        self.wait(seconds)
        for k in keys:
            self.cmd("UP " + k)
        self.cmd("TICK")

    def home(self, dash, ac_link):
        """One of the main screens with nothing picked."""
        self.cmd("AC_LINK " + ("1" if ac_link else "0"))
        self.cmd(f"DASH {dash}")
        self.tap("Back")
        self.wait(0.5)

    def image(self):
        self.wait(0.6)  # let a slide or a redraw finish
        return Image.frombytes("RGB", (W, H), self.fb, "raw", "BGR;16")

    def close(self):
        try:
            self.p.stdin.write(b"QUIT\n")
            self.p.stdin.flush()
            self.p.wait(timeout=3)
        except Exception:
            self.p.kill()


def changed_box(a, b, pad=10, first_px=None, least=64):
    """Box (left, top, right, bottom, each 0..1 of the screen) around what differs
    between two pictures, or None. The manual draws a ring there.
    first_px: only the first N pixels from the left edge of the change (a new
    icon in a row pushes the rest of the row along; the icon is the first part).
    least: a small box is widened to this many pixels so the ring can be seen."""
    from PIL import ImageChops
    diff = ImageChops.difference(a, b)
    box = diff.getbbox()
    if not box:
        return None
    if first_px:
        x0 = box[0]
        sub = diff.crop((x0, 0, min(W, x0 + first_px), H)).getbbox()
        box = (x0 + sub[0], sub[1], x0 + sub[2], sub[3])
    l, t, r, btm = box[0] - pad, box[1] - pad, box[2] + pad, box[3] + pad
    if r - l < least:
        l, r = (l + r - least) // 2, (l + r + least) // 2
    if btm - t < least:
        t, btm = (t + btm - least) // 2, (t + btm + least) // 2
    l, t, r, btm = max(0, l), max(0, t), min(W, r), min(H, btm)
    return [round(l / W, 4), round(t / H, 4), round(r / W, 4), round(btm / H, 4)]


# ---- one function per picture: returns (image, ring box or None) -------------
# Every picture starts from a new simulator, so nothing has to be put back.

def shot_pick(s):
    """Main screen 1: ▲ puts the frame on 모드, ▶ changes it (not sent yet)."""
    s.home(0, False)
    before = s.image()
    s.tap("Up", "Right")
    img = s.image()
    return img, changed_box(before, img)


def shot_dash(n, ac_link=False):
    def f(s):
        s.home(n, ac_link)
        return s.image(), None
    return f


def shot_ac_card(s):
    """에어컨 + 환기 screen: ▲ puts the frame on the air conditioner card."""
    s.home(3, True)
    before = s.image()
    s.tap("Up")
    img = s.image()
    return img, changed_box(before, img)


def shot_lock(s):
    """◀ + ▶ held 3 s: lock."""
    s.home(0, False)
    before = s.image()
    s.hold(["Left", "Right"], 3.3)
    img = s.image()
    return img, changed_box(before, img)


def shot_heater(s):
    """▲ + ▼ held 3 s: heater use on."""
    s.home(0, False)
    before = s.image()
    s.hold(["Up", "Down"], 3.3)
    s.tap("Back")  # ▲ / ▼ also moved the frame: take it away
    img = s.image()
    return img, changed_box(before, img, first_px=40)


def shot_fan0(s):
    """설정 + ▲ together: fan 0."""
    s.home(0, False)
    before = s.image()
    s.hold(["Setting", "Up"], 0.4)
    img = s.image()
    return img, changed_box(before, img)


def shot_pin(s):
    """설정 > 기기 설정 > OK: the 4-digit PIN boxes."""
    s.cmd("JUMP set_eng")
    s.tap("Ok")
    return s.image(), None


def shot_eng(s):
    """...and OK again with the default PIN: inside 기기 설정."""
    s.cmd("JUMP set_eng")
    s.tap("Ok", "Ok")
    return s.image(), None


SHOTS = [
    ("pick", shot_pick),
    ("dash1", shot_dash(0)),
    ("dash2", shot_dash(1)),
    ("dash3", shot_dash(2)),
    ("dash4", shot_dash(3)),
    ("ac_card", shot_ac_card),
    ("lock", shot_lock),
    ("heater", shot_heater),
    ("fan0", shot_fan0),
    ("pin", shot_pin),
    ("eng", shot_eng),
    ("ac_on", shot_dash(0, True)),
]


def make(exe, out_dir):
    """Take all pictures. Returns {name: ring box or None}; also written to
    out_dir/shots.json (its presence means the folder is complete)."""
    exe = os.path.abspath(exe)  # the simulator is started from the project folder
    os.makedirs(out_dir, exist_ok=True)
    done = os.path.join(out_dir, "shots.json")
    if os.path.isfile(done):
        os.remove(done)
    rings = {}
    for name, fn in SHOTS:  # a fresh simulator per picture: no state carried over
        s = Sim(exe)
        try:
            img, box = fn(s)
        finally:
            s.close()
        img.save(os.path.join(out_dir, name + ".png"))
        rings[name] = box
    with open(done, "w", encoding="utf-8") as f:
        json.dump(rings, f)
    return rings


def newest_exe():
    exes = glob.glob(os.path.join(BASE, "build", "ui_sim_*.exe"))
    return max(exes, key=os.path.getmtime) if exes else None


if __name__ == "__main__":
    exe = sys.argv[1] if len(sys.argv) > 1 else newest_exe()
    out = sys.argv[2] if len(sys.argv) > 2 else os.path.join(BASE, "out", "manual")
    if not exe or not os.path.isfile(exe):
        raise SystemExit("no simulator build found")
    t0 = time.time()
    for k, v in make(exe, out).items():
        print(f"{k:10s} ring {v}")
    print(f"{len(SHOTS)} pictures in {time.time() - t0:.1f} s -> {out}")
