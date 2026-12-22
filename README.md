# CendoriRC – ERV Room Controller Firmware

Firmware for the **CendoriRC room controller** (board CD-WD-RMC-V1.0-260811,
SL Technologies): a 5" touch-key wall panel that controls an ERV / ventilation
main unit (**MAIN**) over a **PLC (power-line) link**, shows indoor air quality
from its own sensors, and stores the user's settings.

| Item | Value |
|---|---|
| MCU | ESP32-S3-WROOM-1-N8R8 (8 MB flash, 8 MB octal PSRAM) |
| Display | T050800480-B8WMN-037, 5.0" 800×480, ST7262, RGB565 parallel |
| Framework | **ESP-IDF** (via PlatformIO), migrated from Arduino |
| UI | LVGL 8.3 |
| Link to MAIN | PLC, UART2, 2400 baud 8N1, GPIO19 TX (Q5) / GPIO20 RX (Q3) |
| Sensors (I2C, GPIO40/41) | SHT40 temp/RH, SGP40 VOC, SCD40 CO2, PM2012 dust, MCP7940 RTC, touch IC; CO cell on ADC GPIO8 |
| Branch | `espidf-migration` (baseline Arduino build = commit `bfa3e79`) |

Detailed design and function reference for the RC/PLC layer:
[`docs/rc_plc_layer.md`](docs/rc_plc_layer.md).

---

## 1. Directory structure

```
CendoriRC/
├── README.md                     This file
├── platformio.ini                PlatformIO env: ESP-IDF framework, COM4, LVGL + Sensirion VOC lib
├── CMakeLists.txt                ESP-IDF project file (+ -Os workaround for esp_lcd_panel_rgb.c)
├── sdkconfig.defaults            Our IDF settings: octal PSRAM, 8 MB flash, 1 kHz tick, USB-JTAG off
├── sdkconfig.esp32-s3-devkitc-1  Full generated IDF config (do not hand-edit; edit sdkconfig.defaults)
├── .gitignore
│
├── docs/
│   └── rc_plc_layer.md           Full documentation of the RC state / PLC protocol layer
│
├── include/
│   ├── lv_conf.h                 LVGL configuration (tick from esp_timer)
│   └── README                    PlatformIO placeholder
│
├── monitor/
│   └── filter_rcshot.py          Serial monitor filter (esp32-s3-dev): "shot" + Enter -> PNG
│
├── scripts/
│   ├── fix_lang_flags.py         PlatformIO pre-build script: moves C-only / C++-only flags
│   │                             to the right compiler (fixes -Werror build break with ESP-IDF)
│   └── dev_targets.py            Development build: "Screen capture" button in the PlatformIO sidebar
│
├── tools/
│   ├── gen_fonts.sh              Regenerates the Korean subset fonts (lv_font_conv + Malgun Gothic)
│   ├── screenshot.py             Screen capture over the serial port (development build only)
│   ├── screenshot.cmd            Double-click version of it
│   ├── rc_status.py / .cmd       RC status screen from the serial log; S or Enter = screen capture; log to logs/
│   ├── make_laptop_kit.py        dist/CendoriRC_Laptop.zip: the status screen for a laptop (own Python)
│   └── auto_backup.py            10-minute automatic backup of uncommitted work (see 2.1)
│
├── lib/  test/                   PlatformIO placeholders (README only)
│
└── src/
    ├── CMakeLists.txt            Registers every .c/.cpp under src/ as the app component
    ├── main.cpp                  Entry point (app_main), LCD + LVGL setup, button dispatch,
    │                             dashboard refresh, main loop
    │
    ├── rc/                       ── RC state layer (new) ──
    │   ├── RcConfig.h            All unconfirmed protocol details as named #defines
    │   ├── RcAuto.h/.cpp         Air-quality levels (old RC Tables 1-3) + auto-mode decision (Table 4)
    │   ├── RcDto.h/.cpp          RC state: user settings + values from MAIN; frame → state
    │   │                         (structConverter), state → B5 (makeB5), mode/fan/ID helpers
    │   ├── PlcService.h/.cpp     Frame builders: checksum, B5 variants, B6, B7, B8, C5, hex log
    │   └── RcController.h/.cpp   Single owner of the state (mutex): UI commands, PLC hooks,
    │                             reply priority, link status, NVS save/load, UI refresh
    │
    ├── io/                       ── Hardware / protocol drivers ──
    │   ├── PLCStruct.h           Internal-protocol frame structs and bit-mask enums
    │   ├── plc_link.h/.cpp       PLC UART2 transport: Q5 safety, inverted RX/TX, XOR 0xFF,
    │   │                         timestamped RX ring, own-echo removal
    │   ├── plc_protocol.h/.cpp   Frame sync (header + checksum), dispatch to RcController,
    │   │                         140 ms reply timing, link timer, diagnostics
    │   ├── ahu_link.h/.cpp       RS-485 transport (UART1, GPIO17/18/48) – diagnostics only
    │   ├── ahu_protocol.h/.cpp   RS-485 protocol – control removed (bus doesn't reach MAIN)
    │   ├── sensors.h/.cpp        Round-robin I2C sensor polling (SHT40, SGP40+VOC index,
    │   │                         SCD40, PM2012, RTC, CO ADC)
    │   ├── touch_buttons.h/.cpp  8 capacitive keys via touch IC 0x24 (Back, Ok, arrows,
    │   │                         Setting, Power)
    │   └── backlight.h/.cpp      LEDC backlight with soft-start ramp (protects the PLC 5 V rail)
    │
    ├── dev/                      ── Development build only (RC_DEV_TOOLS, not in the product) ──
    │   ├── dev_tools.h           The switch and the list of test serial commands
    │   └── screen_shot.h/.cpp    "shot": frame buffer → serial → tools/screenshot.py
    │
    ├── port/                     ── Arduino → ESP-IDF shims (new) ──
    │   ├── esp_time.h            millis() / delay() / delayMicroseconds() over esp_timer/FreeRTOS
    │   ├── i2c_bus.h/.cpp        Shared I2C master (replaces Wire)
    │   └── co_adc.h/.cpp         CO-cell ADC with calibration (replaces analogReadMilliVolts)
    │
    └── ui/                       ── LVGL screens ──
        ├── ui_theme.h            Colour palette
        ├── ui_icons.h/.cpp       Vector icons drawn with LVGL primitives
        ├── ui_dashboard_chrome.h/.cpp  Shared top status bar + bottom sensor strip
        ├── ui_main_screen.h/.cpp       Dashboard A: AQI + circular fan gauges, mode badge
        ├── ui_main_screen_v2.h/.cpp    Dashboard B: 24 h trend + segmented fan meters, mode badge
        ├── ui_settings_screen.h/.cpp   Settings: airflow, schedule, Wi-Fi, engineer (ID, VSP), filter
        └── fonts/
            ├── ui_fonts.h        Font declarations
            └── ui_font_xs/sm/md/xxl.c  Malgun Gothic subsets (14/18/22/34 px, Latin + used Hangul)
```

