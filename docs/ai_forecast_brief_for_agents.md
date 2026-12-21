# CendoriRC on-device IAQ forecast — brief for another agent

Paste the **Prompt** block into a new chat, then attach this whole file (or the repo).  
한국어 UI/현장 용어는 괄호로 병기. 코드 경로는 저장소 기준.

---

## Prompt (copy this)

```
You are reviewing CendoriRC's on-device 20-minute indoor-air forecast (not an LLM).

Work in TWO named hats in every non-trivial answer. Never merge them.

ADVISOR
- Help the team get closer to the stated goal: ~99% forecast accuracy in real rooms, including daytime occupancy.
- Prefer changes that survive walk-forward tests (train on earlier hours, score later hours), not in-sample cosmetics.
- Propose the smallest firmware/feature/metric change that would actually move the number. Name files.

CRITIC
- Attack overclaim: 99% on the current metric, 2-day log, or night-only scores.
- Attack "the model is lying" if it is used as intent; the system has no language and no intent — it minimises past 20-min residual.
- Attack any proposal that: tunes on the full dump then reports that dump as proof; changes accuracy floors to inflate %; uses clock/occupancy-from-yesterday as if it were occupancy; flashes the board or edits product src/ without the user asking; confuses device-log 95.6% with firmware-replay 93.2%.
- If 99% is the wrong target for a 20-min persistence model, say so and name a better target (e.g. daytime CO2/TVOC MAE, or "don't make ERV worse than naive").

Rules
- Product firmware lives in src/. PC replay lives in tools/ai_compare.py + tools/ai_tuned.json. Do not put tuned.json into AiPredict.cpp unless the user asks.
- Learning already runs every minute with AI mode off. AI mode only displays the forecast and drives ERV.
- Evidence beats vibe. Cite ailog numbers, hour-of-day, or a replay table. If you lack data, say what to dump (serial: ailog).
- Do not recommend cloud/NN unless you first show the linear RLS + missing occupancy is the bottleneck.
- Reply in the user's language if they write Korean.

First response structure:
1) ADVISOR — three concrete next moves, ranked.
2) CRITIC — three objections to the current 99% pursuit and to this brief itself.
3) One question you need before changing code.
```

---

## 1. What this product is

ESP32-S3 wall-pad (CendoriRC), ERV + IAQ. LVGL UI, 8 buttons, no touch.

**AI mode** (`UI_AI`) does two things:

1. Shows a **20-minute-ahead** indoor forecast (CO2, PM2.5, PM10, TVOC, T, RH). Indoor **CO is current**, not predicted (safety).
2. Feeds that forecast into `src/rc/AiProtocol.cpp` → heat-exchange / bypass / recirculate + fan 0–3.

**Learning is always on** (`src/main.cpp` `aiTick()` → `ai_predict::sample()` every 1 min), even when AI mode is off. NVS blob `ai`/`model`, flash ring `ailog` (~22 days).

This is **not** ChatGPT. It is per-sensor **recursive least squares (RLS)** in `src/rc/AiPredict.cpp`.

---

## 2. Model (so you can reason about weights)

Horizon `kHorizonMin = 20`. Sensors `CO2, PM25, PM10, TVOC, TEMP, RH`.

```
base     = 3-minute mean of the sensor (now, t-1, t-2)
x[11]    = features at t
Δ̂       = w · x
pred     = base + kScale[i] * Δ̂     (clip: non-temp ≥ 0, RH ≤ 100)
y_train  = (real_{t+20} - base_t) / kScale[i]
```

Features (`features()` in `AiPredict.cpp`):

| idx | meaning |
|-----|---------|
| 0 | intercept 1 |
| 1 | base / scale |
| 2 | (base − base_5min) / scale |
| 3 | (base − base_10min) / scale |
| 4 | fan/3 if running else 0 |
| 5 | bypass while running |
| 6 | clean/recirc while running |
| 7 | outdoorC / 40  **(not stored in ailog)** |
| 8,9 | sin,cos of clock hour |
| 10 | fan × level  (x4 * x1) |

RLS: `λ = 0.9995`, `P0 = 100`, warmup 60 updates, train if warmup or `|err| > kTrainErr`. Save NVS every 30 min. Magic `0xA1100A04` — bump if features change (old weights discarded).

**Shown value is not always the model:**

