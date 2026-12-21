"""COM7 에서 ailog 를 받아 예측 비교 HTML 을 다시 만듭니다.

보드를 리셋하지 않습니다. "ailog clear" 는 보내지 않습니다.

  python tools/ai_rise_update.py
  (작업 스케줄러: pythonw, 창 없음)

포트가 사용 중이면 오류 없이 끝내고, 있는 ailog_all.txt 로 HTML 만 만듭니다.
처음 한 번은 ailog_dump.txt 를 합쳐 12월 15일부터 이어지게 합니다.
"""
from __future__ import annotations

import csv
import datetime
import os
import subprocess
import sys
import time

import serial

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
OUT = os.path.join(HERE, "ui_preview", "out")
DUMP_SEED = os.path.join(OUT, "ailog_dump.txt")
ALL_TXT = os.path.join(OUT, "ailog_all.txt")
LOG = os.path.join(OUT, "ai_rise_update.log")
COMPARE = os.path.join(HERE, "ai_rise_compare.py")

PORT = "COM7"
BAUD = 115200
DUMP_TIMEOUT_S = 300
N_FIELDS = 31
JUNK = ("[SEN]", "[PLC]", "[AI]", "I (")
END_MARK = "[AILOG] dump end"
NO_WINDOW = getattr(subprocess, "CREATE_NO_WINDOW", 0)
HEADER = (
    "AILOG,seq,time,uptime_min,ai_mode,run,fan,"
    "co2_pred,co2_model,co2_nochange,co2_real,"
    "pm25_pred,pm25_model,pm25_nochange,pm25_real,"
    "pm10_pred,pm10_model,pm10_nochange,pm10_real,"
    "tvoc_ugm3_pred,tvoc_ugm3_model,tvoc_ugm3_nochange,tvoc_ugm3_real,"
    "temp_pred,temp_model,temp_nochange,temp_real,"
    "rh_pred,rh_model,rh_nochange,rh_real,ac"
)


def log_line(new_n, last, fail):
    line = "%s  new=%s  last=%s  fail=%s\n" % (
        datetime.datetime.now().strftime("%Y-%m-%d %H:%M:%S"),
        new_n,
        last or "-",
        fail or "-",
    )
    try:
        os.makedirs(OUT, exist_ok=True)
        old = open(LOG, encoding="utf-8").readlines()[-200:] if os.path.exists(LOG) else []
        with open(LOG, "w", encoding="utf-8") as f:
            f.writelines(old + [line])
    except OSError:
        pass
    if sys.stdout:
        sys.stdout.write(line)
        sys.stdout.flush()


def say(text):
    if sys.stdout:
        print(text)


def clean_ailog(raw):
    """Return ('header', line) or ('row', seq, line) or None (drop)."""
    if not raw.startswith("AILOG,"):
        return None
    if raw.startswith("AILOG,seq"):
        return ("header", raw.rstrip("\r\n"))
    cut = len(raw)
    for mark in JUNK:
        i = raw.find(mark)
        if i >= 0:
            cut = min(cut, i)
    line = raw[:cut].rstrip(", \t\r\n")
    try:
        parts = next(csv.reader([line]))
    except csv.Error:
        return None
    if len(parts) < N_FIELDS:
        return None
    try:
        seq = int(float(parts[1]))
    except (ValueError, IndexError):
        return None
    return ("row", seq, line)


def load_file(path, by_seq, headers):
    if not os.path.isfile(path):
        return 0
    n = 0
    with open(path, encoding="utf-8", errors="replace") as f:
        for raw in f:
            raw = raw.strip()
            got = clean_ailog(raw)
            if got is None:
                continue
            if got[0] == "header":
                headers.append(got[1])
                continue
            _, seq, line = got
            if seq not in by_seq:
                n += 1
            by_seq[seq] = line
    return n


def write_all(by_seq, headers):
    os.makedirs(OUT, exist_ok=True)
    header = HEADER
    if headers:
        header = max(headers, key=lambda h: h.count(","))
    tmp = ALL_TXT + ".tmp"
    with open(tmp, "w", encoding="utf-8", newline="\n") as f:
        f.write(header.rstrip() + "\n")
        for seq in sorted(by_seq):
            f.write(by_seq[seq] + "\n")
    os.replace(tmp, ALL_TXT)


