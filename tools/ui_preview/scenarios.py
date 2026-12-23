"""
Key-behaviour scenario tests on the UI simulator (no board needed).

Each scenario presses keys like a user and checks:
  - which control commands the UI sent to the ERV / AC (sim_main.cpp records
    them; every FRAME line carries the new ones in "cmds"), and when
  - the state afterwards (ERV mode / fan, timer, AC mode / fan / set temp, screen)

This catches behaviour a person cannot see on the screen, e.g. "a framed value
was sent without OK", "the power key switched a device with nothing framed".

Run by hand (uses the newest simulator build):
    python tools/ui_preview/scenarios.py
watch.py also runs it after every simulator build and shows failures.

Exit code 0 = all passed. Output: one line per scenario, details on failure.
ERV mode numbers: 0 전열, 1 바이패스, 2 청정, 3 자동, 4 AI. AC mode: 0 auto,
1 cool, 2 dry, 3 fan, 4 heat.
"""
import glob
import json
import os
import subprocess
import sys
import time

BASE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(BASE, "..", ".."))
FRAME_BYTES = 800 * 480 * 2


class Sim:
    def __init__(self, exe):
        self.p = subprocess.Popen([exe], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  stderr=subprocess.DEVNULL, cwd=ROOT)
        self.meta = {}
        self.cmds = []  # commands since the last take()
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
                self.cmds += self.meta.get("cmds", [])
                left = FRAME_BYTES
                while left:
                    chunk = self.p.stdout.read(left)
                    if not chunk:
                        raise RuntimeError("simulator exited mid-frame")
                    left -= len(chunk)
                return self.meta
        raise RuntimeError("no FRAME from simulator")

    def tap(self, *keys, gap=0.15):
        for k in keys:
            self.cmd("TAP " + k)
            time.sleep(gap)

    def hold(self, key, seconds):
        self.cmd("DOWN " + key)
        end = time.time() + seconds
        while time.time() < end:  # keep LVGL timers running while held
            time.sleep(0.1)
            self.cmd("TICK")
        self.cmd("UP " + key)

    def wait(self, seconds):
        end = time.time() + seconds
        while time.time() < end:
            time.sleep(0.1)
            self.cmd("TICK")

    def take(self):
        out, self.cmds = self.cmds, []
        return out

    def close(self):
        try:
            self.p.stdin.write(b"QUIT\n")
            self.p.stdin.flush()
            self.p.wait(timeout=3)
        except Exception:
            self.p.kill()


class Fail(Exception):
    pass


def expect_cmds(got, want, step):
    if got != want:
        raise Fail(f"{step}: sent {got}, expected {want}")


def expect(cond, msg):
    if not cond:
        raise Fail(msg)


def home_dash(s, dash, ac_link):
    s.cmd("AC_LINK " + ("1" if ac_link else "0"))
    s.cmd(f"DASH {dash}")
    s.tap("Back")
    s.take()


# ---- scenarios -------------------------------------------------------------

def sc_dash_a_frame_only(s):
    """Dashboard A: ▲ / ▼ only move the frame, nothing is sent."""
    home_dash(s, 0, False)
    s.tap("Up", "Down", "Up")
    expect_cmds(s.take(), [], "▲▼▲")
    s.tap("Back")


def sc_dash_a_mode_needs_ok(s):
    """Dashboard A: ◀▶ on the mode is not sent until OK; OK sends exactly one."""
    home_dash(s, 0, False)
    m0 = s.meta["erv_mode"]
    s.tap("Up", "Right")
    s.wait(2.0)
    expect_cmds(s.take(), [], "▲▶ + 2 s")
    expect(s.meta["erv_mode"] == m0, "mode changed without OK")
    s.tap("Ok")
    got = s.take()
    expect(len(got) == 1 and got[0].startswith("ERV mode "), f"OK sent {got}, expected one ERV mode")
    s.tap("Left", "Ok", "Back")  # back to the first mode
    s.take()