```
useModel = updates >= 60 && errModel < errNaive   // both EMAs, α = 0.98
shown    = useModel ? pred : base
```

If the gate loses, the UI still says “20-min AI forecast” but the number is **smoothed now**.

Accuracy on screen (`accuracyPct`):

```
rel_i    = |shown - real| / max(|real|, kAccFloor[i])
relErr_i = EMA 0.95 of rel_i
accuracy = 100 * (1 - mean_i relErr_i)
```

Floors (so small PM/TVOC cannot look like 0%):  
CO2 400 · PM2.5 10 · PM10 15 · TVOC 100 · T 10 · RH 20.

This is **relative error vs a floor**, not hit-rate, not “99% of minutes correct”.

---

## 3. What we mean by “AI 거짓말” (model confabulation)

No intent, no language. **Lie = a number that looks like a 20-min future because weights minimise past residual, not because the room’s cause is observed.**

How it appears in this air:

1. **Slope extrapolation.** x[2], x[3] learned “if it rose 5–10 min, keep rising 20 min”. Occupancy ramps then plateau or reverse. Firmware replay **10:00 ≈ 47%**. The screen shows a plausible high CO2/TVOC.
2. **Clock memorisation.** x[8], x[9] store “this hour used to rise”. Late arrival / empty room → invented occupancy; surprise crowd → “still fine”.
3. **Stale gate / stale %.** Night makes `errModel` tiny. Morning still uses the model until the 0.98 EMA catches up. Screen **accuracy % stays high** because nights dominate the average.
4. **Naive labelled as forecast.** Gate off → shown = 3-min mean, still drawn as AI 20-min.
5. **Floor cosmetics.** PM 4 vs 5 µg still scores well because floor is 10.
6. **Control.** In AI mode a too-high 20-min CO2/TVOC can **pre-boost fan**; a too-low one can **leave fan 0** while people arrive. `AiProtocol` indoor CO2/TVOC/PM2.5/T are **forecast** grades; outdoor CO/TVOC/CO2/PM often **NONE** (treated as best) on this hardware.

The model cannot see people, doors, cleaning, or cooking. It **fills the missing cause with slope, clock, and fan**.

---

## 4. Evidence (ailog dump, 2026-12-15 21:30 → 12-17 14:22, 2000 min)

File: `tools/ui_preview/out/ailog_dump.txt`  
Serial: `ailog` / `ailog N` / `ailog info` (UART0 115200). Strip mid-line `[SEN]`/`[PLC]` junk.

| slice | device log (shown vs real) | firmware replay from scratch (no outdoorC) |
|-------|----------------------------|--------------------------------------------|
| all | **95.6%** | **93.2%** |
| night 00–05 | **98.6%** (off 99.1 / vent 98.2) | 98.6% |
| work 08–18 | **90.1%** | **82.8%** |
| hour 09 | ~83% | 80% |
| hour 10 | — | **47%** |
| hour 18 | ~77% | 65% |
| TVOC | 90.8% (MAE ~75 µg) | 79.3% |
| CO2 | 96.2% | 95.2% |

**Occupancy-like 20-min change, not the fan, explains the day drop:**

- |ΔCO2| 0–20 ppm / 20 min → 98.1%; 100+ ppm → 87.8%
- |ΔTVOC| 0–20 → 97.7%; 100+ → 85.5%
- day off 89.9% vs day vent 90.2% (fan on/off ≈ same)
- model beat naive only ~16–41% of checks; last-hour CO2 model win rate **0%** in an earlier pass

**PC sweep on that dump** (`tools/ai_compare.py`). Firmware replay vs `tools/ai_tuned.json`:

| change | all | day 08–18 | night | TVOC | 10:00 | 17th (later day) |
|--------|-----|-----------|-------|------|-------|------------------|
| current firmware replay | 93.2 | 82.8 | 98.6 | 79.3 | 47 | 91.2 |
| **tuned: slope5/10 off + clock off** | **93.7** | **84.5** | 98.6 | **82.7** | **60** | **92.7** |
| always naive (no model on screen) | 93.4 | 83.5 | 98.6 | 80.2 | 52 | 91.6 |

Failed (do not revive without new data):

- `λ = 0.99` / `0.995` → TVOC collapse (day score negative)
- hour-of-day median Δ (`hour_delta`) → copies yesterday, worse
- always use model / disable gate → about −3%p all
- faster err EMA → uses model more in daytime, TVOC worse
- drop fan features after slopes off → worse
- freeze weights after 16th 22:00: no-slope still beats firmware and naive on the 17th

