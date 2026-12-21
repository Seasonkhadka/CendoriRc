"""RC 상태 화면 (PC용).

시리얼 로그를 읽어서 한 화면에 고정 표시하고 1초마다 갱신합니다.
펌웨어는 바꾸지 않습니다. 같은 포트를 쓰는 PlatformIO 모니터는 먼저 닫으세요.

화면 캡처 (개발용 펌웨어): 이 창에서 S 또는 Enter, 또는 이 화면이 켜진 채로
tools/screenshot.cmd 더블클릭 / PlatformIO 사이드바 Screen capture.
PNG 는 screenshots/ 에 저장되고 열립니다 (tools/screenshot.py).

로그 저장: 받은 시리얼 로그 전체를 logs/rc_YYYYMMDD_HHMMSS.log 에 PC 시각과
함께 저장합니다 (켤 때마다 새 파일, 50 MB 넘으면 다음 파일).

사용:  python tools/rc_status.py [COM7]   (더블클릭: tools/rc_status.cmd)
       포트를 안 주면 보드 포트를 찾습니다 (FTDI 두 번째 채널 = 보드 UART0).
종료:  Ctrl + C
"""
import json
import os
import re
import sys
import time
from collections import deque

import serial
from serial.tools import list_ports

import screenshot  # tools/screenshot.py (same folder)

try:
    import msvcrt  # Windows: keys without Enter
except ImportError:
    msvcrt = None

AUTO = len(sys.argv) <= 1 or sys.argv[1].lower() == "auto"
PORT = "COM7" if AUTO else sys.argv[1]  # AUTO: replaced by find_port()
LOG_DIR = os.path.join(screenshot.PROJECT, "logs")
LOG_MAX = 50 * 1024 * 1024
MODE_KO = {"auto": "자동", "cool": "냉방", "dry": "제습", "fan": "송풍", "heat": "난방", "?": "?"}
B5_MODE = {0: "정지", 1: "가동", 2: "가동예약", 3: "정지예약"}
# 항목별 정확도 계산의 최소 분모. src/rc/AiPredict.cpp kAccFloor 와 같은 값
AI_FLOOR = {"CO2": 400.0, "PM2.5": 10.0, "PM10": 15.0, "TVOC": 100.0, "T": 10.0, "RH": 20.0}
AI_KO = {"T": "온도", "RH": "습도"}
FAN_KO = {0: "0(정지)", 1: "1(약풍)", 2: "2(중풍)", 3: "3(강풍)"}

st = {
    "uptime": None, "erv_rx": None, "erv_rx_t": 0, "erv_tx": None, "erv_tx_t": 0,
    "health": None, "health_t": 0, "sen": None, "co2": None,
    "aim_link": "확인 전", "aim_ac": None, "aim_last": None, "aim_scan": None,
    "ai_acc": None, "ai_next": None, "ai_t": 0, "ai_check": None,
}
events = deque(maxlen=8)
last_line_t = 0.0
log_file = None   # open log file
log_path = ""


def ftdi_channel_b():
    """COM names of FTDI dual-channel second ports (B) from the Windows registry.
    Instance ids end in "B" (chip with a serial number) or "&2" (without one)."""
    names = set()
    try:
        import winreg
    except ImportError:
        return names
    base = r"SYSTEM\CurrentControlSet\Enum\FTDIBUS"
    try:
        root = winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, base)
    except OSError:
        return names
    i = 0
    while True:
        try:
            dev = winreg.EnumKey(root, i)
        except OSError:
            break
        i += 1
        if not (dev.upper().endswith("B") or dev.endswith("&2")):
            continue
        try:
            dk = winreg.OpenKey(root, dev)
            j = 0
            while True:
                try:
                    inst = winreg.EnumKey(dk, j)
                except OSError:
                    break
                j += 1
                try:
                    with winreg.OpenKey(dk, inst + r"\Device Parameters") as pk:
                        names.add(str(winreg.QueryValueEx(pk, "PortName")[0]).upper())
                except OSError:
                    pass
        except OSError:
            pass
    return names