def sc_dash_a_back_cancels(s):
    """Dashboard A: ◀▶ then ↩ sends nothing and keeps the mode."""
    home_dash(s, 0, False)
    m0 = s.meta["erv_mode"]
    s.tap("Up", "Right", "Right", "Back")
    expect_cmds(s.take(), [], "▲▶▶↩")
    expect(s.meta["erv_mode"] == m0, "mode changed after ↩")


def sc_dash_a_batch_ok(s):
    """Dashboard A: mode + fan picked, one OK sends both."""
    home_dash(s, 0, False)
    f0 = s.meta["erv_fan"]
    s.tap("Up", "Right", "Down", "Right")
    expect_cmds(s.take(), [], "▲▶▼▶")
    s.tap("Ok")
    got = s.take()
    kinds = sorted(c.split()[1] for c in got)
    expect(kinds == ["fan", "mode"], f"OK sent {got}, expected one mode + one fan")
    s.tap("Up", "Left", "Down", "Left" if f0 < s.meta["erv_fan"] else "Right", "Ok", "Back")
    s.take()


def sc_dash_c_mode_needs_ok(s):
    """Dashboard C: same rule as A (◀▶ not sent until OK)."""
    home_dash(s, 2, False)
    s.tap("Up", "Right")
    s.wait(1.5)
    expect_cmds(s.take(), [], "C ▲▶ + 1.5 s")
    s.tap("Ok")
    got = s.take()
    expect(len(got) == 1 and got[0].startswith("ERV mode "), f"C OK sent {got}")
    s.tap("Left", "Ok", "Back")
    s.take()


def sc_split_ok_hold_no_frame(s):
    """AC split screen, nothing framed: OK held 2 s does not switch the AC."""
    home_dash(s, 3, True)
    on0 = s.meta["ac_on"]
    s.hold("Ok", 2.6)
    got = [c for c in s.take() if c.startswith("AC power")]
    expect(got == [], f"OK 2 s with no frame sent {got}")
    expect(s.meta["ac_on"] == on0, "AC power changed")


def sc_split_framed_ok_hold(s):
    """AC split screen, AC card framed: OK held 2 s no longer switches the AC
    (user 2026-12-22: the power key does it)."""
    home_dash(s, 3, True)
    on0 = s.meta["ac_on"]
    s.tap("Up")
    s.take()
    s.hold("Ok", 2.6)
    got = [c for c in s.take() if c.startswith("AC power")]
    expect(got == [], f"OK 2 s on the AC card sent {got}")
    expect(s.meta["ac_on"] == on0, "AC power changed")
    s.tap("Back", "Back")
    s.take()


def sc_split_power_framed_ac(s):
    """AC card framed (short OK): the power key switches only the AC, the screen stays on."""
    home_dash(s, 3, True)
    on0 = s.meta["ac_on"]
    s.tap("Ok")
    s.take()
    s.tap("Power")
    got = s.take()
    expect([c for c in got if c.startswith("AC power")] == [f"AC power {0 if on0 else 1}"],
           f"power on the AC card sent {got}")
    expect(not [c for c in got if c.startswith("ERV ")], f"power on the AC card also sent {got}")
    expect(s.meta["backlight"], "screen went off")
    s.tap("Power")  # switch it back
    expect(s.meta["ac_on"] == on0, "second power press did not switch the AC back")
    s.tap("Back")
    s.take()


def sc_split_power_framed_erv(s):
    """환기 card framed: the power key switches only the ERV, the screen stays on."""
    home_dash(s, 3, True)
    on0 = s.meta["erv_on"]
    s.tap("Down")
    s.take()
    s.tap("Power")
    got = s.take()
    expect([c for c in got if c.startswith("ERV power")] == [f"ERV power {0 if on0 else 1}"],
           f"power on the 환기 card sent {got}")
    expect(not [c for c in got if c.startswith("AC ")], f"power on the 환기 card also sent {got}")
    expect(s.meta["backlight"], "screen went off")
    s.tap("Power")
    s.tap("Back")
    s.take()