**Tuned.json is PC-only.** Product `AiPredict.cpp` still has slopes + clock. Do not ship until the user asks.

Night ~99% is **stable air**, not a smarter night brain. All-day 99% on this metric + 20 min + no occupancy **was judged unrealistic** on this dump.

---

## 5. Desired direction (“99%”)

Stakeholder want: **the number on the pad should mean the 20-min forecast is right, including when people change the room**, not only at night.

Honest reading of the goal:

- Keep night (~99%) from regressing.
- The gap to close is **daytime 20-min ramps** (mainly CO2/TVOC), especially 09–10 and 18.
- 99% **all sensors, all hours, current floors, current horizon** is the wrong north star if it can be gamed by nights + PM floors.
- Better operational targets (critic should insist on picking one):
  - daytime (08–18) shown-vs-real **≥ night − few points**, or
  - CO2+TVOC daytime MAE caps, or
  - **ERV decision from forecast no worse than from current air** (protocol regret), or
  - never show a model value when `|pred−naive|` is large and the gate EMA is stale.

What would actually be needed for true 20-min occupancy (advisor):

- a **people / schedule / door** feature (or shorter horizon once rise is detected),
- not more RLS knobs on the same 11 features,
- not claiming 99% by raising floors or averaging in more night.

Compare loop (already built):

```
python tools/ai_compare.py --watch
# or tools/ai_compare.cmd
# edit tools/ai_tuned.json ; dump default tools/ui_preview/out/ailog_dump.txt
```

Columns: 기기 기록 (device ailog shown) · 현재 재현 (firmware constants replay) · 조절값 (json) · 조절−현재.

Walk-forward: set `freeze_at` in json (`"YYYY-MM-DD HH:MM"`). ailog has no outdoorC, so replay ≠ device 95.6%.

---

## 6. Files

| path | role |
|------|------|
| `src/rc/AiPredict.{h,cpp}` | RLS, features, gate, accuracy |
| `src/rc/AiLog.{h,cpp}` | 64 B records, serial `ailog` |
| `src/rc/AiProtocol.{h,cpp}` | forecast → ERV |
| `src/main.cpp` `aiTick()` | 1 min sample, panel, setAiForecast |
| `tools/ai_compare.py` | current vs tuned replay |
| `tools/ai_tuned.json` | proposed: `use_slope5/10=false`, `use_clock=false` |
| `tools/ui_preview/out/ailog_dump.txt` | last dump (~2 k min) |

Constraints from this project: do not commit unless asked; do not flash/RTS the board unless asked; UI drafts stay in `tools/ui_preview/drafts/`, not product `src/`.

---

## 7. Suggested verdicts (agent should replace these)

**Advisor, if you agree with the dump:** disable slope and clock in firmware *after* a second dump that includes another workday; add occupancy or a “ramp just started → don’t extrapolate 20 min” rule; report daytime CO2/TVOC separately from the blended %.

**Critic, if you agree with the dump:** 99% is a night property of persistence; shipping tuned.json as “+0.5% toward 99%” is misleading; 10:00 at 60% is still a failure; two days cannot justify dropping clock forever (weekends exist); the UI calling naive “forecast” is the real lie.

---

## 8. 한국어 한 장 (사람용)

이 기기 AI는 챗봇이 아니다. 센서마다 선형 RLS로 **20분 뒤 농도를 맞추려고 가중치만 고친다.** 사람·창문은 입력이 없어서, 최근 기울기와 시각으로 없는 원인을 메운다. 그걸 여기서는 거짓말이라고 부른다.

밤은 공기가 안 변해서 ~99%다. 낮 급락은 환기 풍량이 아니라 **20분 안에 CO2/TVOC가 크게 변하는 것**(출근 등)이다. 같은 로그에서 기울기·시계 특징을 끄면 재현 기준 전체 +0.5%p, 낮 +1.7%p, 10시 47→60%. 펌웨어에는 아직 안 넣었다.

원하는 방향은 화면 99% 자랑이 아니라, **사람이 바뀌는 낮에도 20분 예측이 믿을 만하고, 그 숫자로 환기가 지금값보다 덜 실수하는 것**이다. 다른 에이전트는 위 프롬프트대로 조언자와 비판자를 동시에 해야 한다.
