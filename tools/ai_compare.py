"""현재 펌웨어 AI vs 조절값 (ai_tuned.json) — 같은 ailog에서 비교.

펌웨어는 건드리지 않습니다. 보드의 ailog CSV(또는 시리얼에 섞인 덤프)를
PC에서 다시 학습시켜, 지금 코드와 조절한 하이퍼파라미터의 정확도를 나란히 봅니다.

  python tools/ai_compare.py
  python tools/ai_compare.py --watch
  python tools/ai_compare.py --tvoc-co2
  python tools/ai_compare.py dumps/ailog.txt
  더블클릭: tools/ai_compare.cmd  (json을 고치면 자동 재실행)

조절: tools/ai_tuned.json
기본 덤프: tools/ui_preview/out/ailog_dump.txt

재현은 기록 줄 번호가 아니라 실제 시각으로 20분 전을 찾는다.
90초 넘는 빈 구간 뒤에는 기기처럼 이전 칸을 버린다 (가중치는 유지).
"""
from __future__ import annotations

import argparse
import csv
import json
import math
import os
import sys
import time
from datetime import datetime, timedelta

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
DEFAULT_DUMP = os.path.join(HERE, "ui_preview", "out", "ailog_dump.txt")
DEFAULT_TUNED = os.path.join(HERE, "ai_tuned.json")

SENS = ("co2", "pm25", "pm10", "tvoc", "temp", "rh")
NAME = ("CO2", "PM2.5", "PM10", "TVOC", "T", "RH")
CO2_I, TVOC_I = 0, 3
N = 11
H_DEFAULT = 20
GAP_SEC = 90.0
VERIFY_SLACK_SEC = 30.0
DAY_HOURS = range(8, 19)
SPIKE_START = datetime(2026, 12, 17, 8, 50)
SPIKE_END = datetime(2026, 12, 17, 9, 23)
# 정확도 하한은 비교 공정성을 위해 펌웨어 고정 (AiPredict.cpp kAccFloor)
ACC_FLOOR = (400.0, 10.0, 15.0, 100.0, 10.0, 20.0)
FIRMWARE = {
    "lambda": 0.9995,
    "p0": 100.0,
    "pmax": 1.0e4,
    "warmup": 60,
    "train_err": {k: v for k, v in zip(SENS, (2.0, 0.5, 1.0, 5.0, 0.05, 0.3))},
    "scale": {k: v for k, v in zip(SENS, (1000.0, 100.0, 100.0, 1000.0, 30.0, 100.0))},
    "use_clock": True,
    "use_fan": True,
    "use_bypass": True,
    "use_clean": True,
    "use_slope5": True,
    "use_slope10": True,
    "use_fan_x_level": True,
    "model_gate": True,
    "always": "auto",  # auto | model | naive
    "freeze_at": None,  # "YYYY-MM-DD HH:MM" or None
    "hour_delta": False,
    "err_ema": 0.98,  # 모델 vs 유지 오차 이동평균 (클수록 밤 오차를 오래 유지)
    "horizon": 20,
    "rise_gain": None,  # TVOC·CO2만: shown = base + g*(H/5)*(base-base_5min)
    "tvoc_skip_train": None,  # |real-base| 이상이면 TVOC RLS 갱신 안 함
}

COLS = [
    "tag", "seq", "time", "uptime_min", "ai_mode", "run", "fan",
    "co2_pred", "co2_model", "co2_nochange", "co2_real",
    "pm25_pred", "pm25_model", "pm25_nochange", "pm25_real",
    "pm10_pred", "pm10_model", "pm10_nochange", "pm10_real",
    "tvoc_ugm3_pred", "tvoc_ugm3_model", "tvoc_ugm3_nochange", "tvoc_ugm3_real",
    "temp_pred", "temp_model", "temp_nochange", "temp_real",
    "rh_pred", "rh_model", "rh_nochange", "rh_real",
]
REAL_K = ("co2_real", "pm25_real", "pm10_real", "tvoc_ugm3_real", "temp_real", "rh_real")
SHOWN_K = ("co2_pred", "pm25_pred", "pm10_pred", "tvoc_ugm3_pred", "temp_pred", "rh_pred")


def fnum(s):
    if s is None:
        return None
    s = str(s).strip()
    if not s:
        return None
    try:
        return float(s)
    except ValueError:
        return None