def find_port():
    """The board's port, or None. FTDI channel B first; else the only USB serial port."""
    ports = [p for p in list_ports.comports() if p.vid]  # USB only (not COM1 etc.)
    if not ports:
        return None
    b = ftdi_channel_b()
    for p in ports:
        if p.device.upper() in b:
            return p.device
    ftdi = sorted((p for p in ports if p.vid == 0x0403), key=lambda p: int(re.sub(r"\D", "", p.device) or 0))
    if ftdi:
        return ftdi[-1].device  # dual-channel chip: B is usually the higher number
    return ports[0].device if len(ports) == 1 else None


def log_open():
    global log_file, log_path
    try:
        os.makedirs(LOG_DIR, exist_ok=True)
        log_path = os.path.join(LOG_DIR, time.strftime("rc_%Y%m%d_%H%M%S.log"))
        log_file = open(log_path, "a", encoding="utf-8", newline="\n")
        log_file.write(f"# RC log {time.strftime('%Y-%m-%d %H:%M:%S')} port {PORT}\n")
    except OSError as e:
        log_file, log_path = None, ""
        event("로그 저장 실패: " + str(e))


def log_line(line):
    """One serial line with the PC time. Screen-capture data lines are not kept."""
    if log_file is None or line.startswith(("@S ", "@SHOT", "@SEND", "@BAUD")):
        return
    try:
        t = time.time()
        log_file.write(time.strftime("%H:%M:%S", time.localtime(t)) + f".{int(t * 1000) % 1000:03d} {line}\n")
        if log_file.tell() > LOG_MAX:
            log_file.close()
            log_open()
    except OSError:
        pass


def hexbytes(s):
    return [int(x, 16) for x in s.split()]


def event(text):
    events.appendleft(time.strftime("%H:%M:%S ") + text)


def parse(line):
    m = re.match(r"I \((\d+)\)", line)
    if m:
        st["uptime"] = int(m.group(1)) // 1000
    if (m := re.search(r"PLC: D5 RX: ((?:[0-9A-F]{2} ?){6})", line)):
        b = hexbytes(m.group(1))
        st["erv_rx"] = f"외기 {b[1] - 20}°C, CO2 {b[2] * 100 + b[3]}, 에러 {'없음' if b[4] == 0 else hex(b[4])}"
        st["erv_rx_t"] = time.time()
    elif (m := re.search(r"PLC: B5 TX: ((?:[0-9A-F]{2} ?){6})", line)):
        b = hexbytes(m.group(1))
        d3 = b[3]
        st["erv_tx"] = (f"{B5_MODE.get(b[2], b[2])}, {'바이패스' if d3 & 0x80 else '전열'}, "
                        f"{'자동' if d3 & 0x08 else '수동'}, 풍량 {FAN_KO[d3 & 3]}"
                        f"{', 청정' if d3 & 0x10 else ''}{', 잠금' if d3 & 0x04 else ''}")
        st["erv_tx_t"] = time.time()
    elif (m := re.search(r"\[PLC\] health: (\d+)/(\d+) bursts decoded \(([\d.]+)%\).*skipped (\d+)", line)):
        st["health"] = (int(m.group(1)), int(m.group(2)), float(m.group(3)), int(m.group(4)))
        st["health_t"] = time.time()
    elif "RC settings saved" in line:
        event("설정 저장 " + ("완료" if "ok" in line else "실패"))
    elif "MAIN link" in line:
        event("본체 통신: " + line.split("MAIN link", 1)[1].strip())
    elif (m := re.search(r"\[SEN\] indoor T=([\d.-]+)C RH=(\d+)% CO2=(-?\d+) VOC=(-?\d+)\(idx (-?\d+)\) "
                         r"CO=(-?\d+)\((-?\d+)mV\) PM2.5=(-?\d+) PM10=(-?\d+) aqi=(-?\d+)", line)):
        g = m.groups()
        st["sen"] = g
    elif (m := re.search(r"\[SEN\] SCD40 CO2=(-?\d+)", line)):
        st["co2"] = int(m.group(1))
    elif line.startswith("[AI] "):
        parse_ai(line)
    elif line.startswith("[AIM]"):
        parse_aim(line)