---

## 2. Workflow

### 2.1 Build, flash, monitor

```bash
pio run                       # build (product)
pio run -t upload             # flash over COM7 (esptool, 115200)
pio device monitor            # serial log, 115200, DTR/RTS off
pio run -e esp32-s3-dev -t upload   # development build (test commands, below)
```

* Close the serial monitor before flashing (COM7 can only be opened once).
* Two builds from the same sources: `esp32-s3-devkitc-1` = product (default)
  and `esp32-s3-dev` = product + test serial commands (`shot`, `aim off/auto`,
  `bl`; list in `src/dev/dev_tools.h`). The development build prints
  `[DEV] DEV BUILD` at boot. Ship only the product build and do the last test
  before shipping on it.
* Screen capture (development build on the board): close the monitor, then
  click PlatformIO sidebar > PROJECT TASKS > `esp32-s3-dev` > Custom >
  Screen capture (~9 s, most of it PlatformIO starting), or double-click
  `tools/screenshot.cmd` (~3 s). The data goes at 921600 baud (115200 if
  that fails). The PNG goes to `screenshots/` (not in git) and opens. Command line:
  `python tools/screenshot.py` with PlatformIO's Python
  (`%USERPROFILE%\.platformio\penv\Scripts\python.exe`, has pyserial).
* RC status screen + capture in one window: double-click `tools/rc_status.cmd`
  (or Run Task "RC 상태 화면 (COM7)"). It shows the board state from the log;
  press S or Enter in it for a screen capture (~2 s, PNG opens). While it
  runs, `screenshot.cmd` and the sidebar button also work: they ask the
  status screen to take the picture instead of failing on the busy port.
  It also saves the whole serial log with the PC time to `logs/` (not in git,
  a new file per start). With no port given it finds the board's port itself
  (FTDI second channel).
* Same tool for another Windows PC (laptop): run
  `%LOCALAPPDATA%\Programs\Python\Python311\python.exe tools\make_laptop_kit.py`.
  It builds `dist/CendoriRC_Laptop.zip` (~9 MB, not in git) with its own
  Python and pyserial: unzip it there and double-click `RC_Status.cmd`.