def parse_dump(path):
    rows = []
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            if not line.startswith("AILOG,") or line.startswith("AILOG,seq"):
                continue
            cut = len(line)
            for mark in ("[SEN]", "[PLC]", "[AI]", "I ("):
                i = line.find(mark)
                if i >= 0:
                    cut = min(cut, i)
            line = line[:cut].rstrip(", \t\r\n")
            parts = next(csv.reader([line]))
            if len(parts) < 7:
                continue
            while len(parts) < len(COLS):
                parts.append("")
            r = dict(zip(COLS, parts[: len(COLS)]))
            t = r.get("time") or ""
            try:
                dt = datetime.strptime(t, "%Y-%m-%d %H:%M")
            except ValueError:
                continue
            fan_s = (r.get("fan") or "").strip()
            try:
                fan = int(float(fan_s)) if fan_s else 0
            except ValueError:
                continue
            run = (r.get("run") or "").strip()
            rows.append({
                "seq": int(float(r["seq"])),
                "dt": dt,
                "hour": dt.hour,
                "minute": dt.minute,
                "run": run,
                "fan": fan,
                "running": run != "off",
                "bypass": run == "bypass",
                "clean": run == "clean",
                "real": [fnum(r.get(k)) for k in REAL_K],
                "shown": [fnum(r.get(k)) for k in SHOWN_K],
            })
    return rows


def merge_cfg(raw):
    cfg = json.loads(json.dumps(FIRMWARE))  # deep copy
    if not raw:
        return cfg
    for k, v in raw.items():
        if k.startswith("_"):
            continue
        if k not in cfg:
            continue
        if k in ("train_err", "scale") and isinstance(v, dict):
            for sk, sv in v.items():
                if sk in cfg[k]:
                    cfg[k][sk] = float(sv)
        else:
            cfg[k] = v
    return cfg


def cfg_diff(cfg):
    diffs = []
    for k, v in FIRMWARE.items():
        got = cfg.get(k)
        if got != v:
            diffs.append(f"{k}: {v} → {got}")
    return diffs


def acc_one(pred, real, i):
    if pred is None or real is None:
        return None
    return 1.0 - abs(pred - real) / max(abs(real), ACC_FLOOR[i])


def in_spike(dt):
    return SPIKE_START <= dt <= SPIKE_END


def _match(dt, date, hours, exclude_spike):
    if date is not None and dt.strftime("%Y-%m-%d") != date:
        return False
    if hours is not None and dt.hour not in hours:
        return False
    if exclude_spike and in_spike(dt):
        return False
    return True


class Stats:
    def __init__(self):
        self.checks = []  # dt, hour, accs, abserr
        self.model_h = [0] * 24
        self.shown_h = [0] * 24

    def add(self, accs, hour, dt=None, used_model=None, abserr=None):
        if dt is None:
            return
        self.checks.append({
            "dt": dt,
            "hour": hour,
            "accs": list(accs),
            "abserr": list(abserr) if abserr is not None else [None] * 6,
        })
        if used_model:
            for u in used_model:
                if u is None:
                    continue
                self.shown_h[hour] += 1
                if u:
                    self.model_h[hour] += 1

    def _acc_mean(self, date=None, hours=None, exclude_spike=False, sensor=None):
        s = n = 0.0
        for c in self.checks:
            if not _match(c["dt"], date, hours, exclude_spike):
                continue
            if sensor is None:
                for a in c["accs"]:
                    if a is None:
                        continue
                    s += a
                    n += 1
            else:
                a = c["accs"][sensor]
                if a is None:
                    continue
                s += a
                n += 1
        return (100.0 * s / n) if n else None

    def overall(self):
        return self._acc_mean()

    def per(self):
        return [self._acc_mean(sensor=i) for i in range(6)]

    def band(self, hours):
        return self._acc_mean(hours=set(hours))

    def day_overall(self, date_str):
        return self._acc_mean(date=date_str)

    def day_per(self, date_str):
        return [self._acc_mean(date=date_str, sensor=i) for i in range(6)]

    def acc(self, date=None, hours=None, exclude_spike=False):
        hs = set(hours) if hours is not None else None
        return self._acc_mean(date=date, hours=hs, exclude_spike=exclude_spike)

    def mae(self, sensor_i, date=None, hours=None, exclude_spike=False):
        hs = set(hours) if hours is not None else None
        s = n = 0.0
        for c in self.checks:
            if not _match(c["dt"], date, hs, exclude_spike):
                continue
            e = c["abserr"][sensor_i]
            if e is None:
                continue
            s += e
            n += 1
        return (s / n) if n else None

    @property
    def hour(self):
        # compare.py render() uses hour[h] = [sum_acc, n]
        out = {h: [0.0, 0] for h in range(24)}
        for c in self.checks:
            any_s = any_n = 0.0
            for a in c["accs"]:
                if a is None:
                    continue
                any_s += a
                any_n += 1
            if any_n:
                out[c["hour"]][0] += any_s
                out[c["hour"]][1] += int(any_n)
        return out