def parse_ai(line):
    """1분마다 나오는 두 줄: 20분 전 예측의 채점 (check), 새 예측과 정확도 (acc)."""
    if (m := re.search(r"\[AI\] check \d+ min:(.*?)(?:\(shown|$)", line)):
        items = []
        for name, shown, real in re.findall(r"(\S+) (-?[\d.]+)/(-?[\d.]+)", m.group(1)):
            if name in AI_FLOOR:
                p, r = float(shown), float(real)
                acc = max(0.0, 100 * (1 - abs(r - p) / max(abs(r), AI_FLOOR[name])))
                items.append((name, p, r, acc))
        st["ai_check"] = items
    elif (m := re.search(r"\[AI\] \+(\d+) min: CO2 (\S+) PM2.5 (\S+) PM10 (\S+) TVOC (\S+) T (\S+) RH (\S+)"
                         r"\s+acc (-?\d+)%", line)):
        g = m.groups()
        st["ai_next"] = (f"{g[0]}분 뒤 예측", f"CO2 {g[1]}   PM2.5 {g[2]}   PM10 {g[3]}   TVOC {g[4]}   "
                                            f"온도 {g[5]}°C   습도 {g[6]}%")
        st["ai_acc"] = int(g[7])
        st["ai_t"] = time.time()


def parse_aim(line):
    if (m := re.search(r"\[AIM\] link (\S+) \(addr (\d+)\)(.*)", line)):
        st["aim_link"] = f"{m.group(1)} (주소 {m.group(2)}){' · 제어 가능' if 'control OK' in m.group(3) else ''}"
        event("에어컨 연결: " + st["aim_link"])
    elif (m := re.search(r"scan: AIM found at address (\d+)", line)):
        st["aim_scan"] = f"주소 {m.group(1)}에서 찾음"
        event("에어컨 AIM 찾음 (주소 " + m.group(1) + ")")
    elif (m := re.search(r"scan: no AIM on (\d+)\.\.(\d+), next scan in (\d+) s", line)):
        st["aim_scan"] = f"주소 {m.group(1)}~{m.group(2)} 응답 없음 · {m.group(3)}초 뒤 다시 찾음"
        st["aim_scan_t"] = time.time()
    elif (m := re.search(r"\[AIM\] (warmup|scan)\s+TX (\S\S) .*\| (\S+)$", line)):
        st["aim_scan"] = f"찾는 중 · 주소 {int(m.group(2), 16)} → {'응답 없음' if m.group(3) == 'timeout' else m.group(3)}"
    elif (m := re.search(r"\[AIM\] AC (ON|OFF) (\w+) set ([\d.]+) room ([\d.-]+) fan (\d+).* err (\d+)", line)):
        on, mode, sett, room, fan, err = m.groups()
        st["aim_ac"] = (f"{'켜짐' if on == 'ON' else '꺼짐'}, {MODE_KO.get(mode, mode)}, 설정 {sett}°C, "
                        f"실내 {room}°C, 풍량 {fan}, 에러 {'없음' if err == '0' else err}")
    elif (m := re.search(r"ms (.+?) (-?\d+) -> (\S+)", line)):
        what, val, res = m.groups()
        if what == "mode":
            val = MODE_KO.get(["auto", "cool", "dry", "fan", "heat"][int(val)] if 0 <= int(val) <= 4 else "?")
        elif what == "power":
            val = "켜기" if val == "1" else "끄기"
        elif what == "set temp x10":
            val = f"{int(val) / 10:.1f}°C"
        name = {"mode": "모드", "fan": "풍량", "power": "전원", "set temp x10": "설정온도"}.get(what, what)
        st["aim_last"] = f"{name} {val} 요청 → {res}"
        event("에어컨 요청: " + st["aim_last"])
    elif (m := re.search(r"reg (\d+) send (\d+)", line)):
        n = m.group(2)
        st["aim_last"] = (st["aim_last"] or "").split(" · ")[0] + f" · {n}번째 전송"
    elif (m := re.search(r"applied: AC (\w+) fan (\d+)", line)):
        st["aim_last"] = f"적용 완료: {MODE_KO.get(m.group(1), m.group(1))}, 풍량 {m.group(2)}"
        event("에어컨 " + st["aim_last"])
    elif (m := re.search(r"apply FAILED.*: AC (\w+) fan (\d+)", line)):
        st["aim_last"] = f"적용 실패 (에어컨은 {MODE_KO.get(m.group(1), m.group(1))}, 풍량 {m.group(2)})"
        event("에어컨 " + st["aim_last"])
    elif (m := re.search(r"AC error (E?)(cleared )?(\d+)", line)):
        event("에어컨 에러 " + ("해제" if m.group(2) else "E" + m.group(3)))