def last_time(by_seq):
    last = None
    for seq in sorted(by_seq, reverse=True):
        parts = next(csv.reader([by_seq[seq]]))
        if len(parts) > 2 and parts[2].strip():
            last = parts[2].strip()
            break
    return last


def port_busy_reason(exc):
    msg = str(exc)
    low = msg.lower()
    if "permission" in low or "denied" in low or "액세스가 거부" in msg or "사용 중" in msg:
        return "port busy"
    if "file not found" in low or "cannot find" in low or "없는 장치" in msg or "지정된 파일을 찾을 수 없습니다" in msg:
        return "port missing"
    return "serial: " + msg.replace("\n", " ")[:180]


def dump_board():
    """Send ailog, return list of raw lines until dump end. Never sends clear."""
    s = serial.Serial()
    s.port = PORT
    s.baudrate = BAUD
    s.timeout = 0.25
    s.dtr = False
    s.rts = False
    s.open()
    try:
        s.reset_input_buffer()
        s.write(b"\nailog\n")
        s.flush()
        deadline = time.time() + DUMP_TIMEOUT_S
        buf = b""
        lines = []
        saw_end = False
        while time.time() < deadline:
            chunk = s.read(4096)
            if chunk:
                buf += chunk
            else:
                if saw_end:
                    break
                continue
            *got, buf = buf.split(b"\n")
            for raw in got:
                line = raw.decode("utf-8", "replace").strip()
                if not line:
                    continue
                lines.append(line)
                if END_MARK in line:
                    saw_end = True
        if not saw_end:
            raise TimeoutError("dump timeout")
        return lines
    finally:
        try:
            s.close()
        except Exception:
            pass


def rebuild_html():
    if not os.path.isfile(ALL_TXT):
        raise RuntimeError("ailog_all.txt 없음")
    r = subprocess.run(
        [sys.executable, COMPARE, "--no-open", ALL_TXT],
        cwd=ROOT,
        capture_output=True,
        creationflags=NO_WINDOW,
        timeout=120,
    )
    out = (r.stdout or b"").decode("utf-8", "replace")
    err = (r.stderr or b"").decode("utf-8", "replace")
    if r.returncode:
        raise RuntimeError((err or out or "compare failed").strip()[:300])
    if sys.stdout and out:
        sys.stdout.write(out)
        if not out.endswith("\n"):
            sys.stdout.write("\n")


def main():
    os.makedirs(OUT, exist_ok=True)
    by_seq = {}
    headers = []
    first = not os.path.isfile(ALL_TXT)
    load_file(ALL_TXT, by_seq, headers)
    if first:
        load_file(DUMP_SEED, by_seq, headers)

    fail = "-"
    new_n = 0
    try:
        raw_lines = dump_board()
        before = set(by_seq)
        for raw in raw_lines:
            got = clean_ailog(raw)
            if got is None:
                continue
            if got[0] == "header":
                headers.append(got[1])
                continue
            _, seq, line = got
            by_seq[seq] = line
            if seq not in before:
                new_n += 1
    except serial.SerialException as e:
        fail = port_busy_reason(e)
    except TimeoutError:
        fail = "dump timeout"
    except Exception as e:  # noqa: BLE001
        fail = type(e).__name__ + ": " + str(e).replace("\n", " ")[:180]

    last = last_time(by_seq)
    try:
        if by_seq:
            write_all(by_seq, headers)
        rebuild_html()
    except Exception as e:  # noqa: BLE001
        if fail == "-":
            fail = "html: " + str(e).replace("\n", " ")[:180]
        else:
            fail = fail + " ; html: " + str(e).replace("\n", " ")[:120]

    log_line(new_n, last, fail)
    return 0 if fail == "-" else 0  # 포트 사용 중에도 0 (스케줄이 실패로 멈추지 않게)


if __name__ == "__main__":
    sys.exit(main())