* Screen capture with the serial monitor open: open the monitor of
  `esp32-s3-dev` and type `shot` + Enter (typing is not shown). The filter
  `monitor/filter_rcshot.py` hides the data lines and saves / opens the PNG
  (~9 s at the monitor's 115200 baud). Other log lines keep showing.
* Automatic backup (this PC): Windows Task Scheduler task
  `CendoriRC auto backup` runs `tools/auto_backup.py save` every 10 minutes.
  It stores every file git sees (committed and new, exact bytes, no `.pio`,
  no `screenshots/`) as a hidden snapshot `refs/backup/YYYYMMDD-HHMMSS`;
  branches, commits and the staging area are not touched, and a run with no
  change stores nothing. Snapshots older than 14 days are deleted.
  Log: `.git/auto_backup.log`. With PlatformIO's Python:
  * `python tools/auto_backup.py list [2026-12-16]` — snapshot times
  * Something broke, time unknown — start from the part:
    `history touch_buttons.cpp` (or a folder, `src/io`) lists the times it
    changed with +/- lines; `diff "14:30" touch_buttons.cpp` shows what is
    different now. A bare file name is searched.
  * `restore "2026-12-16 14:30" [PATH ...]` — copy of that moment (or only
    PATH) in `backup_restore/` (not in git), project untouched
  * `restore "14:30" [PATH ...] --here` — project files (or only PATH) back
    to that moment, the rest of the work stays. The state just before is
    stored first and an `undo:` line is printed. Files made later stay.
  * GitHub copy: once an hour the newest snapshot is uploaded to the private
    repository (remote `mine`, supershopcover/cendori-work) as branch
    `backup`, replaced each time (`push` = upload now). Only that branch is
    written. Upload problems (offline, login) are logged and retried; the
    local backup goes on.
  * Stop: `Unregister-ScheduledTask "CendoriRC auto backup"` (PowerShell).
* Any change to `platformio.ini` makes PlatformIO rebuild everything once
  (about 5 minutes).
* Change IDF options in `sdkconfig.defaults`, not in the generated `sdkconfig.*`.
* After adding new Korean text to the UI, add its code points to
  `tools/gen_fonts.sh` and run `bash tools/gen_fonts.sh`; otherwise the glyphs
  render blank.

### 2.2 Boot sequence (`main.cpp`)

1. `logResetReason()`, then the app task (16 KB stack, core 1).
2. `plc_link::holdQ5Off()` – GPIO19 LOW before anything else (Q5 on would kill PLC 5 V and the LCD).
3. Backlight at 50 % with soft-start ramp.
4. I2C bus, RGB LCD panel (PSRAM frame buffer + bounce buffer), LVGL, screens.
5. Touch keys, sensors (I2C scan, SCD40 detection), RS-485 diagnostics bring-up.
6. `RcController::init()` – load settings from NVS **before the first reply**; register the UI callback.
7. `plc_link::init()`, `plc_protocol::init()` – start listening to MAIN.

### 2.3 Main loop (`appLoop`, every ~5 ms)

```
touch::poll()                → button press → screen navigation / RcController commands
plc_protocol::poll()         → frames from MAIN → RcController::handleFrame()
                             → 140 ms later → RcController::buildReply() → plc_link TX
backlight::tick()            → soft-start ramp
sensors::poll()              → refreshLocalSensors() → bottom bar + RcController sensor cache
RcController::uiTick()       → link status, coalesced UI refresh, NVS save (2 s after change)
lv_timer_handler()           → LVGL draw
```

### 2.4 Control flow between UI, RC and MAIN

```
User key / settings OK
   └─► RcController::set*()  ──► RcDto changed (mutex) ──► notifyUi()
                                        │
MAIN sends D5/E5/D6/D7/E7 ──► plc_protocol ──► handleFrame() ──► RcDto updated ──► notifyUi()
                                        │
                            140 ms later: buildReply(header)
                                        │
                     C5 / time B5 / function B5 / normal B5 / B6 / B7 ──► MAIN
```

* **MAIN always speaks first; the RC only answers.** A UI action never transmits;
  the change goes out in the next reply.
* **The screen shows only `RcDto`**, which is exactly what the next B5 carries.
* While **LOCK** is on, every command except unlock is ignored.
* No valid frame for 5 s → "통신 끊김" (no link) shown; controls keep working and are
  sent when the link returns.

### 2.5 Physical keys

| Key | Dashboard | Settings |
|---|---|---|
| Power | Power on/off (`setPowerState`), backlight follows | same |
| Setting | Open settings | – |
| Left / Right | Switch dashboard A / B | Change the focused value |
| Up / Down | – | Move between menu items / rows |
| OK | – | Enter panel / send the focused row / save |
| Back | – | Cancel / leave panel / leave settings |

---

## 3. Updates done (complete list)

Baseline: commit `bfa3e79` – working Arduino-framework firmware. Everything
below is on `espidf-migration` and **not yet committed**.

### 3.1 Arduino → ESP-IDF migration

| Change | Files |
|---|---|
| Framework switched from Arduino to ESP-IDF; Arduino GFX library removed; PSRAM / flash / CPU / tick / USB settings moved into `sdkconfig.defaults` (octal PSRAM, 8 MB flash, 160 MHz, 1 kHz FreeRTOS tick, size optimisation, USB-Serial-JTAG off). | `platformio.ini`, `sdkconfig.defaults`, `sdkconfig.esp32-s3-devkitc-1` |
| IDF project + component CMake files; `-Os` on `esp_lcd_panel_rgb.c` to avoid a GCC 15 internal compiler error on Windows. | `CMakeLists.txt`, `src/CMakeLists.txt` |
| Build-flag fix script for mixed C/C++ sources under `-Werror`. | `scripts/fix_lang_flags.py` |
| LVGL tick from `esp_timer` instead of Arduino `millis()`. | `include/lv_conf.h` |
| Arduino shims: `millis/delay`, shared I2C bus (replaces Wire), CO ADC (replaces `analogReadMilliVolts`). | `src/port/*` |
| LCD driven by IDF `esp_lcd` RGB panel (16 MHz PCLK, PSRAM frame buffer, 10-line bounce buffer against tearing); LVGL flush wired to it; app runs in its own 16 KB task; reset reason logged at boot. | `src/main.cpp` |
| Drivers ported: touch keys, sensors, backlight, RS-485 link. | `src/io/*` |

### 3.2 Hardware / power fixes

| Change | Files |
|---|---|
| GPIO19 (PLC TX → Q5) held LOW from the earliest constructor and on every init; USB-JTAG pads disabled (USB on GPIO19/20 turned Q5 on and killed PLC 5 V / the LCD). | `plc_link.cpp`, `sdkconfig.defaults` |
| Backlight soft-start ramp so the boost converter's inrush doesn't stack with the PLC rectifier's and blank the panel. | `backlight.cpp/.h` |

### 3.3 PLC link to MAIN (internal protocol)

| Change | Files |
|---|---|
| New PLC transport on UART2 2400 8N1: RX inverted + XOR 0xFF (line idles LOW); TX inverted so idle keeps Q5 off; TX pin bound to the UART only while sending. | `plc_link.cpp/.h` |
| Dedicated UART event task timestamps every byte on arrival (real wire timing); 512-entry RX ring. | `plc_link.cpp` |
| Own-TX echo removal: only bytes timestamped inside TX + 20 ms are dropped (the old blanket flush also destroyed real bytes); echo compared with what was sent. | `plc_link.cpp` |
| Frame layer: 6-byte sliding window, known header + two's-complement checksum, burst timing / health / byte-count diagnostics, link timer `plcMsSinceLastFrame()`. | `plc_protocol.cpp/.h` |
| Frame structs and bit enums for D5/E5/B5, D6/B6, D7/E7/B7, D8, B8, D9, A6, C5. | `PLCStruct.h` (+ `FRAME_LEN`, `DEVICE_ID`, size checks) |
| Replies built from live RC state instead of the fixed `B5 00 01 01 00 49`; replies now also sent to D6 (B6) and D7/E7 (B7). | `plc_protocol.cpp` |
| RS-485 control path removed (confirmed it doesn't reach MAIN); UART1 kept for passive diagnostics only. | `ahu_protocol.*`, `ahu_link.*` |

### 3.4 RC state layer (new, `src/rc/`)

| Feature | Details |
|---|---|
| Shared state `RcDto` | mode, fan 0–3, bypass, heater, clean, auto, lock, exhaust, supply, sleep, dust, AI, device ID, start/stop reservation (≤ 24 h), VSP exhaust/supply L/M/H (0.1 V); received outdoor temp, MAIN CO2, error/alarm bits, filter remaining/usage, heater running, fire/bath/hood flags, external D8/D9 sensors, bypass-fan VSP; link status. Full copy ctor / `operator=`. |
| MAIN → state | `structConverter()` for D5, E5 (non-`FE` fields only), D6, D7/E7, D8, D9, A6. Only E5/E7 change settings. |
| State → MAIN | Normal B5, reservation time B5 (D2 = 6/7), function B5 (D2 = 8), C5 per changed fan, B6 / B7 / B8 from the RC's own sensors. |
| Reply priority after D5 | C5 → reservation time → function frame → normal B5 (control flag once after a local change). E5 always gets a B5 with the state *after* the E5. |
| UI commands | `setPowerState`, `setModeState`, `setVolumeState`, `setReservationState`, `setVspSetting`, `setFunctionState`, `setDeviceId`, `setDataCallback`, `setLocalSensors`, `getState`. Input validation; lock blocks all but unlock. |
| Threading | FreeRTOS mutex held only for field copy/change; `notifyUi()` posts one coalesced refresh handled by `uiTick()` in the UI task; PLC path never touches widgets. |
| Persistence | NVS blob (namespace `rc`, version 2), saved 2 s after the last change, loaded before the first reply; first-boot defaults: run, fan 1, heat recovery, ID 0x00. |
| Link status | > 5 s without a valid frame → `linkLost` → "통신 끊김". |
| Config | Every unconfirmed protocol detail behind a `#define` in `RcConfig.h`. |
| Logging | `"<HDR> RX: …"` per received frame, `"<HDR> TX: …"` per reply. |

### 3.5 Additional functions (spec section 9)

| Function | Details |
|---|---|
| Mode and fan independent | Mode change touches only mode bits; fan change touches only the fan; power off keeps the fan and power on restores it; UI fan is 1–3 only; E5 fan bits 0 keep the current fan (`E5_FAN0_KEEPS_FAN`). |
| One mode column | Ventilation / Bypass / Clean / Auto / **AI**, mutually exclusive (`applyUiMode`). AI is UI/state only for now (`AI_SETS_AUTO_BIT = 0`, not sent to MAIN); dropped automatically if MAIN sets contradicting mode bits. |
| Device ID 1–99 | Picker in Engineer → ID 설정; value used as-is in B5 Data1 (98 → `0x62`), checksum rebuilt; saved to NVS; default `0x00` until chosen. |
| Live mode / fan on the main screen | Both dashboards show the mode badge (or 정지) and fan level from `RcDto` only, refreshed after every change from any source. |

### 3.6 UI changes

| Screen | Change |
|---|---|
| Dashboards (A and B) | New `set_mode_badge()` and `set_fan_level()`; dashboard B fan meters are now live instead of a fixed demo level. |
| Top bar | Mode text (통신 끊김 / 정지 / 가동 예약 / 정지 예약 / mode name + LOCK); filter/fan status from MAIN's error bits; outdoor temperature from D5. |
| Bottom bar | RC's own sensors only; a missing sample shows `-1`. |
| Settings → Airflow | 5-way mode row + fan 약/중/강; OK sends via the controller; shows current state and "queued" / "LOCK ignored" result. Old RS-485 send/confirm/cooldown logic and the separate clean row removed. |
| Settings → Schedule | Start/stop reservation in 1–24 hours (was a clock time); sends via the controller. |
| Settings → Engineer → ID | 1–99 device ID picker (was RS-485 ID 0–15). |
| Settings → Engineer → VSP | Shows the stored VSP voltages from the RC state. |

### 3.7 Sensors

Already in the baseline (unchanged in behaviour, only ported to the IDF I2C
shim): SGP40 with the Sensirion VOC Gas Index Algorithm, PM2012 on I2C 0x28,
SCD40 stop-then-start at boot.

| Change | Details |
|---|---|
| Port | Wire / `analogReadMilliVolts` replaced by `port/i2c_bus` and `port/co_adc`. |
| SCD40 (CO2) | **Address fix:** auto-detects 0x62 (datasheet) or 0x64 via a CRC-checked serial-number read; logs `SCD4x found / bad CRC / NOT FOUND`; logs "no data ready for > 15 s" instead of failing silently. |
| Sensor cache to RC | `refreshLocalSensors()` feeds the RC's own readings to B6/B7/B8; a missing sample is flagged, shown as `-1`, and sent as `0x00`. |

### 3.8 Old RC (SHR-L2) functions

The room controller's functions (reservation, modes and auto mode, filter,
error codes, VSP, heater, ID, outdoor temperature) are described in
[`docs/rc_function_spec.md`](docs/rc_function_spec.md), which follows the
structure of the SHR-L2 approval document. The screens, keys and messages
are described in [`docs/rc_ui_guide.md`](docs/rc_ui_guide.md).

Fonts were regenerated with 6 new glyphs (값 류 여 잔 침 히) via
`tools/gen_fonts.sh`. The NVS settings blob is now version 3 (reservation
minutes, filter initial value, bypass VSP), so the first boot after upgrading
starts from defaults.

### 3.9 Documentation

* `docs/rc_plc_layer.md` – full RC/PLC design and function reference.
* `README.md` – this file.

---

## 4. Verification status

| Item | Status |
|---|---|
| Firmware build | ✅ builds cleanly |
| Frame builders (B5 variants, C5, B6, B7, A6/D5/E5 parsing, mode/fan/ID cases) | ✅ host test, expected bytes match (see `docs/rc_plc_layer.md` §12) |
| Default reply `B5 00 01 01 00 49` | ✅ MAIN acts on it (line-verified earlier) |
| Device ID, mode/fan independence, AI, main-screen live values | ⏳ not yet tested on hardware |
| SCD40 address detection | ⏳ not yet tested – check `[SEN] SCD4x …` in the boot log |

## 5. Open items

* Reservation time unit on the wire (`RC_RESERVE_TX_UNIT_MIN`): the protocol
  document says whole hours; the old RC used 10-minute steps. Check on the line.
* Filter frame (B5 Data2 = 5, Data4 = initial value) is unconfirmed.
* Sleep has no timer yet (the old RC manual shows a time on the sleep screen
  without describing it).
* VOC levels (Table 1) are in ppb (old SGP30); our SGP40 gives an index, so
  VOC is not used by auto mode.

* Confirm each `RcConfig.h` switch on the line (control flag, reservation frame
  order, function frame, D6 → B6/B8, filter-usage format).
* After choosing a device ID, confirm MAIN still obeys a fan change (MAIN's ID must match).
* No UI yet for lock, heater, exhaust, supply, sleep, dust, VSP voltage editing.
* AI mode has no logic yet and is not sent to MAIN.
* An E5 from MAIN changing the same field before the next B5 overrides a local change.
* B6 reports CO2 = 0 before the first SCD40 sample (protocol has no "no data" value).
* `plc_protocol`'s old `request*()` / `desired()` API is unused but still present.
* The 140 ms blocking reply delay in `plc_protocol` slows UI refresh.
* All work is uncommitted on `espidf-migration`.

---

## 6. Positive / negative pressure mode (양압 / 음압)

Code: `src/rc/RcPressure.{h,cpp}` (calculation), `RcController::applyPressureSetup`
/ `syncPressureVsp` / `evaluatePressureBoost`, values in `src/rc/RcConfig.h` (`RC_PRESS_*`,
`RC_FAN_*`). This mode is RC-only: MAIN's protocol has no pressure mode.

### 6.1 The idea

The ERV has two fans:

* **Supply fan** – blows fresh air **into** the room.
* **Exhaust fan** – sucks air **out** of the room.

Normally both run at the same speed, so the room is balanced.

* **양압 (positive)** – supply runs a little **faster** than exhaust. More air goes in
  than out, so the extra air escapes through door gaps and outside dirt / smells
  cannot get in. Used for offices.
* **음압 (negative)** – exhaust runs a little **faster** than supply. More air goes out
  than in, so air is pulled in through door gaps and the room's smell cannot get
  out. Used for restrooms.

Pressure mode = run one fan a little faster than the other. MAIN only receives a
normal mode (전열, or 바이패스 for the bypass variant), a fan speed, and a VSP
(fan voltage) table in which supply and exhaust differ.

### 6.2 What the user sets

Room **size is not used**. The user picks only:

1. 양압 or 음압 (and the path: 전열 or 바이패스),
2. the room type – the list depends on step 1,
3. the number of people (or toilets for a restroom).

| Pressure | Room type | Airflow per unit | Margin | Count |
|---|---|---|---|---|
| 양압 | Open office (개방형 사무실) | 32 m³/h per person | 8 % | 1–99 people |
| 양압 | Meeting room (회의실) | 32 m³/h per person | 5 % | 1–99 people |
| 양압 | Private office (개인 사무실) | 32 m³/h per person | 5 % | 1–99 people |
| 음압 | Restroom (화장실) | 90 m³/h per toilet | 10 % | 1–20 toilets |
| 음압 | Other room (기타 공간) | 32 m³/h per person | 10 % | 1–99 people |

The margin is fixed by the room type; the count does not change it.

A restroom cannot be set to 양압 – after choosing 양압 the wizard only lists the
office rooms (`RC::pressureRooms(kind)`). Positive pressure in a restroom would
push the smell out of the door into the corridor. To allow other combinations,
add rows to `kPositiveRooms` / `kNegativeRooms` in `RcPressure.cpp`.

### 6.3 Algorithm

**Step 1 – faster fan airflow**

```
strong = count × per_unit
if strong < 50  → strong = 50          (RC_PRESS_MIN_M3H)
round strong UP to a multiple of 5     (RC_PRESS_ROUND_M3H)
if strong > 500 → strong = 500, show "장치 용량 부족" (unit too small)  (RC_FAN_RATED_M3H)
```

| Room type | Count | Faster fan |
|---|---|---|
| Offices / other room | 1 person | 50 m³/h (minimum) |
| | 2–15 people | 32 × people, rounded up to 5 |
| | 16 or more | 500 m³/h (unit full) |
| Restroom | 1–5 toilets | 90 × toilets |
| | 6 or more | 500 m³/h (unit full) |

**Step 2 – slower fan airflow**

```
weak = strong ÷ (1 + margin %)
round weak DOWN to a multiple of 5
if weak > strong − 5 → weak = strong − 5   (always at least 5 m³/h difference)
```

Because of the rounding, small rooms get a larger real margin than the table
(1 person: 50 / 45 = 11 % instead of 8 %). From about 5 people the real margin is
close to the set %.

**Step 3 – which fan is faster**

* 양압: supply = strong, exhaust = weak.
* 음압: exhaust = strong, supply = weak.

**Step 4 – fan speed (chosen by the RC, speed keys are locked)**

| Condition | Speed sent to MAIN | Airflow |
|---|---|---|
| Normal | 약 | supply / exhaust from steps 1–3 |
| CO₂ > 1000 ppm for 5 min | 중 | both × 1.2; if the faster one passes 500, both are scaled down to keep the ratio |
| CO₂ < 800 ppm for 10 min | back to 약 | normal |
| Sleep mode | 약 | normal, no boost |

강 holds the same values as 중. The boost needs the RC's CO₂ sensor.

**Step 5 – airflow → fan voltage (VSP)**

```
volts = 0.5 V + airflow × (4.9 V ÷ 500)    rounded to 0.05 V, limited to 0.55 … 5.45 V
if both fans end up at the same voltage → faster fan +0.05 V
```

The RC sends these as the 약 (normal) and 중 / 강 (boost) values of MAIN's VSP table
(C5 frames) for the chosen path. When the user leaves pressure mode the original
VSP table is sent back.

### 6.4 Examples

**Open office, 10 people, 양압**

1. strong = 10 × 32 = 320 m³/h → supply
2. weak = 320 ÷ 1.08 = 296.3 → 295 m³/h → exhaust
3. Normal (약): 320 in / 295 out → 3.65 V / 3.40 V
4. CO₂ boost (중): 384 in / 354 out → 4.25 V / 3.95 V
5. 25 m³/h more air goes in than out → it leaks out of the door → positive pressure.

**Restroom, 2 toilets, 음압**

1. strong = 2 × 90 = 180 m³/h → exhaust
2. weak = 180 ÷ 1.10 = 163.6 → 160 m³/h → supply
3. 20 m³/h more air goes out than in → air is pulled in at the door → the smell
   stays inside and leaves through the exhaust.

### 6.5 Full tables (current values)

Volts are supply / exhaust.

**양압 – Open office (+8 %)**

| People | 약 supply / exhaust m³/h | Volts | 중 (boost) supply / exhaust | Volts |
|---|---|---|---|---|
| 1 | 50 / 45 | 1.00 / 0.95 | 60 / 54 | 1.10 / 1.05 |
| 2 | 65 / 60 | 1.15 / 1.10 | 78 / 72 | 1.25 / 1.20 |
| 3 | 100 / 90 | 1.50 / 1.40 | 120 / 108 | 1.70 / 1.55 |
| 4 | 130 / 120 | 1.75 / 1.70 | 156 / 144 | 2.05 / 1.90 |
| 5 | 160 / 145 | 2.05 / 1.90 | 192 / 174 | 2.40 / 2.20 |
| 6 | 195 / 180 | 2.40 / 2.25 | 234 / 216 | 2.80 / 2.60 |
| 7 | 225 / 205 | 2.70 / 2.50 | 270 / 246 | 3.15 / 2.90 |
| 8 | 260 / 240 | 3.05 / 2.85 | 312 / 288 | 3.55 / 3.30 |
| 9 | 290 / 265 | 3.35 / 3.10 | 348 / 318 | 3.90 / 3.60 |
| 10 | 320 / 295 | 3.65 / 3.40 | 384 / 354 | 4.25 / 3.95 |
| 11 | 355 / 325 | 4.00 / 3.70 | 426 / 390 | 4.65 / 4.30 |
| 12 | 385 / 355 | 4.25 / 4.00 | 462 / 426 | 5.05 / 4.65 |
| 13 | 420 / 385 | 4.60 / 4.25 | 500 / 458 | 5.40 / 5.00 |
| 14 | 450 / 415 | 4.90 / 4.55 | 500 / 461 | 5.40 / 5.00 |
| 15 | 480 / 440 | 5.20 / 4.80 | 500 / 458 | 5.40 / 5.00 |
| 16+ | 500 / 460 (unit too small) | 5.40 / 5.00 | same | 5.40 / 5.00 |

**양압 – Meeting room / Private office (+5 %, identical)**

| People | 약 supply / exhaust m³/h | Volts | 중 (boost) supply / exhaust | Volts |
|---|---|---|---|---|
| 1 | 50 / 45 | 1.00 / 0.95 | 60 / 54 | 1.10 / 1.05 |
| 2 | 65 / 60 | 1.15 / 1.10 | 78 / 72 | 1.25 / 1.20 |
| 3 | 100 / 95 | 1.50 / 1.45 | 120 / 114 | 1.70 / 1.60 |
| 4 | 130 / 120 | 1.75 / 1.70 | 156 / 144 | 2.05 / 1.90 |
| 5 | 160 / 150 | 2.05 / 1.95 | 192 / 180 | 2.40 / 2.25 |
| 6 | 195 / 185 | 2.40 / 2.30 | 234 / 222 | 2.80 / 2.70 |
| 7 | 225 / 210 | 2.70 / 2.55 | 270 / 252 | 3.15 / 2.95 |
| 8 | 260 / 245 | 3.05 / 2.90 | 312 / 294 | 3.55 / 3.40 |
| 9 | 290 / 275 | 3.35 / 3.20 | 348 / 330 | 3.90 / 3.75 |
| 10 | 320 / 300 | 3.65 / 3.45 | 384 / 360 | 4.25 / 4.05 |
| 11 | 355 / 335 | 4.00 / 3.80 | 426 / 402 | 4.65 / 4.45 |
| 12 | 385 / 365 | 4.25 / 4.10 | 462 / 438 | 5.05 / 4.80 |
| 13 | 420 / 400 | 4.60 / 4.40 | 500 / 476 | 5.40 / 5.15 |
| 14 | 450 / 425 | 4.90 / 4.65 | 500 / 472 | 5.40 / 5.15 |
| 15 | 480 / 455 | 5.20 / 4.95 | 500 / 473 | 5.40 / 5.15 |
| 16+ | 500 / 475 (unit too small) | 5.40 / 5.15 | same | 5.40 / 5.15 |

**음압 – Restroom (−10 %, count = toilets)**

| Toilets | 약 supply / exhaust m³/h | Volts | 중 (boost) supply / exhaust | Volts |
|---|---|---|---|---|
| 1 | 80 / 90 | 1.30 / 1.40 | 96 / 108 | 1.45 / 1.55 |
| 2 | 160 / 180 | 2.05 / 2.25 | 192 / 216 | 2.40 / 2.60 |
| 3 | 245 / 270 | 2.90 / 3.15 | 294 / 324 | 3.40 / 3.70 |
| 4 | 325 / 360 | 3.70 / 4.05 | 390 / 432 | 4.30 / 4.75 |
| 5 | 405 / 450 | 4.45 / 4.90 | 450 / 500 | 4.90 / 5.40 |
| 6+ | 450 / 500 (unit too small) | 4.90 / 5.40 | same | 4.90 / 5.40 |

**음압 – Other room (−10 %)**

| People | 약 supply / exhaust m³/h | Volts | 중 (boost) supply / exhaust | Volts |
|---|---|---|---|---|
| 1 | 45 / 50 | 0.95 / 1.00 | 54 / 60 | 1.05 / 1.10 |
| 2 | 55 / 65 | 1.05 / 1.15 | 66 / 78 | 1.15 / 1.25 |
| 3 | 90 / 100 | 1.40 / 1.50 | 108 / 120 | 1.55 / 1.70 |
| 4 | 115 / 130 | 1.65 / 1.75 | 138 / 156 | 1.85 / 2.05 |
| 5 | 145 / 160 | 1.90 / 2.05 | 174 / 192 | 2.20 / 2.40 |
| 6 | 175 / 195 | 2.20 / 2.40 | 210 / 234 | 2.55 / 2.80 |
| 7 | 200 / 225 | 2.45 / 2.70 | 240 / 270 | 2.85 / 3.15 |
| 8 | 235 / 260 | 2.80 / 3.05 | 282 / 312 | 3.25 / 3.55 |
| 9 | 260 / 290 | 3.05 / 3.35 | 312 / 348 | 3.55 / 3.90 |
| 10 | 290 / 320 | 3.35 / 3.65 | 348 / 384 | 3.90 / 4.25 |
| 11 | 320 / 355 | 3.65 / 4.00 | 384 / 426 | 4.25 / 4.65 |
| 12 | 350 / 385 | 3.95 / 4.25 | 420 / 462 | 4.60 / 5.05 |
| 13 | 380 / 420 | 4.20 / 4.60 | 452 / 500 | 4.95 / 5.40 |
| 14 | 405 / 450 | 4.45 / 4.90 | 450 / 500 | 4.90 / 5.40 |
| 15 | 435 / 480 | 4.75 / 5.20 | 453 / 500 | 4.95 / 5.40 |
| 16+ | 450 / 500 (unit too small) | 4.90 / 5.40 | same | 4.90 / 5.40 |

### 6.6 Known limits / to confirm on site

* ⚠ **Unconfirmed values** in `RcConfig.h`: 32 / 90 m³/h per unit, the margins,
  500 m³/h rated airflow, and the straight 0.5 V → 5.4 V airflow-to-voltage line.
  With the real fan curve of the ERV model every number above changes.
* Small rooms (1–2 people) differ by only 5 m³/h (≈ 0.05 V) – the fans may not
  produce a real pressure difference.
* From about 13 people (or 5 toilets) the faster fan is already near 500 m³/h, so
  the CO₂ boost adds little or nothing.
* Meeting room and private office give identical results.
#   C e n d o r i R c o n t r o l l e r  
 