class Rls:
    def __init__(self, cfg):
        self.w = [[0.0] * N for _ in range(6)]
        p0 = float(cfg["p0"])
        self.P = [[[0.0] * N for _ in range(N)] for _ in range(6)]
        for i in range(6):
            for j in range(N):
                self.P[i][j][j] = p0
        self.updates = [0] * 6
        self.err_model = [0.0] * 6
        self.err_naive = [0.0] * 6
        self.checks = [0] * 6
        self.lam = float(cfg["lambda"])
        self.p0 = float(cfg["p0"])
        self.pmax = float(cfg["pmax"])

    def update(self, i, x, y):
        P = self.P[i]
        w = self.w[i]
        px = [sum(P[r][c] * x[c] for c in range(N)) for r in range(N)]
        denom = self.lam + sum(x[r] * px[r] for r in range(N))
        if denom <= 1e-6:
            return
        e = y - sum(w[j] * x[j] for j in range(N))
        k = [px[r] / denom for r in range(N)]
        for r in range(N):
            w[r] += k[r] * e
        for r in range(N):
            for c in range(N):
                P[r][c] = (P[r][c] - k[r] * px[c]) / self.lam
        if any((not math.isfinite(P[r][r])) or P[r][r] > self.pmax for r in range(N)):
            for r in range(N):
                for c in range(N):
                    P[r][c] = 0.0
                P[r][r] = self.p0
        if any(not math.isfinite(w[r]) for r in range(N)):
            for r in range(N):
                w[r] = 0.0


def _by_dt(rec):
    m = {}
    for i, r in enumerate(rec):
        m[r["dt"]] = i
    return m


def _seg_start(rec):
    start = [0] * len(rec)
    s = 0
    for t in range(1, len(rec)):
        if (rec[t]["dt"] - rec[t - 1]["dt"]).total_seconds() > GAP_SEC:
            s = t
        start[t] = s
    return start


def _ago(by_dt, rec, seg0, t, minutes):
    target = rec[t]["dt"] - timedelta(minutes=minutes)
    j = by_dt.get(target)
    if j is None or j < seg0[t]:
        return None
    return j


def _smooth(rec, by_dt, seg0, i, t):
    v = rec[t]["real"][i]
    if v is None:
        return None
    s, n = v, 1
    for m in (1, 2):
        j = _ago(by_dt, rec, seg0, t, m)
        if j is None:
            continue
        u = rec[j]["real"][i]
        if u is None:
            continue
        s += u
        n += 1
    return s / n


def _features(rec, by_dt, seg0, cfg, i, t, base):
    sc = float(cfg["scale"][SENS[i]])
    x = [0.0] * N
    x[0] = 1.0
    x[1] = base / sc
    if cfg["use_slope5"]:
        j5 = _ago(by_dt, rec, seg0, t, 5)
        if j5 is not None:
            b5 = _smooth(rec, by_dt, seg0, i, j5)
            x[2] = ((base - b5) / sc) if b5 is not None else 0.0
    if cfg["use_slope10"]:
        j10 = _ago(by_dt, rec, seg0, t, 10)
        if j10 is not None:
            b10 = _smooth(rec, by_dt, seg0, i, j10)
            x[3] = ((base - b10) / sc) if b10 is not None else 0.0
    r = rec[t]
    if cfg["use_fan"]:
        x[4] = (r["fan"] / 3.0) if r["running"] else 0.0
    if cfg["use_bypass"]:
        x[5] = 1.0 if (r["running"] and r["bypass"]) else 0.0
    if cfg["use_clean"]:
        x[6] = 1.0 if (r["running"] and r["clean"]) else 0.0
    x[7] = 0.0  # 외기는 ailog에 없음
    if cfg["use_clock"]:
        a = 6.2831853 * (r["hour"] + r["minute"] / 60.0) / 24.0
        x[8] = math.sin(a)
        x[9] = math.cos(a)
    if cfg["use_fan_x_level"]:
        x[10] = x[4] * x[1]
    return x


