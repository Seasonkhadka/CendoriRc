# Samsung indoor unit integration - PPTX analysis

Source: `★AI컨트롤러_UI추가협의안_삼성실내기연동_261109 (1).pptx` (22 slides, 16 screen
images, dated 2026.11.09). Every slide, table row, note and image was read.

Sample screen in firmware: `src/ui/ui_main_screen_samsung.cpp` = 4th dashboard
(◀ ▶ after A / B / C). Demo values only, nothing is sent to the AC or MAIN.

## 1. What the deck asks for (slide by slide)

| Slide | Title | Content |
|---|---|---|
| 1 | AI 컨트롤러 UI 추가 협의안 | Samsung indoor unit (냉난방) screens, AIM-A19N Modbus, 2026.11.09 |
| 2 | 요청 개요 | Add every AIM-A19N function to the ERV-only UI. 01 keep top bar, left AQI card, bottom sensor bar, A/B choice. 02 split right card: 냉난방 top, 환기 bottom. 03 new menus 냉난방 설정 + AI 통합 운전; add 냉난방 items to 예약, 필터, 기기 설정. Device: AIM-A19N, RS-485 9600 8-Even-1, address 1-15. Functions: ON/OFF, 5 modes, set temp, 4 fan speeds, swing, 청정, filter alarm/reset, error code, buzzer, wireless remote. Samsung wired room controller cannot be used together → our RC must do 100 % of AC control. ≥ 200 ms between requests. Colours/icons/fonts follow our design guide |
| 3 | 화면 구성 변경 목록 | 12 rows: main A/B 변경, focus/edit 신규, AI 통합 신규, Samsung OFF 유지, 냉난방 설정 신규, AI 통합 운전 신규, 예약 변경, 필터 변경 (ERV/AC tabs), 삼성 연동 신규, 통합 기준값 신규, AC error / comm-loss popups 신규; kept: 정지 화면, 환기(풍량), 네트워크, 언어, ID, VSP - only rename "환기 설정  → 환기 설정" |
| 4 | 키 동작 정의 (8키) | AI(전원) short = AI 통합 ON/OFF, long 2 s = all power (ERV + AC). 설정 = enter / back to main. ◀▶ main: none; edit: item (온도 → 모드 → 바람 / 모드 → 급기 → 배기); settings: choice. ▲▼ main: focus 냉난방 ↔ 환기; edit: value; settings: item / number. OK main: edit, long = selected device ON/OFF; edit: save (send); settings: save. 뒤로 main: none; edit: cancel; settings: up / exit. Note: AI short/long and OK long are proposals |
| 5 | 메인 (통합 배치) | Top bar shows both devices "냉방 24°C · 전열", "AI 통합" green first, warning icon on AC error / comm loss. Left AQI card kept, width 340 → 320 px. Right top 냉난방 card: mode badge, set temp, room temp, 4 fan steps, run state. Middle AI line. Right bottom 환기 card: mode badge, 급기/배기 3-step bars, airflow balance, filter, reservation. Bottom sensor bar kept |
| 6 | 메인 A형 | Modes 자동·냉방·제습·송풍·난방 (addr 3), big set temp (addr 6 ÷ 10), room temp (addr 7) labelled "에어컨 센서", fan 자동·미풍·약풍·강풍 (addr 4), 운전 중 / 꺼짐 (addr 2, dim when off). A형 semicircle fan gauge shrinks to 3-step bars. Focus = sky-blue border, default 냉난방 |
| 7 | 메인 B형 | Only the left card becomes the B graph; right side identical to A. User still chooses A/B |
| 8 | 포커스 이동 | ▲▼ focus, sky-blue border, OK = edit, OK long = that device ON/OFF. No page dots. Focus returns to 냉난방 after idle (time TBD) |
| 9 | 냉난방 칸 편집 | OK → edit, first item = set temp. ◀▶ 온도 → 모드 → 바람. ▲▼ value, OK save, ↩ cancel. Cool 18-30, heat 16-30 (auto limit by mode). 1 °C step, 0.5 °C after test. 송풍: set temp not editable. Image: hint "◀▶ 항목 · ▲▼ 변경 · OK 저장 · ↩ 취소" |
| 10 | 환기 칸 편집 | ◀▶ 모드 → 급기 → 배기, modes 전열 · 바이패스 · 청정 · 취침, levels 약 · 중 · 강, OK save (to PLC). Detail stays in 환기 설정 |
| 11 | AI 통합 운전 | Green AI line between cards (e.g. "AI 통합 · 외기냉방 중 — 바이패스 강풍 · 에어컨 대기"), texts 1:1 with flow chart ③ G1-G6. AC rested by AI → badge "대기 (STANDBY)", dimmed, reason bottom-right ("AI: 외기로 충분 → 에어컨 대기"). 환기 card shows AI's mode / fan |
| 12 | 사용자 설정 우선 · 적용 중 | User changes AC during AI → AI line notice, remaining hold bottom-right ("58분 후 AI 복귀"), hold time from settings. "⟳ 적용 중…" next to badge until read-back confirms (1-2 s, 200 ms rule). 3 failures → comm-loss popup |
| 13 | 삼성 연동 OFF | ERV-only site: right side = old ERV card (semicircle gauges), all AC menus / status hidden. Same firmware for both products |
| 14 | 냉난방 설정 | Menu (scrolls): 환기 설정 · 냉난방 설정 · AI 통합 운전 · 예약 설정 · 필터 상태 · 네트워크 설정 · 언어 설정 · 기기 설정. Items: 운전 ON/OFF (2), 모드 5 (3), 설정온도 −/+ (6), 바람세기 4 (4), 스윙 (5), 청정 (16). Swing / 청정 may not work on duct type → hide by flag. Image: NEW badges, footer OK 저장 · ◀▶ 선택 · ▲▼ 항목 이동 · ↩ 나가기 |
| 15 | AI 통합 운전 | AI ON/OFF (= AI key), 범위 환기만 / 환기+냉난방, 성향 쾌적 / 균형 / 절약 우선, 보류 30분 / 1시간 / 2시간. 성향 = how far AI may move set temp (e.g. 절약 = cool +1 °C, heat −1 °C). Values TBD in control spec |
| 16 | 예약 설정 | New (orange frame): 대상 환기 / 냉난방 / 함께; 냉난방 조건 (mode · temp · fan) when 냉난방 / 함께. AIM-A19N has no schedule → RC sends commands at the time. "Keep existing 간편 타이머 · 정기 스케줄". Image: 예약 종류 간편 타이머 / 정기 스케줄, 동작 가동 / 정지 / 취침, 시간·요일 "오전 08:30 월~금", 조건 "냉방 · 24 °C · 자동풍" |
| 17 | 필터 상태 | Tabs ERV 필터 / 에어컨 필터 (◀▶). AC tab: alarm (addr 9: 0 ok, 1 clean), reset → write 1 to addr 10, alarm also in top bar. No hour count, alarm only. Image: orange ring "청소 필요", button "알림 해제 (RESET) · 주소 10", footer OK 해제 실행 · ◀▶ 탭 전환 · ↩ 나가기 |
| 18 | 삼성 연동 (기기 설정) | Engineer submenu: ID · VSP · 삼성 연동 · 통합 기준값. Items: 연동 ON/OFF (OFF hides all AC), Modbus address 1-15 (= rotary switch), comm state (0), unit type (1), error (11) + history ("이력 3건"), buzzer (12), wireless remote (8), 통신 테스트 = read all registers |
| 19 | 통합 기준값 | Field tuning: set-temp band (±1.0 °C), hold after user (60 분), Samsung min run / stop (5 / 3 분, compressor), free-cooling max humidity (≤ 70 %RH), control cycle · retries (5 분 · 3 회). Values from control spec; generic number editor |
| 20 | 알림 팝업 | AC error: addr 11 ≠ 0 (100-900) → popup "에어컨 점검이 필요합니다 / 에러 코드 E 101 / 삼성 서비스센터…", OK closes, top-bar warning stays, ERV keeps running. Comm loss: addr 0 = 1 or 3 no-replies → popup, AC card grey with last values, auto reconnect + popup auto-closes |
| 21 | 레지스터 ↔ 화면 | 0 comm R, 1 type R (0x6C · 0x64-66 · other), 2 ON/OFF R/W, 3 mode R/W, 4 fan R/W, 5 swing R/W, 6 set temp R/W ×10, 7 room temp R ×10 (≥ 0x8000 below zero), 8 remote R/W, 9·10 filter alarm R / reset W, 11 error R, 12 buzzer W, 16 청정 R/W. 13-15 Samsung ERV only, unused. Source AIM-A19N doc p.236-239 |
| 22 | 공통 규칙 | Hide/show (Samsung OFF, unsupported flags, 송풍 temp off); value rules (÷10, 1 decimal, range by mode, sign of minus); response ("적용 중…", 1-2 s ok, debounce = last value only); AI display (G1-G6 list, hold time, "AI 통합" in top bar); menu (8 items, scroll, rename, new texts in both languages); reply wanted: key definition, design schedule, mapping disagreements |