def sc_power_no_frame_screen_only(s):
    """Nothing framed, every dashboard: power = screen light dim / full (never off), nothing sent."""
    for dash, ac in ((3, True), (0, False), (1, False), (2, False)):
        home_dash(s, dash, ac)
        s.take()
        s.tap("Power")
        expect(s.meta["backlight"] and s.meta.get("dim"), f"dash {dash}: screen not dimmed (or turned off)")
        s.tap("Power")
        expect(s.meta["backlight"] and not s.meta.get("dim"), f"dash {dash}: screen did not come back to full")
        got = s.take()
        expect(got == [], f"dash {dash}: power with nothing framed sent {got}")


def sc_timer_cancel_needs_button(s):
    """예약 > 타이머 > 취소: OK on the choice row only moves to the button.
    After apply, the sidebar preview (and 설정 again) is 가동 예약, not 취소."""
    home_dash(s, 2, False)
    s.tap("Down", "Ok")  # dashboard C: timer box -> 예약 설정 타이머
    expect(s.meta.get("settings"), "timer page did not open")
    s.tap("Down", "Left")  # row 1, 가동 예약 -> 취소
    s.take()
    s.tap("Ok")
    expect_cmds(s.take(), [], "OK on the 취소 choice")
    s.tap("Ok")
    expect_cmds(s.take(), ["ERV timer cancel"], "OK on the 예약 취소 button")
    expect(s.meta.get("resv_pick") == 0, f"취소 후 미리보기 type {s.meta.get('resv_pick')} (expected 0 가동 예약)")
    s.tap("Back")
    s.take()
    expect(not s.meta.get("settings"), "취소 후 설정에 남음")
    s.tap("Setting")
    s.take()
    expect(s.meta.get("settings"), "설정이 다시 안 열림")
    expect(s.meta.get("resv_pick") == 0, f"다시 설정 type {s.meta.get('resv_pick')} (expected 0 가동 예약)")
    s.tap("Back")
    s.take()


def sc_sleep_home_and_mode_end(s):
    """예약 > 취침: OK on the button goes to the main screen; 바이패스 keeps sleep, 청정 ends it."""
    home_dash(s, 2, False)
    s.tap("Down", "Ok")  # dashboard C: timer box -> 예약 설정 타이머
    s.tap("Down", "Left", "Left")  # 가동 예약 -> 취소 -> 취침
    s.take()
    s.tap("Ok", "Ok")  # choice row -> button -> apply
    expect_cmds(s.take(), ["ERV timer sleep"], "OK on the 취침 button")
    expect(not s.meta.get("settings"), "settings still open after 취침 (should be the main screen)")
    expect(s.meta.get("night"), "sleep mode not on")
    home_dash(s, 0, False)
    s.tap("Up", "Right", "Ok")  # 전열 -> 바이패스
    expect(s.meta.get("night"), "sleep ended on 바이패스 (should stay)")
    s.tap("Up", "Right", "Ok")  # -> 청정
    expect(not s.meta.get("night"), "sleep still on after 청정 (should end)")
    s.take()
    # 취침 picked while in 청정: switches to 전열 and turns sleep on
    home_dash(s, 2, False)
    s.tap("Down", "Ok", "Down", "Left", "Left")
    s.take()
    s.tap("Ok", "Ok")
    expect(s.meta.get("night"), "취침 from 청정 did not turn sleep on")
    expect(s.meta.get("erv_mode") == 0, f"취침 from 청정 left mode {s.meta.get('erv_mode')} (expected 전열 0)")
    s.take()


def apply_sleep_from_settings(s):
    """예약 설정 타이머 > 취침. (화면 3 AI일 때는 예약 칸이 숨겨져 설정으로 들어감.)"""
    s.cmd("OPEN_TIMER")
    s.tap("Down", "Left", "Left")  # 취침
    s.take()
    s.tap("Ok", "Ok")
    got = s.take()
    expect("ERV timer sleep" in got, f"취침 apply: sent {got}")
    expect(not s.meta.get("settings"), "취침 뒤 설정에 남음")
    expect(s.meta.get("night"), "취침이 안 켜짐")


def pick_dash_a_mode(s, rights):
    """▲ then ▶ N times then OK. 0=전열 stays, 3=자동, 4=AI."""
    home_dash(s, 0, False)
    s.tap("Up")
    for _ in range(rights):
        s.tap("Right")
    s.tap("Ok", "Back")
    s.take()