def _parse_freeze(s):
    if not s:
        return None
    return datetime.strptime(str(s), "%Y-%m-%d %H:%M")


def replay(rec, cfg):
    m = Rls(cfg)
    freeze_dt = _parse_freeze(cfg.get("freeze_at"))
    warmup = int(cfg["warmup"])
    train_err = [float(cfg["train_err"][k]) for k in SENS]
    scale = [float(cfg["scale"][k]) for k in SENS]
    always = str(cfg.get("always") or "auto")
    hour_delta = bool(cfg.get("hour_delta"))
    horizon = int(cfg.get("horizon") or H_DEFAULT)
    rise_gain = cfg.get("rise_gain")
    tvoc_skip = cfg.get("tvoc_skip_train")
    by_dt = _by_dt(rec)
    seg0 = _seg_start(rec)
    pending = {}
    stats = Stats()
    hour_hist = [[[] for _ in range(6)] for _ in range(24)]
    n_upd = 0

    def median(xs):
        if not xs:
            return 0.0
        ys = sorted(xs)
        return ys[len(ys) // 2]

    for t, row in enumerate(rec):
        if t > 0 and (row["dt"] - rec[t - 1]["dt"]).total_seconds() > GAP_SEC:
            pending.clear()

        pred_dt = row["dt"] - timedelta(minutes=horizon)
        if pred_dt in pending:
            x, base, pmod, pshn, old_t = pending.pop(pred_dt)
            age = (row["dt"] - pred_dt).total_seconds()
            if abs(age - horizon * 60.0) <= VERIFY_SLACK_SEC:
                freeze = freeze_dt is not None and rec[old_t]["dt"] > freeze_dt
                accs = []
                abserr = []
                for i in range(6):
                    real = row["real"][i]
                    if real is None or base[i] is None:
                        accs.append(None)
                        abserr.append(None)
                        continue
                    err = real - pmod[i]
                    err_n = real - base[i]
                    first = m.checks[i] == 0
                    ema = float(cfg.get("err_ema", 0.98))
                    ema = min(0.999, max(0.0, ema))
                    m.err_model[i] = abs(err) if first else ema * m.err_model[i] + (1.0 - ema) * abs(err)
                    m.err_naive[i] = abs(err_n) if first else ema * m.err_naive[i] + (1.0 - ema) * abs(err_n)
                    m.checks[i] += 1
                    do_train = m.updates[i] < warmup or abs(err) > train_err[i]
                    if i == TVOC_I and tvoc_skip is not None and abs(real - base[i]) >= float(tvoc_skip):
                        do_train = False
                    if do_train and not freeze:
                        m.update(i, x[i], (real - base[i]) / scale[i])
                        m.updates[i] += 1
                        n_upd += 1
                    if hour_delta:
                        hour_hist[rec[old_t]["hour"]][i].append(real - base[i])
                    accs.append(acc_one(pshn[i], real, i))
                    abserr.append(abs(pshn[i] - real))
                used = []
                for i in range(6):
                    if accs[i] is None or base[i] is None:
                        used.append(None)
                    else:
                        used.append(abs(pshn[i] - pmod[i]) < 1e-4)
                stats.add(accs, row["hour"], row["dt"], used, abserr)

        xs, bases, pmod, pshn = [], [], [], []
        for i in range(6):
            b = _smooth(rec, by_dt, seg0, i, t)
            bases.append(b)
            if b is None:
                xs.append([0.0] * N)
                pmod.append(0.0)
                pshn.append(0.0)
                continue
            x = _features(rec, by_dt, seg0, cfg, i, t, b)
            xs.append(x)
            p = b + scale[i] * sum(m.w[i][j] * x[j] for j in range(N))
            if i != 4 and p < 0:
                p = 0.0
            if i == 5 and p > 100:
                p = 100.0
            gate = m.updates[i] >= warmup and m.err_model[i] < m.err_naive[i]
            if always == "model":
                shown = p
            elif always == "naive":
                shown = b
            elif cfg["model_gate"]:
                shown = p if gate else b
            else:
                shown = p
            if rise_gain is not None and i in (CO2_I, TVOC_I):
                j5 = _ago(by_dt, rec, seg0, t, 5)
                if j5 is not None:
                    b5 = _smooth(rec, by_dt, seg0, i, j5)
                    if b5 is not None:
                        shown = b + float(rise_gain) * (horizon / 5.0) * (b - b5)
                        if i != 4 and shown < 0:
                            shown = 0.0
            if hour_delta:
                shown = shown + median(hour_hist[row["hour"]][i])
            pmod.append(p)
            pshn.append(shown)
        pending[row["dt"]] = (xs, bases, pmod, pshn, t)
    return stats, n_upd


def device_stats(rec):
    st = Stats()
    for row in rec:
        accs = [acc_one(row["shown"][i], row["real"][i], i) for i in range(6)]
        abserr = []
        for i in range(6):
            if row["shown"][i] is None or row["real"][i] is None:
                abserr.append(None)
            else:
                abserr.append(abs(row["shown"][i] - row["real"][i]))
        st.add(accs, row["hour"], row["dt"], abserr=abserr)
    return st


def pct(v):
    return "  n/a" if v is None else f"{v:5.1f}%"


def delta_pp(a, b):
    if a is None or b is None:
        return "     —"
    d = b - a
    return f"{d:+6.1f}"


def load_tuned(path):
    if not os.path.isfile(path):
        return {}, f"(없음: {path} — 펌웨어 기본값과 동일)"
    with open(path, encoding="utf-8") as f:
        raw = json.load(f)
    return raw, path


def render(dump, rec, fw_st, tun_st, device, diffs, n_fw, n_tun, tuned_path, watching=False):
    span = f"{rec[0]['dt']}  →  {rec[-1]['dt']}   {len(rec)}분"
    lines = [
        "AI 정확도 비교  (같은 ailog, 시각 기준 예측)",
        f"덤프  {dump}",
        f"기간  {span}",
        f"조절  {tuned_path}",
        "",
        "  기기 기록 = ailog에 찍힌 화면 예측 (외기·이전 NVS 포함)",
        "  현재 재현 = 지금 펌웨어 상수로 이 로그를 처음부터 다시 학습 (외기 없음)",
        "  조절값   = ai_tuned.json 으로 같은 재현",
        "",
        f"{'':18} {'기기 기록':>10} {'현재 재현':>10} {'조절값':>10} {'조절-현재':>10}",
        f"{'전체':18} {pct(device.overall()):>10} {pct(fw_st.overall()):>10} {pct(tun_st.overall()):>10} {delta_pp(fw_st.overall(), tun_st.overall()):>10}",
        f"{'밤 0–5시':18} {pct(device.band(range(0, 6))):>10} {pct(fw_st.band(range(0, 6))):>10} {pct(tun_st.band(range(0, 6))):>10} {delta_pp(fw_st.band(range(0, 6)), tun_st.band(range(0, 6))):>10}",
        f"{'낮 8–18시':18} {pct(device.band(range(8, 19))):>10} {pct(fw_st.band(range(8, 19))):>10} {pct(tun_st.band(range(8, 19))):>10} {delta_pp(fw_st.band(range(8, 19)), tun_st.band(range(8, 19))):>10}",
    ]
    dp, fp, tp = device.per(), fw_st.per(), tun_st.per()
    for i, name in enumerate(NAME):
        lines.append(
            f"{name:18} {pct(dp[i]):>10} {pct(fp[i]):>10} {pct(tp[i]):>10} {delta_pp(fp[i], tp[i]):>10}"
        )
    lines.append("")
    lines.append("시간대  현재→조절 (다를 때만 둘 다)")
    parts = []
    fw_h, tun_h = fw_st.hour, tun_st.hour
    for h in range(24):
        a = (100.0 * fw_h[h][0] / fw_h[h][1]) if fw_h[h][1] else None
        b = (100.0 * tun_h[h][0] / tun_h[h][1]) if tun_h[h][1] else None
        if a is None and b is None:
            continue
        if a is not None and b is not None and abs(a - b) < 0.5:
            parts.append(f"{h:02d}:{a:.0f}%")
        else:
            aa = "n/a" if a is None else f"{a:.0f}%"
            bb = "n/a" if b is None else f"{b:.0f}%"
            parts.append(f"{h:02d}:{aa}→{bb}")
    lines.append("  " + "  ".join(parts[:12]))
    if len(parts) > 12:
        lines.append("  " + "  ".join(parts[12:]))
    lines.append("")
    lines.append(f"학습 횟수  현재 {n_fw}   조절 {n_tun}")
    if diffs:
        lines.append("조절한 항목:")
        for d in diffs:
            lines.append(f"  · {d}")
    else:
        lines.append("조절한 항목: 없음 (펌웨어 기본값과 같음 → 현재 재현과 조절값이 같아야 함)")
    if watching:
        lines.append("")
        lines.append("ai_tuned.json 을 저장하면 이 창이 다시 계산합니다. 종료: Ctrl+C")
    return "\n".join(lines)


def run_once(dump, tuned_path, watching=False):
    rec = parse_dump(dump)
    if len(rec) < H_DEFAULT + 5:
        raise SystemExit(f"기록이 너무 짧습니다 ({len(rec)}줄): {dump}")
    raw, label = load_tuned(tuned_path)
    cfg = merge_cfg(raw)
    fw = merge_cfg({})
    device = device_stats(rec)
    fw_st, n_fw = replay(rec, fw)
    tun_st, n_tun = replay(rec, cfg)
    return render(dump, rec, fw_st, tun_st, device, cfg_diff(cfg), n_fw, n_tun, label, watching=watching)


def mtimes(*paths):
    out = []
    for p in paths:
        try:
            out.append(os.path.getmtime(p))
        except OSError:
            out.append(0)
    return tuple(out)


def _fmt_pct(v):
    return "—" if v is None else f"{v:.1f}%"


def _fmt_mae(v, nd=1):
    return "—" if v is None else f"{v:.{nd}f}"


def _row(name, st, date):
    return (
        name,
        st.acc(date=date),
        st.acc(date=date, hours=DAY_HOURS),
        st.mae(TVOC_I, date=date, hours=DAY_HOURS),
        st.mae(CO2_I, date=date, hours=DAY_HOURS),
        st.mae(TVOC_I, date=date, hours=DAY_HOURS, exclude_spike=True),
    )


def _print_table(title, rows, with_spike_col):
    print(title)
    if with_spike_col:
        print(f"{'구분':<22} {'전체 %':>8} {'낮 %':>8} {'낮 TVOC MAE':>14} {'낮 TVOC 스파이크제외':>20} {'낮 CO2 MAE':>12}")
        print("-" * 90)
        for name, oa, day, tv, co, tv_x in rows:
            print(f"{name:<22} {_fmt_pct(oa):>8} {_fmt_pct(day):>8} {_fmt_mae(tv, 0):>14} {_fmt_mae(tv_x, 0):>20} {_fmt_mae(co, 0):>12}")
    else:
        print(f"{'구분':<22} {'전체 %':>8} {'낮 %':>8} {'낮 TVOC MAE':>14} {'낮 CO2 MAE':>12}")
        print("-" * 70)
        for name, oa, day, tv, co, _tv_x in rows:
            print(f"{name:<22} {_fmt_pct(oa):>8} {_fmt_pct(day):>8} {_fmt_mae(tv, 0):>14} {_fmt_mae(co, 0):>12}")
    print()


def run_tvoc_co2(dump):
    rec = parse_dump(dump)
    if len(rec) < 30:
        raise SystemExit(f"기록이 너무 짧습니다 ({len(rec)}줄)")
    freeze = "2026-12-16 23:59"
    d16, d17 = "2026-12-16", "2026-12-17"
    device = device_stats(rec)

    print("기기 기록 (ailog shown vs real, 시각 그대로)")
    print(f"  전체 {_fmt_pct(device.overall())}  낮 {_fmt_pct(device.acc(hours=DAY_HOURS))}  "
          f"16일 {_fmt_pct(device.day_overall(d16))}  17일 {_fmt_pct(device.day_overall(d17))}")
    print()

    def make(**over):
        c = merge_cfg({})
        c["freeze_at"] = freeze
        for k, v in over.items():
            c[k] = v
        return c

    def run(cfg):
        st, n = replay(rec, cfg)
        return st, n

    for horizon in (20, 10):
        print("=" * 90)
        print(f"예측 {horizon}분  (16일까지 학습, 17일은 가중치 고정)")
        print("=" * 90)

        fw, n_fw = run(make(horizon=horizon))
        nv, _ = run(make(horizon=horizon, always="naive"))
        tuned_raw, _ = load_tuned(DEFAULT_TUNED)
        tun_cfg = merge_cfg(tuned_raw)
        tun_cfg["freeze_at"] = freeze
        tun_cfg["horizon"] = horizon
        tun, _ = run(tun_cfg)

        note = "기기 20분 기록과 비교" if horizon == 20 else "기기 기록은 20분 예측이라 직접 비교 대상 아님"
        print(f"현재 펌웨어 재현 전체 {_fmt_pct(fw.overall())}  (기기 기록 {_fmt_pct(device.overall())}, {note})  학습 {n_fw}")
        print()

        rise_stats = {}
        for g in (0.3, 0.5, 0.8, 1.0):
            rise_stats[g], _ = run(make(horizon=horizon, rise_gain=g))
        skip_stats = {}
        for th in (200.0, 500.0, 1000.0):
            skip_stats[th], _ = run(make(horizon=horizon, tvoc_skip_train=th))

        nv16_tv = nv.mae(TVOC_I, date=d16, hours=DAY_HOURS)
        nv16_co = nv.mae(CO2_I, date=d16, hours=DAY_HOURS)

        def beats_naive_tvoc(st):
            m = st.mae(TVOC_I, date=d16, hours=DAY_HOURS)
            return m is not None and nv16_tv is not None and m < nv16_tv - 1e-9

        def beats_naive_co2(st):
            m = st.mae(CO2_I, date=d16, hours=DAY_HOURS)
            return m is not None and nv16_co is not None and m < nv16_co - 1e-9

        best_g, best_g_mae = None, None
        for g, st in rise_stats.items():
            mae = st.mae(TVOC_I, date=d16, hours=DAY_HOURS)
            if not beats_naive_tvoc(st):
                continue
            if best_g_mae is None or mae < best_g_mae:
                best_g, best_g_mae = g, mae

        best_th, best_th_mae = None, None
        for th, st in skip_stats.items():
            mae = st.mae(TVOC_I, date=d16, hours=DAY_HOURS)
            if not beats_naive_tvoc(st):
                continue
            if best_th_mae is None or mae < best_th_mae:
                best_th, best_th_mae = th, mae

        combo = None
        combo_st = None
        if best_g is not None and best_th is not None:
            combo_st, _ = run(make(horizon=horizon, rise_gain=best_g, tvoc_skip_train=best_th))
            if beats_naive_tvoc(combo_st):
                combo = (best_g, best_th)

        # pick one "개선안" for the main table: lowest 16th day TVOC MAE among those beating naive
        named = [("상승 g=" + str(g), st) for g, st in rise_stats.items()]
        named += [("TVOC급변제외 " + str(int(th)), st) for th, st in skip_stats.items()]
        if combo_st is not None and combo is not None:
            named.append((f"상승g={combo[0]}+급변{int(combo[1])}", combo_st))

        improvement = None
        for name, st in named:
            if not beats_naive_tvoc(st) and not beats_naive_co2(st):
                continue
            tv = st.mae(TVOC_I, date=d16, hours=DAY_HOURS)
            if improvement is None or (tv is not None and tv < improvement[2]):
                improvement = (name, st, tv)

        def pack(label, st):
            return [_row(label, st, d16), _row(label, st, d17)]

        rows16 = [_row("현재 펌웨어", fw, d16), _row("변화 없음", nv, d16), _row("참고:기울기·시계끔", tun, d16)]
        rows17 = [_row("현재 펌웨어", fw, d17), _row("변화 없음", nv, d17), _row("참고:기울기·시계끔", tun, d17)]
        if improvement:
            rows16.append(_row("개선안 " + improvement[0], improvement[1], d16))
            rows17.append(_row("개선안 " + improvement[0], improvement[1], d17))

        _print_table(f"조절날 16일  (horizon {horizon}분)", rows16, with_spike_col=False)
        _print_table(f"확인날 17일  (horizon {horizon}분, TVOC 08:50–09:23 스파이크 포함/제외)", rows17, with_spike_col=True)

        print("16일 낮 후보 (변화 없음보다 TVOC MAE가 작아야 개선)")
        print(f"  변화 없음 TVOC MAE={_fmt_mae(nv16_tv, 0)}  CO2 MAE={_fmt_mae(nv16_co, 0)}")
        for g, st in rise_stats.items():
            mark = " 채택후보" if beats_naive_tvoc(st) else " 유지보다 못함"
            print(f"  상승 g={g}: TVOC {_fmt_mae(st.mae(TVOC_I, date=d16, hours=DAY_HOURS), 0)} "
                  f"CO2 {_fmt_mae(st.mae(CO2_I, date=d16, hours=DAY_HOURS), 0)}{mark}")
        for th, st in skip_stats.items():
            mark = " 채택후보" if beats_naive_tvoc(st) else " 유지보다 못함"
            print(f"  TVOC급변제외 {int(th)}: TVOC {_fmt_mae(st.mae(TVOC_I, date=d16, hours=DAY_HOURS), 0)} "
                  f"CO2 {_fmt_mae(st.mae(CO2_I, date=d16, hours=DAY_HOURS), 0)}{mark}")
        if combo is not None:
            mark = " 채택후보" if beats_naive_tvoc(combo_st) else " 유지보다 못함"
            print(f"  조합 g={combo[0]} skip={int(combo[1])}: "
                  f"TVOC {_fmt_mae(combo_st.mae(TVOC_I, date=d16, hours=DAY_HOURS), 0)}{mark}")

        if improvement:
            st = improvement[1]
            tv16 = st.mae(TVOC_I, date=d16, hours=DAY_HOURS)
            tv17 = st.mae(TVOC_I, date=d17, hours=DAY_HOURS)
            nv17 = nv.mae(TVOC_I, date=d17, hours=DAY_HOURS)
            co17 = st.mae(CO2_I, date=d17, hours=DAY_HOURS)
            nvco17 = nv.mae(CO2_I, date=d17, hours=DAY_HOURS)
            ok16 = beats_naive_tvoc(st) or beats_naive_co2(st)
            ok17_tv = tv17 is not None and nv17 is not None and tv17 < nv17 - 1e-9
            ok17_co = co17 is not None and nvco17 is not None and co17 < nvco17 - 1e-9
            print()
            if not ok16:
                print("판정: 16일에서 변화 없음보다 낫지 않아 개선안이 아니다.")
            elif not ok17_tv and not ok17_co:
                print(f"판정: 16일에서는 '{improvement[0]}' 이 유지보다 나았지만, 17일 확인에서는 "
                      f"TVOC {_fmt_mae(tv17, 0)} vs 유지 {_fmt_mae(nv17, 0)}, "
                      f"CO2 {_fmt_mae(co17, 0)} vs 유지 {_fmt_mae(nvco17, 0)} 로 좋아지지 않았다.")
            else:
                bits = []
                if ok17_tv:
                    bits.append("TVOC")
                if ok17_co:
                    bits.append("CO2")
                print(f"판정: '{improvement[0]}' 이 17일 확인에서 유지보다 나은 항목: {', '.join(bits)}.")
        else:
            print()
            print("판정: 16일 낮에서 변화 없음보다 TVOC·CO2 MAE가 작은 후보가 없다.")
        print()


def main():
    ap = argparse.ArgumentParser(description="현재 펌웨어 AI vs ai_tuned.json 정확도 비교")
    ap.add_argument("dump", nargs="?", default=DEFAULT_DUMP, help="ailog CSV/덤프")
    ap.add_argument("--tuned", default=DEFAULT_TUNED, help="조절값 JSON")
    ap.add_argument("--watch", action="store_true", help="json/덤프가 바뀌면 다시 계산")
    ap.add_argument("--tvoc-co2", action="store_true", help="TVOC·CO2 10/20분, 16일 조절 17일 확인 표")
    args = ap.parse_args()
    dump = os.path.abspath(args.dump)
    tuned = os.path.abspath(args.tuned)
    if not os.path.isfile(dump):
        raise SystemExit(f"덤프가 없습니다: {dump}\n보드에서 ailog 를 받아 이 경로에 두거나 경로를 넘기세요.")
    if args.tvoc_co2:
        run_tvoc_co2(dump)
        return
    if not os.path.isfile(tuned):
        os.makedirs(os.path.dirname(tuned) or ".", exist_ok=True)
        skip = {"pmax"}
        blob = {k: v for k, v in FIRMWARE.items() if k not in skip}
        blob["_설명"] = ""
        with open(tuned, "w", encoding="utf-8") as f:
            json.dump(blob, f, ensure_ascii=False, indent=2)
            f.write("\n")
        print(f"기본 조절 파일을 만들었습니다: {tuned}", file=sys.stderr)

    def show():
        try:
            text = run_once(dump, tuned, watching=args.watch)
        except json.JSONDecodeError as e:
            text = f"ai_tuned.json JSON 오류: {e}\n저장이 끝나면 다시 읽습니다."
        except Exception as e:
            text = f"오류: {type(e).__name__}: {e}"
        if args.watch:
            os.system("cls" if os.name == "nt" else "clear")
        print(text)
        sys.stdout.flush()

    show()
    if not args.watch:
        return
    last = mtimes(dump, tuned)
    while True:
        time.sleep(0.4)
        now = mtimes(dump, tuned)
        if now != last:
            last = now
            time.sleep(0.15)  # 저장 중간 읽기 방지
            show()


if __name__ == "__main__":
    main()