## 2. Differences from the current firmware

1. **Keys (slide 4).** Now: Power = power toggle (any screen); ◀ ▶ on the
   main screen switch dashboard A / B / C; ▲▼, OK, Back unused on the main
   screen; Up+Down 3 s = heater use. PPTX: AI short = AI 통합, AI long 2 s =
   all power, ◀ ▶ unused on main, ▲▼ focus, OK edit, OK long = device ON/OFF.
2. **환기 칸 per-fan levels (slides 6, 10).** 급기 and 배기 each 약/중/강.
   MAIN protocol has only one shared fan speed; separate levels only via
   VSP tables (as in 양압/음압) or single-fan modes.
3. **환기 modes (slide 10).** PPTX: 전열 · 바이패스 · 청정 · 취침. Firmware:
   전열 · 바이패스 · 청정 · 자동 · AI (+ 일반/양압/음압). 취침 is a reservation
   type now, not a mode.
4. **Settings menu (slide 14).** PPTX 8 items without 시간 설정; firmware has
   7 items incl. 시간 설정 and no 냉난방 / AI 통합.
5. **Engineer menu (slide 18).** PPTX: ID · VSP · 삼성 연동 · 통합 기준값.
   Firmware: ID · VSP · PIN 설정.
6. **예약 (slide 16).** PPTX assumes existing 간편 타이머 + 정기 스케줄 with
   weekdays. Firmware only has the old RC reservation (가동 / 정지 / 취침 /
   취소 after N hours); there is no weekly schedule.
