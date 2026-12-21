"""실내 실제 / AI 예측 / 비교 예측(상승 0.3) 겹쳐 보기.

펌웨어는 건드리지 않습니다. ailog 를 읽어 HTML 하나를 만듭니다 (인터넷 없이 열림).

  python tools/ai_rise_compare.py
  python tools/ai_rise_compare.py 경로/ailog.txt
  더블클릭: tools/ai_rise_compare.cmd
"""
from __future__ import annotations

import csv
import json
import os
import statistics
import sys
import webbrowser
from datetime import datetime
from html import escape

HERE = os.path.dirname(os.path.abspath(__file__))
DEFAULT_DUMP = os.path.join(HERE, "ui_preview", "out", "ailog_dump.txt")
OUT_HTML = os.path.join(HERE, "ui_preview", "out", "ai_rise_compare.html")

HORIZON_20 = 20
HORIZON_10 = 10
RISE_GAIN = 0.3
RISE_SPAN = 5
JUNK = ("[SEN]", "[PLC]", "[AI]", "I (")
N_FIELDS = 31  # AILOG + seq ... rh_real (32번째 ac 칸은 있어도 무시)
# key, 화면 이름, 단위, 소수, ±10% 바닥값 (0이면 실제값만)
SENSORS = (
    ("co2", "CO2", "ppm", 0, 0),
    ("pm25", "PM2.5", "㎍/㎥", 1, 10),
    ("pm10", "PM10", "㎍/㎥", 1, 15),
    ("tvoc", "TVOC", "㎍/㎥", 0, 0),
)
PM_KEYS = ("pm25", "pm10")
PM_REAL_MAX = 500  # 실제가 이보다 크거나 0 미만이면 센서 오류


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
    recs = []
    n_trunc = 0
    with open(path, encoding="utf-8", errors="replace") as f:
        for raw in f:
            if not raw.startswith("AILOG,") or raw.startswith("AILOG,seq"):
                continue
            cut = len(raw)
            junk = False
            for mark in JUNK:
                i = raw.find(mark)
                if i >= 0:
                    cut = min(cut, i)
                    junk = True
            line = raw[:cut].rstrip(", \t\r\n")
            parts = next(csv.reader([line]))
            if junk or len(parts) < N_FIELDS:
                n_trunc += 1
            while len(parts) < N_FIELDS:
                parts.append("")
            try:
                seq = int(float(parts[1]))
            except ValueError:
                continue
            try:
                dt = datetime.strptime(parts[2].strip(), "%Y-%m-%d %H:%M")
            except ValueError:
                continue
            try:
                up = int(float(parts[3])) if str(parts[3]).strip() else None
            except ValueError:
                up = None
            recs.append({
                "seq": seq,
                "dt": dt,
                "up": up,
                "co2_pred": fnum(parts[7]),
                "co2_nochange": fnum(parts[9]),
                "co2_real": fnum(parts[10]),
                "pm25_pred": fnum(parts[11]),
                "pm25_nochange": fnum(parts[13]),
                "pm25_real": fnum(parts[14]),
                "pm10_pred": fnum(parts[15]),
                "pm10_nochange": fnum(parts[17]),
                "pm10_real": fnum(parts[18]),
                "tvoc_pred": fnum(parts[19]),
                "tvoc_nochange": fnum(parts[21]),
                "tvoc_real": fnum(parts[22]),
            })
    return recs, n_trunc


def split_runs(recs):
    runs = []
    cur = []
    prev_up = None
    n_restart = 0
    for r in recs:
        if r["up"] is not None and prev_up is not None and r["up"] < prev_up:
            n_restart += 1
            if cur:
                runs.append(cur)
            cur = []
        cur.append(r)
        if r["up"] is not None:
            prev_up = r["up"]
    if cur:
        runs.append(cur)
    return runs, n_restart


def index_run(run):
    by = {}
    for i, r in enumerate(run):
        if r["up"] is not None:
            by[r["up"]] = i
    return by


def find_up(run, by, u):
    if u is None:
        return None
    for cand in (u, u - 1, u + 1):
        i = by.get(cand)
        if i is not None:
            return run[i]
    return None


def now_val(run, by, rec, key_real):
    if rec is None or rec["up"] is None:
        return None
    vals = []
    for du in (0, 1, 2):
        src = find_up(run, by, rec["up"] - du)
        if src is None:
            continue
        v = src[key_real]
        if v is not None:
            vals.append(v)
    if not vals:
        return None
    return sum(vals) / len(vals)


def compare_at(run, by, rec, key_real, horizon):
    """비교 예측을 '이 기록이 가리키는 시각'에 놓기: horizon분 전 가동 칸에서 계산."""
    if rec["up"] is None:
        return None, None
    src = find_up(run, by, rec["up"] - horizon)
    if src is None:
        return None, None
    n0 = now_val(run, by, src, key_real)
    src5 = find_up(run, by, src["up"] - RISE_SPAN)
    n5 = now_val(run, by, src5, key_real) if src5 is not None else None
    if n0 is None or n5 is None:
        return None, n0
    pred = n0 + RISE_GAIN * (horizon / RISE_SPAN) * (n0 - n5)
    if pred < 0:
        pred = 0.0
    return pred, n0


def daytime(dt):
    return 8 <= dt.hour <= 18


def mae_med(pairs):
    if not pairs:
        return None, None
    abserr = [abs(a - b) for a, b in pairs]
    mean = sum(abserr) / len(abserr)
    med = statistics.median(abserr)
    return mean, med