def ago(t, limit=15):
    if not t:
        return ""
    s = int(time.time() - t)
    return f"  ({s}초 전)" + ("  ⚠ 끊김?" if s > limit else "")


def draw(note=""):
    out = []
    up = st["uptime"]
    upt = f"{up // 3600}시간 {up % 3600 // 60}분 {up % 60}초" if up is not None else "-"
    quiet = time.time() - last_line_t if last_line_t else None
    out.append(f" RC 상태 화면   {PORT}   {time.strftime('%H:%M:%S')}   부팅 후 {upt}")
    if quiet is None or quiet > 5:
        out.append("  ⚠ 로그가 들어오지 않습니다 (포트/전원 확인)")
    out.append("=" * 70)
    out.append(" [본체(ERV) 통신]")
    h = st["health"]
    if h:
        mark = "정상" if h[2] >= 70 else "불안정" if h[2] >= 30 else "나쁨"
        out.append(f"   통신 품질 : {h[2]:.0f}%  {mark}  ({h[1]}번 중 {h[0]}번 수신, 늦은 응답 {h[3]}){ago(st['health_t'])}")
    else:
        out.append("   통신 품질 : -")
    out.append(f"   본체 상태 : {st['erv_rx'] or '-'}{ago(st['erv_rx_t'])}")
    out.append(f"   리모컨 응답: {st['erv_tx'] or '-'}{ago(st['erv_tx_t'])}")
    out.append("")
    out.append(" [실내 공기]")
    g = st["sen"]
    if g:
        t, rh, co2, voc, vidx, co, comv, pm25, pm10, aqi = g
        co2i = int(co2)
        co2m = "좋음" if co2i < 800 else "보통" if co2i < 1000 else "높음(환기 필요)"
        out.append(f"   온도 {t}°C   습도 {rh}%   CO2 {co2} ppm {co2m}")
        out.append(f"   VOC 지수 {vidx}   CO {co}   PM2.5 {pm25}   PM10 {pm10}   공기지수 {aqi}")
    else:
        out.append("   -")
    out.append("")
    out.append(" [AI 예측]")
    if st["ai_next"]:
        acc = f"{st['ai_acc']}%" if st["ai_acc"] >= 0 else "아직 없음 (채점 전)"
        out.append(f"   정확도    : {acc}{ago(st['ai_t'], 90)}")
        out.append(f"   {st['ai_next'][0]}: {st['ai_next'][1]}")
        if st["ai_check"]:
            out.append("   방금 채점 : " + "   ".join(
                f"{AI_KO.get(n, n)} {a:.0f}%" for n, _, _, a in st["ai_check"]))
            n, p, r, a = min(st["ai_check"], key=lambda x: x[3])
            out.append(f"   가장 틀린 것: {AI_KO.get(n, n)}  예측 {p:g} → 실제 {r:g}")
    else:
        out.append("   1분마다 나옵니다. 기다리는 중 ...")
    out.append("")
    out.append(" [에어컨(AIM)]")
    out.append(f"   연결      : {st['aim_link']}")
    out.append(f"   찾기      : {st['aim_scan'] or '-'}")
    out.append(f"   에어컨    : {st['aim_ac'] or '-'}")
    out.append(f"   마지막 명령: {st['aim_last'] or '-'}")
    out.append("")
    out.append(" [최근 일]")
    out += [f"   {e}" for e in events] or ["   -"]
    out.append("=" * 70)
    out.append(" S 또는 Enter : 화면 캡처 (개발용 펌웨어)    Ctrl + C : 종료")
    if log_path:
        out.append(" 로그 저장 중: " + os.path.relpath(log_path, screenshot.PROJECT))
    if note:
        out.append(" " + note)
    sys.stdout.write("\x1b[H\x1b[J" + "\n".join(out) + "\n")
    sys.stdout.flush()


def shot_key():
    """True when S / Enter / Space was pressed in this window (other keys are dropped)."""
    hit = False
    try:
        while msvcrt and msvcrt.kbhit():
            k = msvcrt.getwch()
            if k in ("\x00", "\xe0"):  # function / arrow key: second half follows
                msvcrt.getwch()
            elif k in "sSㄴ\r ":
                hit = True
    except OSError:  # no console (output redirected)
        pass
    return hit