def sc_sleep_from_ai_auto_fan_cancel(s):
    """취침 from AI/자동 → 전열; 전열 취침은 유지; 취침 중 풍량 거부; 취소 해제; AI 고르면 취침 해제."""
    pick_dash_a_mode(s, 4)
    expect(s.meta.get("erv_mode") == 4, f"AI not applied, mode {s.meta.get('erv_mode')}")
    expect(not s.meta.get("night"), "night on before 취침")
    apply_sleep_from_settings(s)
    expect(s.meta.get("erv_mode") == 0, f"취침 from AI left mode {s.meta.get('erv_mode')} (expected 전열 0)")
    expect(s.meta.get("night"), "취침 from AI did not stay on")

    pick_dash_a_mode(s, 3)
    expect(s.meta.get("erv_mode") == 3, f"자동 not applied, mode {s.meta.get('erv_mode')}")
    apply_sleep_from_settings(s)
    expect(s.meta.get("erv_mode") == 0, f"취침 from 자동 left mode {s.meta.get('erv_mode')}")
    expect(s.meta.get("night"), "취침 from 자동 did not stay on")

    home_dash(s, 0, False)
    expect(s.meta.get("erv_mode") == 0, "전열 아님")
    apply_sleep_from_settings(s)
    expect(s.meta.get("erv_mode") == 0, "전열+취침이 모드를 바꿈")
    expect(s.meta.get("night"), "전열에서 취침이 안 켜짐")
    home_dash(s, 0, False)
    fan0 = s.meta.get("erv_fan")
    s.tap("Down", "Right", "Ok")
    s.take()
    expect(s.meta.get("erv_fan") == fan0, f"취침 중 풍량이 {fan0} -> {s.meta.get('erv_fan')}")

    home_dash(s, 2, False)
    s.tap("Down", "Ok")
    s.tap("Down", "Left")  # 취소
    s.take()
    s.tap("Ok", "Ok")
    expect_cmds(s.take(), ["ERV timer cancel"], "예약 취소")
    expect(not s.meta.get("night"), "취소 뒤 취침이 남음")

    apply_sleep_from_settings(s)
    pick_dash_a_mode(s, 4)
    expect(s.meta.get("erv_mode") == 4, "AI 재선택이 안 됨")
    expect(not s.meta.get("night"), "취침 중 AI를 골랐는데 취침이 남음")


SCENARIOS = [
    sc_dash_a_frame_only,
    sc_dash_a_mode_needs_ok,
    sc_dash_a_back_cancels,
    sc_dash_a_batch_ok,
    sc_dash_c_mode_needs_ok,
    sc_split_ok_hold_no_frame,
    sc_split_framed_ok_hold,
    sc_split_power_framed_ac,
    sc_split_power_framed_erv,
    sc_power_no_frame_screen_only,
    sc_timer_cancel_needs_button,
    sc_sleep_home_and_mode_end,
    sc_sleep_from_ai_auto_fan_cancel,
]


def newest_exe():
    exes = glob.glob(os.path.join(BASE, "build", "ui_sim_*.exe"))
    return max(exes, key=os.path.getmtime) if exes else None


def run(exe=None, quiet=False):
    """Returns (passed, failed, lines)."""
    exe = exe or newest_exe()
    if not exe:
        return 0, 1, ["no simulator build found"]
    lines, passed, failed = [], 0, 0
    for sc in SCENARIOS:
        s = Sim(exe)
        try:
            sc(s)
            passed += 1
            lines.append(f"PASS  {sc.__name__}")
        except Fail as e:
            failed += 1
            lines.append(f"FAIL  {sc.__name__}: {e}")
        except Exception as e:  # simulator problem
            failed += 1
            lines.append(f"ERROR {sc.__name__}: {e}")
        finally:
            s.close()
        if not quiet:
            print(lines[-1], flush=True)
    return passed, failed, lines


if __name__ == "__main__":
    p, f, _ = run(sys.argv[1] if len(sys.argv) > 1 else None)
    print(f"\n{p} passed, {f} failed")
    sys.exit(1 if f else 0)