def pct_within_10(pairs, floor=0):
    """|예측-실제| <= 0.1 * |실제|. 실제 0이면 예측도 0일 때만.
    floor>0 이면 분모는 max(|실제|, floor) (PM 펌웨어 바닥값)."""
    if not pairs:
        return None
    n = 0
    for pred, real in pairs:
        if floor:
            den = max(abs(real), floor)
            if abs(pred - real) <= 0.1 * den:
                n += 1
        elif real == 0:
            if pred == 0:
                n += 1
        elif abs(pred - real) <= 0.1 * abs(real):
            n += 1
    return 100.0 * n / len(pairs)


def build(recs, runs):
    bys = [index_run(run) for run in runs]
    owner = {}
    for ri, run in enumerate(runs):
        for rec in run:
            owner[id(rec)] = (run, bys[ri])

    rows = []
    now_vs_nc = []
    n_bad = {k: 0 for k in PM_KEYS}
    for rec in recs:
        run, by = owner[id(rec)]
        if rec["up"] is not None:
            src = find_up(run, by, rec["up"] - HORIZON_20)
            n_at_src = now_val(run, by, src, "co2_real") if src is not None else None
            if n_at_src is not None and rec["co2_nochange"] is not None:
                now_vs_nc.append(abs(n_at_src - rec["co2_nochange"]))
        row = {"dt": rec["dt"]}
        for sen, _, _, _, _ in SENSORS:
            cmp20, nv20 = compare_at(run, by, rec, f"{sen}_real", HORIZON_20)
            cmp10, nv10 = compare_at(run, by, rec, f"{sen}_real", HORIZON_10)
            real = rec[f"{sen}_real"]
            ai = rec[f"{sen}_pred"]
            if sen in n_bad and real is not None and (real < 0 or real > PM_REAL_MAX):
                n_bad[sen] += 1
                real = ai = cmp20 = nv20 = cmp10 = nv10 = None
            row[f"{sen}_real"] = real
            row[f"{sen}_ai"] = ai
            row[f"{sen}_cmp"] = cmp20
            row[f"{sen}_nv"] = nv20
            row[f"{sen}_cmp10"] = cmp10
            row[f"{sen}_nv10"] = nv10
        rows.append(row)

    t0 = recs[0]["dt"]

    def minutes(dt):
        return int((dt - t0).total_seconds() // 60)

    dates = []
    for r in recs:
        d = r["dt"].strftime("%Y-%m-%d")
        if d not in dates:
            dates.append(d)

    def table_block(name, subset):
        out = {"name": name}
        for sen, _, unit, _, floor in SENSORS:
            triples = []
            for row in subset:
                real = row[f"{sen}_real"]
                ai = row[f"{sen}_ai"]
                cmp = row[f"{sen}_cmp"]
                nv = row[f"{sen}_nv"]
                cmp10 = row[f"{sen}_cmp10"]
                nv10 = row[f"{sen}_nv10"]
                if None in (real, ai, cmp, nv, cmp10, nv10):
                    continue
                triples.append((real, ai, cmp, nv, cmp10, nv10))
            n = len(triples)
            def col(j):
                return mae_med([(t[j], t[0]) for t in triples])

            def hit(j):
                return pct_within_10([(t[j], t[0]) for t in triples], floor)

            ai_m, ai_d = col(1)
            cmp_m, cmp_d = col(2)
            nv_m, nv_d = col(3)
            c10_m, c10_d = col(4)
            n10_m, n10_d = col(5)
            out[sen] = {
                "n": n,
                "ai_mae": ai_m,
                "cmp_mae": cmp_m,
                "nv_mae": nv_m,
                "cmp10_mae": c10_m,
                "nv10_mae": n10_m,
                "ai_med": ai_d,
                "cmp_med": cmp_d,
                "nv_med": nv_d,
                "cmp10_med": c10_d,
                "nv10_med": n10_d,
                "ai_hit": hit(1),
                "cmp_hit": hit(2),
                "nv_hit": hit(3),
                "cmp10_hit": hit(4),
                "nv10_hit": hit(5),
                "unit": unit,
            }
        return out

    table = [table_block("전체", rows)]
    for d in dates:
        day_rows = [r for r in rows if r["dt"].strftime("%Y-%m-%d") == d and daytime(r["dt"])]
        blk = table_block(d[5:] + " 낮", day_rows)
        if any(blk[sen]["n"] for sen, *_ in SENSORS):
            table.append(blk)

    data = {
        "t0": t0.strftime("%Y-%m-%dT%H:%M:00"),
        "m": [minutes(r["dt"]) for r in rows],
        "dates": dates,
        "last_m": minutes(recs[-1]["dt"]),
        "table": table,
        "n_bad": n_bad,
    }
    for sen, *_ in SENSORS:
        data[sen] = {
            "real": [r[f"{sen}_real"] for r in rows],
            "ai": [r[f"{sen}_ai"] for r in rows],
            "cmp": [r[f"{sen}_cmp"] for r in rows],
            "nv": [r[f"{sen}_nv"] for r in rows],
            "cmp10": [r[f"{sen}_cmp10"] for r in rows],
            "nv10": [r[f"{sen}_nv10"] for r in rows],
        }
    mean_nc = (sum(now_vs_nc) / len(now_vs_nc)) if now_vs_nc else None
    return data, mean_nc, len(now_vs_nc)


def fmt_err(v, nd):
    if v is None:
        return "—"
    if nd == 0:
        return f"{v:.0f}"
    return f"{v:.1f}"


def fmt_pct(v):
    if v is None:
        return "—"
    return f"{v:.0f}%"


def html_table(table, n_bad):
    parts = []
    for sen, title, unit, nd, floor in SENSORS:
        parts.append(f"<h2>{escape(title)} ({escape(unit)}) 오차</h2>")
        if floor:
            parts.append(
                f'<p class="sub">AI(20분)·비교 20분·20분 변화 없음·비교 10분(비교용)·10분 변화 없음(비교용)이 '
                f"<b>모두 있는 같은 분</b>만. ±10%는 |예측−실제| ≤ 0.1 × max(실제, {floor}) 입니다 "
                f"(펌웨어와 같은 바닥값). 실제가 0보다 작거나 {PM_REAL_MAX}을 넘으면 센서 오류로 그 분은 빼 "
                f"{n_bad.get(sen, 0)}개.</p>"
            )
        else:
            parts.append(
                '<p class="sub">AI(20분)·비교 20분·20분 변화 없음·비교 10분(비교용)·10분 변화 없음(비교용)이 '
                "<b>모두 있는 같은 분</b>만. ±10%는 |예측−실제| ≤ 실제의 10%인 비율입니다.</p>"
            )
        parts.append('<div class="tw"><table><tr>'
                     "<th>구간</th><th>비교한 분</th>"
                     "<th>AI 평균</th><th>비교 20분 평균</th><th>변화 없음 평균</th>"
                     "<th>비교 10분 평균 (비교용)</th><th>10분 변화 없음 평균 (비교용)</th>"
                     "<th>AI 중앙값</th><th>비교 20분 중앙값</th><th>변화 없음 중앙값</th>"
                     "<th>비교 10분 중앙값 (비교용)</th><th>10분 변화 없음 중앙값 (비교용)</th>"
                     "<th>AI ±10%</th><th>비교 20분 ±10%</th><th>변화 없음 ±10%</th>"
                     "<th>비교 10분 ±10% (비교용)</th><th>10분 변화 없음 ±10% (비교용)</th></tr>")
        for blk in table:
            s = blk[sen]
            parts.append(
                "<tr>"
                f"<td>{escape(blk['name'])}</td>"
                f"<td class=\"num\">{s['n']}</td>"
                f"<td class=\"num\">{fmt_err(s['ai_mae'], nd)}</td>"
                f"<td class=\"num\">{fmt_err(s['cmp_mae'], nd)}</td>"
                f"<td class=\"num\">{fmt_err(s['nv_mae'], nd)}</td>"
                f"<td class=\"num\">{fmt_err(s['cmp10_mae'], nd)}</td>"
                f"<td class=\"num\">{fmt_err(s['nv10_mae'], nd)}</td>"
                f"<td class=\"num\">{fmt_err(s['ai_med'], nd)}</td>"
                f"<td class=\"num\">{fmt_err(s['cmp_med'], nd)}</td>"
                f"<td class=\"num\">{fmt_err(s['nv_med'], nd)}</td>"
                f"<td class=\"num\">{fmt_err(s['cmp10_med'], nd)}</td>"
                f"<td class=\"num\">{fmt_err(s['nv10_med'], nd)}</td>"
                f"<td class=\"num\">{fmt_pct(s['ai_hit'])}</td>"
                f"<td class=\"num\">{fmt_pct(s['cmp_hit'])}</td>"
                f"<td class=\"num\">{fmt_pct(s['nv_hit'])}</td>"
                f"<td class=\"num\">{fmt_pct(s['cmp10_hit'])}</td>"
                f"<td class=\"num\">{fmt_pct(s['nv10_hit'])}</td>"
                "</tr>"
            )
        parts.append("</table></div>")
    return "\n".join(parts)


def write_html(path, data, span, n_rec, n_restart, n_trunc, mean_nc, updated, last_rec):
    payload = json.dumps(data, ensure_ascii=False)
    nc = "없음" if mean_nc is None else f"{mean_nc:.3f} ppm ({'1 ppm 미만' if mean_nc < 1 else '1 ppm 이상 — 시각 맞추기를 다시 볼 것'})"
    doc = """<!doctype html>
<html lang="ko"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>실내 실제 / AI 예측 / 비교 예측 (상승 0.3)</title>
<style>
:root{color-scheme:light;--bg:#f7f7f5;--s:#fff;--t1:#191919;--t2:#666;--line:#e4e4e1;--band:#f1f1ee;--c1:#257de0;--c2:#f47230;--c3:#00b894;--c4:#7c5cbf}
@media (prefers-color-scheme:dark){:root{color-scheme:dark;--bg:#111;--s:#191919;--t1:#efefef;--t2:#9c9c9c;--line:#333;--band:#222;--c1:#338ced;--c2:#e76624;--c3:#00a888;--c4:#9b7ee8}}
*{box-sizing:border-box}
body{margin:0;background:var(--bg);color:var(--t1);font:16px/1.6 "Pretendard","Malgun Gothic",system-ui,sans-serif;word-break:keep-all}
main{max-width:1040px;margin:0 auto;padding:28px 16px 56px}
h1{font-size:26px;line-height:1.3;margin:0 0 6px}h2{font-size:19px;margin:18px 0 4px}
p{margin:0 0 12px;max-width:860px}.sub{color:var(--t2);font-size:14px}
section{background:var(--s);border:1px solid var(--line);border-radius:10px;padding:18px;margin-top:18px}
.ctl{display:flex;flex-wrap:wrap;gap:8px 18px;align-items:center;margin:12px 0}
.seg{display:inline-flex;flex-wrap:wrap;border:1px solid var(--line);border-radius:8px;overflow:hidden}
.seg button{font:inherit;font-size:14px;min-height:36px;padding:4px 13px;border:0;background:transparent;color:var(--t2);cursor:pointer}
.seg button[aria-pressed=true]{background:var(--t1);color:var(--s)}
.lg{display:flex;flex-wrap:wrap;gap:4px 18px;font-size:14px}
.lg label{display:inline-flex;align-items:center;gap:7px;min-height:32px;cursor:pointer}
.k{width:20px;height:0;border-top:3px solid}
.kf{width:20px;height:0;border-top:3px solid;opacity:.35}
.stats{display:flex;flex-wrap:wrap;gap:6px 34px;margin:4px 0 8px}.stats b{display:block;font-size:22px;line-height:1.3;font-variant-numeric:tabular-nums}.stats span{font-size:13px;color:var(--t2)}
#plot{position:relative;outline-offset:3px;overscroll-behavior:contain;touch-action:none;user-select:none}svg{display:block;width:100%}svg text{fill:var(--t2);font-size:12px;font-family:inherit}
#tip{position:absolute;top:8px;pointer-events:none;background:var(--s);border:1px solid var(--line);border-radius:8px;padding:8px 11px;font-size:13px;line-height:1.55;box-shadow:0 3px 12px #0002;display:none;white-space:nowrap}
#tip b{font-variant-numeric:tabular-nums}#tip i{display:inline-block;width:14px;border-top:3px solid;margin-right:7px;vertical-align:middle}
.tw{overflow-x:auto}table{border-collapse:collapse;width:100%;font-size:14px}th,td{text-align:left;padding:8px 10px;border-bottom:1px solid var(--line);vertical-align:top}th{color:var(--t2);font-weight:600}td.num{font-variant-numeric:tabular-nums;white-space:nowrap}
@media(max-width:620px){h1{font-size:22px}}
</style></head><body><main>
<h1>실내 실제를 기준으로 예측 오차를 봅니다</h1>
<p class="sub">마지막 갱신 시각 __UPDATED__ · 마지막 기록 시각 __LASTREC__</p>
<p class="sub">__SPAN__. 가운데 선이 그 시각의 실내 측정값(0)입니다. 주황은 기기 20분 AI, 초록은 비교 20분, 보라는 비교 10분(비교용)입니다.</p>
<section aria-labelledby="h1a"><h2 id="h1a">실내 실제 기준 오차</h2>
<p class="sub">숫자(ppm, ㎍/㎥) 축이 아니라 <b>실내 실제와의 차이</b>입니다. 선이 가운데에 붙어 있을수록 잘 맞힌 것입니다.</p>
<div class="ctl">
<div class="seg" id="rng" role="group" aria-label="기간"></div>
<div class="seg" id="sen" role="group" aria-label="항목"></div>
<div class="seg" id="daytog" role="group" aria-label="낮만"></div>
</div>
<div class="lg" id="lg"></div><div class="stats" id="stats" aria-live="polite"></div>
<div id="plot" tabindex="0" role="img" aria-label="실내 실제를 0으로 둔 예측 오차 그래프. 좌우 화살표로 시각을 옮깁니다."><svg id="svg"></svg><div id="tip"></div></div>
<p class="sub" id="note" style="margin-top:10px"></p>
</section>
<section aria-labelledby="h2a"><h2 id="h2a" class="vh" style="position:absolute;left:-9999px">오차 표</h2>
__TABLE__
<p class="sub">읽은 기록 __NREC__개, 재시작 __NREST__번, 잘린 줄 __NTRUNC__개. CO2 지금값(t)과 기록 co2_nochange 평균 차이 __NC__.</p>
</section>
</main><script>
const D=__DATA__;
const $=q=>document.querySelector(q),NS="http://www.w3.org/2000/svg",T0=new Date(D.t0).getTime();
const U={co2:["CO2","ppm",0],pm25:["PM2.5","㎍/㎥",1],pm10:["PM10","㎍/㎥",1],tvoc:["TVOC","㎍/㎥",0]};
const at=s=>Math.round((new Date(s).getTime()-T0)/6e4);
const R={};
R.all=["전체",0,D.last_m];
D.dates.forEach(d=>{R[d]=[d.slice(5),at(d+"T00:00:00"),at(d+"T23:59:00")]});
const st={r:"all",s:"co2",real:true,ai:true,cmp:true,cmp10:true,day:true,clip:true};let hov=null,G=null,zoom={z:1,key:""},drag=null;
const ZMAX=12,DAY_GAP=24;
const hm=m=>{const d=new Date(T0+m*6e4);return String(d.getHours()).padStart(2,"0")+":"+String(d.getMinutes()).padStart(2,"0")};
const day=m=>{const d=new Date(T0+m*6e4);return (d.getMonth()+1)+"/"+d.getDate()};
const isDay=m=>{const h=new Date(T0+m*6e4).getHours();return h>=8&&h<=18};
const f=(v,x)=>v==null?"-":v.toLocaleString("ko-KR",{minimumFractionDigits:x??U[st.s][2],maximumFractionDigits:x??U[st.s][2]});
function el(p,n,a,t){const e=document.createElementNS(NS,n);for(const k in a)e.setAttribute(k,a[k]);if(t!=null)e.textContent=t;p.appendChild(e);return e}
function seg(id,o,key){const b=$(id);for(const k in o){const x=document.createElement("button");x.textContent=o[k][0];x.dataset.k=k;x.onclick=()=>{st[key]=k;hov=null;draw()};b.appendChild(x)}}
seg("#rng",R,"r");seg("#sen",U,"s");
{const x=document.createElement("button");x.textContent="낮만 (8:00~18:59)";x.onclick=()=>{st.day=!st.day;hov=null;draw()};$("#daytog").appendChild(x)}
const GAP=D.m.some((m,i)=>i&&m-D.m[i-1]>2);
function legend(){const L=$("#lg");L.textContent="";
 [["real","실내 실제 (0)","--c1"],["ai","AI 오차 (20분)","--c2"],["cmp","비교 예측 오차 (20분)","--c3"],["cmp10","비교 예측 오차 (10분, 비교용)","--c4"]].forEach(([k,n,c])=>{
  const l=document.createElement("label"),i=document.createElement("input"),s=document.createElement("span");
  i.type="checkbox";i.checked=st[k];i.onchange=()=>{st[k]=i.checked;draw()};
  s.className="k";s.style.borderColor=`var(${c})`;l.append(i,s,n);L.append(l);});
 if(st.ai){const l=document.createElement("label"),s=document.createElement("span");s.className="kf";s.style.borderColor="var(--c2)";l.append(s,"옅은 주황: 재시작 직후 (비교 없음)");L.append(l)}
 if(GAP){const l=document.createElement("label"),s=document.createElement("span");s.className="k";s.style.cssText="border-top:3px dotted var(--t2)";l.append(s,"점선: 기록 없음 (기기 재시작)");L.append(l)}
 if(st.s==="tvoc"){const l=document.createElement("label"),i=document.createElement("input");
  i.type="checkbox";i.checked=st.clip;i.onchange=()=>{st.clip=i.checked;draw()};
  l.append(i,"급등 구간은 잘라서 보기");L.append(l)}}
function path(xs,ys,X,Y,gap){let d="",p=null;for(let i=0;i<xs.length;i++){if(ys[i]==null){p=null;continue}d+=(p==null||xs[i]-p>gap?"M":"L")+X(xs[i]).toFixed(1)+" "+Y(ys[i]).toFixed(1);p=xs[i]}return d}
function bridge(xs,ys,X,Y,gap,maxg){let d="",p=-1;maxg=maxg??90;for(let i=0;i<xs.length;i++){if(ys[i]==null)continue;if(p>=0&&xs[i]-xs[p]>gap&&xs[i]-xs[p]<=maxg)d+="M"+X(xs[p]).toFixed(1)+" "+Y(ys[p]).toFixed(1)+"L"+X(xs[i]).toFixed(1)+" "+Y(ys[i]).toFixed(1);p=i}return d}
function ticks(a,b){const r=(b-a)/5,p=10**Math.floor(Math.log10(r)||0),s=[1,2,5,10].map(x=>x*p).find(x=>x>=r)||p;const o=[];for(let v=Math.ceil(a/s)*s;v<=b+1e-9;v+=s)o.push(+v.toFixed(6));return o}
function daySpans(lo,hi){if(!st.day)return[[lo,hi]];const o=[];D.dates.forEach(d=>{const p=Math.max(lo,at(d+"T08:00:00")),q=Math.min(hi,at(d+"T18:59:00"));if(q>p)o.push([p,q])});return o.length?o:[[lo,hi]]}
function makePack(spans){const acc=[];let total=0;spans.forEach(([a,b],i)=>{if(i)total+=DAY_GAP;acc.push({a,b,p0:total,len:b-a});total+=b-a});if(total<1)total=1;
 function pack(m){for(let i=0;i<acc.length;i++){const s=acc[i];if(m<s.a)return s.p0;if(m<=s.b)return s.p0+(m-s.a)}return total}
 function unpack(p){p=Math.max(0,Math.min(total,p));for(const s of acc){if(p<=s.p0+s.len+1e-9)return s.a+Math.max(0,p-s.p0)}return acc[acc.length-1].b}
 return{total,pack,unpack,acc}}
function clockMarksPacked(pk,pA,pB){const span=pB-pA,step=span<=90?15:span<=240?30:span<=480?60:st.day?180:360,o=[];
 for(const s of pk.acc){let m=Math.floor(s.a);while(m<=s.b){const d=new Date(T0+m*6e4),mi=d.getMinutes(),h=d.getHours();
  const hit=step>=360?(mi===0&&[0,6,12,18].includes(h)):step>=180?(mi===0&&(st.day?[8,12,18]:[0,6,12,18]).includes(h)):step>=60?mi===0:step>=30?(mi===0||mi===30):mi%15===0;
  const p=pk.pack(m);if(hit&&p>=pA-0.5&&p<=pB+0.5)o.push(m);if(hit){m+=step;continue}m++}}return o}
function arrows(s,xs,es,X,hi,mt,H,mb,c){let i=0;while(i<xs.length){if(es[i]==null||Math.abs(es[i])<=hi){i++;continue}let j=i,pk=i;while(j<xs.length&&es[j]!=null&&Math.abs(es[j])>hi){if(Math.abs(es[j])>Math.abs(es[pk]))pk=j;j++}
  const x=X(xs[pk]),up=es[pk]>0,y=up?mt+1:H-mb-1,y2=up?mt+12:H-mb-12;
  el(s,"path",{d:`M${x.toFixed(1)} ${y} L${(x-6).toFixed(1)} ${y2} L${(x+6).toFixed(1)} ${y2} Z`,fill:`var(${c})`});i=j}}
function draw(){
 document.querySelectorAll("#rng button").forEach(b=>b.setAttribute("aria-pressed",b.dataset.k===st.r));
 document.querySelectorAll("#sen button").forEach(b=>b.setAttribute("aria-pressed",b.dataset.k===st.s));
 $("#daytog button").setAttribute("aria-pressed",st.day?"true":"false");legend();
 const [,a0,b0]=R[st.r];let baseA=a0,baseB=b0;if(baseB<=baseA)baseB=baseA+1;
 const zkey=st.r+"|"+(st.day?1:0);if(zoom.key!==zkey)zoom={z:1,key:zkey};
 const pk=makePack(daySpans(baseA,baseB));
 let pA=0,pB=pk.total;
 if(zoom.z>1&&zoom.pa!=null){pA=Math.max(0,zoom.pa);pB=Math.min(pk.total,zoom.pb);if(pB-pA<1){pA=0;pB=pk.total;zoom.z=1}}
 const S=D[st.s],inR=m=>m>=baseA&&m<=baseB&&(!st.day||isDay(m));
 const ixStat=D.m.map((m,i)=>i).filter(i=>inR(D.m[i]));
 const ix=D.m.map((m,i)=>i).filter(i=>{const m=D.m[i];if(!inR(m))return false;const p=pk.pack(m);return p>=pA&&p<=pB});
 const xs=ix.map(i=>D.m[i]),re=ix.map(i=>S.real[i]),ai=ix.map(i=>S.ai[i]),cm=ix.map(i=>S.cmp[i]),nv=ix.map(i=>S.nv[i]),c10=ix.map(i=>S.cmp10[i]),n10=ix.map(i=>S.nv10[i]);
 const err=(p,r)=>p==null||r==null?null:p-r;
 const ea=ix.map((_,i)=>err(ai[i],re[i])),ec=ix.map((_,i)=>err(cm[i],re[i])),e10=ix.map((_,i)=>err(c10[i],re[i]));
 const eaOk=ea.map((v,i)=>cm[i]!=null?v:null),eaWarm=ea.map((v,i)=>cm[i]==null?v:null);
 let v=[];if(st.ai)v.push(...ea);if(st.cmp)v.push(...ec);if(st.cmp10)v.push(...e10);v=v.filter(x=>x!=null);if(!v.length)v=[-1,1];
 const clipTvoc=st.s==="tvoc"&&st.clip,clipPm=st.s==="pm25"||st.s==="pm10";
 let hi;
 if(clipTvoc)hi=500;
 else{let src=clipPm?v.filter(x=>Math.abs(x)<=100):v;if(!src.length)src=[1];hi=Math.max(...src.map(Math.abs),1)*1.08}
 let lo=-hi;
 const s=$("#svg"),W=$("#plot").clientWidth||800,H=W<560?300:380,ml=62,mr=14,mt=26,mb=48;s.textContent="";s.setAttribute("height",H);s.setAttribute("viewBox",`0 0 ${W} ${H}`);
 const X=m=>ml+(pk.pack(m)-pA)/Math.max(pB-pA,1e-6)*(W-ml-mr),Y=q=>mt+(hi-q)/(hi-lo)*(H-mt-mb);
 const cp=el(s,"clipPath",{id:"pc"});el(cp,"rect",{x:ml,y:mt,width:W-ml-mr,height:H-mt-mb});
 D.dates.forEach(d=>{const p=Math.max(baseA,at(d+"T08:00:00")),q=Math.min(baseB,at(d+"T18:59:00"));if(q<=p)return;const x1=X(p),x2=X(q),L=Math.max(x1,ml),Rgt=Math.min(x2,W-mr);if(Rgt>L)el(s,"rect",{x:L,y:mt,width:Rgt-L,height:H-mt-mb,fill:"var(--band)"})});
 if(st.day)pk.acc.forEach((sp,i)=>{if(!i)return;const gx=ml+(sp.p0-DAY_GAP/2-pA)/Math.max(pB-pA,1e-6)*(W-ml-mr);if(gx>ml&&gx<W-mr)el(s,"line",{x1:gx,x2:gx,y1:mt,y2:H-mb,stroke:"var(--line)","stroke-dasharray":"3 4"})});
 ticks(lo,hi).forEach(t=>{el(s,"line",{x1:ml,x2:W-mr,y1:Y(t),y2:Y(t),stroke:"var(--line)"});el(s,"text",{x:ml-7,y:Y(t)+4,"text-anchor":"end"},(t>0?"+":"")+t.toLocaleString("ko-KR"))});
 el(s,"text",{x:4,y:14},`오차 (${U[st.s][1]}) · 0 = 실내 실제`);
 let prevD="";clockMarksPacked(pk,pA,pB).forEach((m,i)=>{const x=X(m);if(x<ml-4||x>W-mr+4)return;el(s,"text",{x,y:H-mb+18,"text-anchor":"middle"},hm(m));const dl=day(m),show=i===0||hm(m)==="00:00"||hm(m)==="08:00"||dl!==prevD;if(show)el(s,"text",{x,y:H-mb+34,"text-anchor":"middle"},dl);prevD=dl});
 const clipA={"clip-path":"url(#pc)"};
 const ln=(d,c,op)=>{if(!d)return;const a={d,fill:"none",stroke:`var(${c})`,"stroke-width":2,"stroke-linejoin":"round","stroke-linecap":"round",...clipA};if(op!=null)a.opacity=op;el(s,"path",a)};
 const br=(d,c,op)=>{if(!d)return;const a={d,fill:"none",stroke:`var(${c})`,"stroke-width":1.75,"stroke-dasharray":"1 5","stroke-linecap":"round",opacity:op??.75,...clipA};el(s,"path",a)};
 if(st.real)el(s,"line",{x1:ml,x2:W-mr,y1:Y(0),y2:Y(0),stroke:"var(--c1)","stroke-width":2,...clipA});
 if(st.ai){br(bridge(xs,eaOk,X,Y,2),"--c2");br(bridge(xs,eaWarm,X,Y,2),"--c2",.28);ln(path(xs,eaWarm,X,Y,2),"--c2",.28);ln(path(xs,eaOk,X,Y,2),"--c2")}
 if(st.cmp){br(bridge(xs,ec,X,Y,2),"--c3");ln(path(xs,ec,X,Y,2),"--c3")}
 if(st.cmp10){br(bridge(xs,e10,X,Y,2),"--c4");ln(path(xs,e10,X,Y,2),"--c4")}
 if(clipTvoc||clipPm){if(st.ai)arrows(s,xs,ea,X,hi,mt,H,mb,"--c2");if(st.cmp)arrows(s,xs,ec,X,hi,mt,H,mb,"--c3");if(st.cmp10)arrows(s,xs,e10,X,hi,mt,H,mb,"--c4")}
 G={pA,pB,pTotal:pk.total,pk,X,Y,W,H,mt,mb,ml,mr,xs,re,ai,cm,nv,c10,n10,ea,ec,e10,hi,g:el(s,"g",{})};
 let n=0,sa=0,sc=0,sn=0,s10=0,sn10=0;
 for(const i of ixStat){const rr=S.real[i],aa=S.ai[i],cc=S.cmp[i],nn=S.nv[i],c1=S.cmp10[i],n1=S.nv10[i];if(rr!=null&&aa!=null&&cc!=null&&nn!=null&&c1!=null&&n1!=null){n++;sa+=Math.abs(aa-rr);sc+=Math.abs(cc-rr);sn+=Math.abs(nn-rr);s10+=Math.abs(c1-rr);sn10+=Math.abs(n1-rr)}}
 const z=$("#stats");z.textContent="";const dg=U[st.s][2];
 [["AI 평균 오차",n?f(sa/n,dg)+U[st.s][1]:"-"],["비교 20분 평균 오차",n?f(sc/n,dg)+U[st.s][1]:"-"],["비교 10분 평균 오차 (비교용)",n?f(s10/n,dg)+U[st.s][1]:"-"],["20분 변화 없음",n?f(sn/n,dg)+U[st.s][1]:"-"],["10분 변화 없음 (비교용)",n?f(sn10/n,dg)+U[st.s][1]:"-"]].forEach(([l,v])=>{const d=document.createElement("div"),b=document.createElement("b"),s=document.createElement("span");b.textContent=v;s.textContent=l+" · "+n+"분";d.append(b,s);z.append(d)});
 let note="위(+)는 예측이 실측보다 큼, 아래(−)는 작음. 점선은 기기 재시작으로 기록이 없는 구간입니다.";
 if(!st.day)note+=" 회색 띠는 낮 8:00–18:59입니다.";
 else note+=" 지금은 낮(8:00–18:59)만 보고, 밤은 가로에서 빼서 낮끼리 붙입니다.";
 if(clipTvoc)note+=" TVOC 세로축은 ±500으로 잘랐고, 벗어난 급등은 화살표입니다.";
 if(zoom.z>1)note+=" 그래프 확대 "+Math.round(zoom.z*100)+"%. 끌어서 옮기고, 휠로 줄이면 처음 보기로 돌아갑니다.";
 else note+=" 그래프 위에서 휠로 확대할 수 있습니다 (최대 1200%). 확대한 뒤에는 끌어서 옮깁니다.";
 $("#note").textContent=note;
 if(P)P.style.cursor=zoom.z>1?(drag?"grabbing":"grab"):"";
 hover();
}
function hover(){const t=$("#tip");if(!G)return;G.g.textContent="";if(hov==null||!G.xs.length){t.style.display="none";return}
 const i=hov,m=G.xs[i],x=G.X(m);el(G.g,"line",{x1:x,x2:x,y1:G.mt,y2:G.H-G.mb,stroke:"var(--t2)"});t.textContent="";
 const h=document.createElement("div");h.textContent=day(m)+" "+hm(m);t.append(h);
 const row=(c,v,n)=>{const d=document.createElement("div"),k=document.createElement("i"),b=document.createElement("b");k.style.borderColor=c?`var(${c})`:"transparent";b.textContent=v;d.append(k,n+" ",b);t.append(d)};
 const Yc=v=>{const y=G.Y(v);return Math.max(G.mt+4,Math.min(G.H-G.mb-4,y))};
 const dot=(v,c)=>{if(v==null)return;el(G.g,"circle",{cx:x,cy:Yc(v),r:4.5,fill:`var(${c})`,stroke:"var(--s)","stroke-width":2})};
 row("--c1",f(G.re[i]),"실내 실제");
 if(st.real)dot(0,"--c1");
 const sg=v=>v==null?"-":(v>0?"+":"")+f(v);
 if(st.ai){row("--c2",sg(G.ea[i]),"AI 오차 (20분)");dot(G.ea[i],"--c2")}
 if(st.cmp){row("--c3",sg(G.ec[i]),"비교 오차 (20분)");dot(G.ec[i],"--c3")}
 if(st.cmp10){row("--c4",sg(G.e10[i]),"비교 오차 (10분, 비교용)");dot(G.e10[i],"--c4")}
 t.style.display="block";const w=t.offsetWidth;t.style.left=(x+w+20>G.W?x-w-12:x+12)+"px";
}
const P=$("#plot");
function clampWin(na,span,lo,hi){let a=na,b=na+span;if(a<lo){a=lo;b=a+span}if(b>hi){b=hi;a=b-span}return[a,b]}
P.addEventListener("pointerdown",e=>{if(!G||zoom.z<=1||e.button!==0)return;e.preventDefault();drag={x:e.clientX,pa:G.pA,span:G.pB-G.pA};P.setPointerCapture(e.pointerId);P.style.cursor="grabbing";hov=null;hover()});
P.addEventListener("pointerup",e=>{if(!drag)return;drag=null;P.style.cursor=zoom.z>1?"grab":"";try{P.releasePointerCapture(e.pointerId)}catch(_){}});
P.addEventListener("pointercancel",()=>{drag=null;P.style.cursor=zoom.z>1?"grab":""});
P.addEventListener("pointermove",e=>{
 if(!G)return;
 if(drag){const den=G.W-G.ml-G.mr;if(den<=0)return;const dt=-(e.clientX-drag.x)/den*drag.span;const[na,nb]=clampWin(drag.pa+dt,drag.span,0,G.pTotal);zoom={z:zoom.z,key:zoom.key,pa:na,pb:nb};draw();return}
 const frac=(e.clientX-P.getBoundingClientRect().left-G.ml)/(G.W-G.ml-G.mr);
 const m=G.pk.unpack(G.pA+Math.max(0,Math.min(1,frac))*(G.pB-G.pA));let b=0;G.xs.forEach((x,i)=>{if(Math.abs(x-m)<Math.abs(G.xs[b]-m))b=i});hov=b;hover()
});
P.addEventListener("pointerleave",()=>{if(drag)return;hov=null;hover()});P.addEventListener("blur",()=>{hov=null;hover()});
P.addEventListener("keydown",e=>{const k={ArrowLeft:-5,ArrowRight:5}[e.key];if(!k)return;e.preventDefault();if(zoom.z>1&&G){const span=G.pB-G.pA,shift=span*0.15*(k>0?1:-1);const[na,nb]=clampWin(G.pA+shift,span,0,G.pTotal);zoom={z:zoom.z,key:zoom.key,pa:na,pb:nb};draw();return}hov=Math.max(0,Math.min(G.xs.length-1,(hov??0)+k));hover()});
P.addEventListener("wheel",e=>{
 e.preventDefault();
 if(!G)return;
 const rect=P.getBoundingClientRect(),px=e.clientX-rect.left,den=G.W-G.ml-G.mr;
 const frac=den<=0?0.5:Math.max(0,Math.min(1,(px-G.ml)/den));
 const mid=G.pA+frac*(G.pB-G.pA),dir=e.deltaY<0?1.2:1/1.2;
 let z=Math.max(1,Math.min(ZMAX,zoom.z*dir));
 const span0=G.pTotal,span=span0/z;
 let na=mid-frac*span,nb=na+span;
 if(na<0){na=0;nb=na+span}
 if(nb>span0){nb=span0;na=nb-span}
 if(z<=1){zoom={z:1,key:zoom.key};hov=null;draw();return}
 zoom={z,key:zoom.key,pa:na,pb:nb};draw();
},{passive:false});
new ResizeObserver(()=>draw()).observe(P);draw();
</script></body></html>
"""
    doc = (doc
           .replace("__SPAN__", escape(span))
           .replace("__UPDATED__", escape(updated))
           .replace("__LASTREC__", escape(last_rec))
           .replace("__TABLE__", html_table(data["table"], data.get("n_bad") or {}))
           .replace("__NREC__", str(n_rec))
           .replace("__NREST__", str(n_restart))
           .replace("__NTRUNC__", str(n_trunc))
           .replace("__NC__", escape(nc))
           .replace("__DATA__", payload))
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as f:
        f.write(doc)


def main():
    args = [a for a in sys.argv[1:] if a != "--no-open"]
    dump = os.path.abspath(args[0] if args else DEFAULT_DUMP)
    if not os.path.isfile(dump):
        raise SystemExit(f"덤프가 없습니다: {dump}")
    recs, n_trunc = parse_dump(dump)
    if len(recs) < 30:
        raise SystemExit(f"기록이 너무 짧습니다 ({len(recs)}줄)")
    runs, n_restart = split_runs(recs)
    data, mean_nc, n_nc = build(recs, runs)
    span = f"{recs[0]['dt']:%Y-%m-%d %H:%M} ~ {recs[-1]['dt']:%m-%d %H:%M}"
    updated = datetime.now().strftime("%Y-%m-%d %H:%M")
    last_rec = recs[-1]["dt"].strftime("%Y-%m-%d %H:%M")
    write_html(OUT_HTML, data, span, len(recs), n_restart, n_trunc, mean_nc, updated, last_rec)
    print(f"기록 {len(recs)}개  재시작 {n_restart}번  잘린 줄 {n_trunc}개")
    print(f"마지막 갱신 {updated}  마지막 기록 {last_rec}  날짜 {', '.join(data['dates'])}")
    if mean_nc is None:
        print("CO2 지금값(t) vs co2_nochange: 비교할 분 없음")
    else:
        print(f"CO2 지금값(t) vs co2_nochange 평균 차이 {mean_nc:.3f} ppm  (n={n_nc})")
    n_bad = data.get("n_bad") or {}
    print(f"PM 센서 오류로 뺀 분  PM2.5 {n_bad.get('pm25', 0)}개  PM10 {n_bad.get('pm10', 0)}개")
    print()
    print("낮 8:00–18:59 (10분·20분 모두 있는 분)")
    print(f"{'구간':<12} {'항목':<6} {'n':>5} {'AI':>7} {'비20':>7} {'없20':>7} {'비10':>7} {'없10':>7} {'AI±10':>7} {'20±10':>7} {'10±10':>7}")
    for blk in data["table"]:
        if "낮" not in blk["name"]:
            continue
        for sen, lab, _, nd, _ in SENSORS:
            s = blk[sen]
            print(f"{blk['name']:<12} {lab:<6} {s['n']:5d} {fmt_err(s['ai_mae'], nd):>7} {fmt_err(s['cmp_mae'], nd):>7} {fmt_err(s['nv_mae'], nd):>7} {fmt_err(s['cmp10_mae'], nd):>7} {fmt_err(s['nv10_mae'], nd):>7} {fmt_pct(s['ai_hit']):>7} {fmt_pct(s['cmp_hit']):>7} {fmt_pct(s['cmp10_hit']):>7}")
    print()
    print(f"HTML  {OUT_HTML}")
    if "--no-open" not in sys.argv:
        webbrowser.open(OUT_HTML)


if __name__ == "__main__":
    main()