def shot_request():
    """A capture asked for by tools/screenshot.py (its .cmd / sidebar button), or None."""
    try:
        with open(screenshot.REQUEST, encoding="utf-8") as f:
            text = f.read()
        os.remove(screenshot.REQUEST)
    except OSError:
        return None
    try:
        return json.loads(text) or {}
    except ValueError:
        return {}


def take_shot(s, out=None, open_png=True):
    """Lend the port to tools/screenshot.py for 1-2 s, then read the log again.
    Returns (port, answer line for a request)."""
    draw("화면 캡처 중 ... (1~2초)")
    log_line("# screen capture: the log pauses for 1-2 s")
    s.close()
    try:
        path, secs = screenshot.capture(PORT, 921600, out, log=lambda m: None)
        event(f"화면 캡처 저장: {os.path.basename(path)} ({secs:.1f}초)")
        if open_png and hasattr(os, "startfile"):
            os.startfile(path)
        answer = f"OK saved {path} in {secs:.1f} s (by the RC status screen)"
    except (screenshot.PortBusy, RuntimeError, serial.SerialException) as e:
        event("화면 캡처 실패 (개발용 펌웨어인지 확인): " + str(e))
        answer = f"ERR {e}"
    return open_port(), answer


def answer_request(text):
    try:
        with open(screenshot.RESULT + ".tmp", "w", encoding="utf-8") as f:
            f.write(text)
        os.replace(screenshot.RESULT + ".tmp", screenshot.RESULT)
    except OSError:
        pass


def open_port():
    """포트가 없거나 다른 프로그램이 쓰는 중이면 2초마다 다시 시도합니다."""
    global PORT
    while True:
        if AUTO:
            found = find_port()
            if not found:
                sys.stdout.write("\x1b[H\x1b[J"
                                 f" 보드 연결 대기 중 ({time.strftime('%H:%M:%S')})\n\n"
                                 "  - 보드의 USB 케이블을 꽂아 주세요.\n"
                                 "  - 포트가 여러 개라 못 고르면 포트를 직접 주세요: RC_Status.cmd COM7\n"
                                 "  연결되면 자동으로 화면이 나옵니다.  (종료: Ctrl + C)\n")
                sys.stdout.flush()
                time.sleep(2)
                continue
            PORT = found
        s = serial.Serial()
        s.port, s.baudrate, s.timeout = PORT, 115200, 0.2
        s.dtr = s.rts = False  # 포트를 열 때 보드가 리셋되지 않게
        try:
            s.open()
            return s
        except serial.SerialException:
            sys.stdout.write("\x1b[H\x1b[J"
                             f" {PORT} 연결 대기 중 ({time.strftime('%H:%M:%S')})\n\n"
                             "  - USB 케이블이 연결되어 있는지\n"
                             "  - PlatformIO 모니터나 업로드가 이 포트를 쓰고 있지 않은지 확인하세요.\n"
                             "  연결되면 자동으로 화면이 나옵니다.  (종료: Ctrl + C)\n")
            sys.stdout.flush()
            time.sleep(2)


def main():
    global last_line_t
    os.system("")  # Windows 터미널에서 화면 갱신(ANSI) 켜기
    sys.stdout.reconfigure(errors="replace")  # 표시 못 하는 글자가 있어도 멈추지 않게
    s = open_port()
    log_open()
    buf = b""
    next_draw = 0.0
    try:
        while True:
            try:
                buf += s.read(4096)
            except serial.SerialException:  # 케이블 뽑힘 / 보드 재연결
                s.close()
                s = open_port()
                buf = b""
                continue
            *lines, buf = buf.split(b"\n")
            for raw in lines:
                line = re.sub(r"\x1b\[[0-9;]*m", "", raw.decode("utf-8", "replace")).strip()
                if line:
                    last_line_t = time.time()
                    log_line(line)
                    try:
                        parse(line)
                    except (ValueError, IndexError, KeyError):
                        pass
            req = shot_request()
            if shot_key() or req is not None:
                s, answer = take_shot(s, (req or {}).get("out"), (req or {}).get("open", True))
                if req is not None:
                    answer_request(answer)
                buf = b""
                next_draw = 0.0
            if time.time() >= next_draw:
                draw()
                next_draw = time.time() + 1
    except KeyboardInterrupt:
        pass
    finally:
        s.close()
        if log_file:
            log_file.close()


if __name__ == "__main__":
    main()