7. **Top bar (slide 5).** PPTX left = run status; firmware left = Wi-Fi
   "연결됨". Time "PM 02:30" vs firmware "2026/10/27 PM 02:30".
8. **Filter on main.** PPTX shows ERV filter % in the 환기 card and filter
   status in the top bar.
9. **Dashboard C** is not in the PPTX (only A / B).
10. **RS-485.** AIM-A19N: 9600 **8E1**, RC = Modbus master. Our bus: 9600
    **8N1**, MAIN polls and the RC only answers. Decision so far: same bus
    as MAIN (see question 1).

## 3. Not in the deck / still open

- Flow chart ③ G1-G6 (AI line texts, AI decisions) - referenced, not attached.
- Control spec values (운전 성향 range, 통합 기준값, hold times).
- Focus idle time (slide 8), 0.5 °C step (slide 9).
- Register 1 type codes meaning; register 7 negative format (two's complement or
  0x8000 + value); Modbus function codes (03/04/06/16) and 0- or 1-based addresses.
- Error code display: register 100-900 shown as "E 101" - format rule.
- Error history storage (how many, cleared when?).
- AC filter alarm on main top bar vs ERV filter text priority.
- Popup behaviour while in settings.
- Schedule with AC: what if AC is in error / comm loss at the schedule time.
- English texts for all new strings.

## 4. Dashboard A, AC split form (firmware, phase b)

- Dark A형 look, AQI card 320 px, 냉난방 block (top), AI line (built, hidden
  until AI integration), 환기 block (bottom), shared top / bottom bars. The
  two blocks share the column height while the AI line is hidden.
- All values are real: 냉난방 = `AcController::snapshot()` (AIM-A19N), 환기 =
  `RcDto` (mode badge as on dashboard A, shared fan 1-3, filter %, start /
  stop reservation). No demo values, no demo mode.
- No AC data yet: "--" and "에어컨 찾는 중..."; link lost: last values grey,
  "통신 끊김 · 재연결 대기"; apply gave up: "적용 실패 · 에어컨 값 표시".
- Keys: ▲▼ focus, OK edit, ◀▶ field (AC: set temp -> mode -> fan, 환기:
  mode -> fan), ▲▼ value, OK save (AC: "적용 중..." until the read-back
  matches), Back cancel, OK hold 2 s = focused device ON/OFF, focus returns
  to 냉난방 after AIM_FOCUS_IDLE_S. 환기 modes here: 전열 모드 / 바이패스 /
  청정 / 자동 (양압 / 음압 via settings).
- Room temperature: addr 7, x10, signed 16-bit.

## 5. Dashboard A and the AC link (site rule, 2026-11-09)

- Dashboard A is the main screen; B and C are sample screens. ◀ ▶ = A / B / C.
- AC connected -> dashboard A's right card is split into 냉난방 + AI line +
  환기 (`ui_main_screen_samsung`, shown in A's place).
- Nothing connected / 삼성 연동 OFF -> dashboard A as before (ERV card).
- AIM searching (startup) -> split form with "--" / "에어컨 찾는 중...", no
  popup for up to AIM_SEARCH_POPUP_S (180 s, the AIM's own link-loss time).
- Link lost (AIM no reply, reg 0 = 1 after OK, or searching too long) ->
  통신 끊김 popup on dashboard A (split form, AC block grey), then after OK
  or 10 s dashboard A goes back to the ERV card. The popup brings the screen
  to A if B or C was shown. Link back -> split form again, popup re-armed.
- The switch happens when the link state changes, and on every ◀ ▶ /
  return from settings (`samsungActive()` / `samsungNav()` in main.cpp).
- Testing without hardware: host unit tests + AIM simulator (`pio test -e
  native`); there is no demo mode in the firmware.
