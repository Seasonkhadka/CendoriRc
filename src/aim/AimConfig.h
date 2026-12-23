/*
 * Samsung AIM-A19N (Modbus RTU repeater) - every tunable and every value
 * still unconfirmed (⚠) lives here. Change after field testing.
 *
 * Sources: Samsung 2024 SAC Control System Installation Guidebook (register
 * map), our bench test (timing), UI request deck 2026-11-09.
 */
#pragma once

// ---- Port (only this block knows which UART / pins the AIM is on) ----
// Today the board has one RS-485 transceiver (U10 on UART1). 기기 설정 >
// 삼성 연동 (NVS), see AimLink.h:
//   AUTO (default) / ON: the port is only for the AIM (8E1, Modbus master);
//        the PC protocol never runs. AUTO probes 1..15 for 10 s at boot and
//        again only when the user turns the AC on (no periodic scan).
//   OFF: PC protocol only; no AIM traffic.
// A board with a second RS-485 port sets AIM_SHARES_PC_PORT 0 and its own pins.
#define AIM_UART_NUM				1
#define AIM_PIN_TX					17
#define AIM_PIN_RX					18
#define AIM_PIN_DE					48		// HIGH = transmit
#define AIM_BAUD					9600	// 8 data, EVEN parity, 1 stop (fixed by the AIM)
#define AIM_SHARES_PC_PORT			1

// ---- Address ----
#define AIM_ADDR_MIN				1		// rotary dial on the AIM, 0 not allowed
#define AIM_ADDR_MAX				15
#define AIM_ADDR_DEFAULT			1

// ---- Start-up, scan and retry ----
#define AIM_BOOT_DELAY_MS			10000	// after boot, before the first AIM frame (AIM boots slower than the RC)
#define AIM_RETRY_MS				15000	// port would not open: try again after this
#define AIM_LOST_GRACE_MS			30000	// after 3 misses, keep polling this long before 통신 끊김
#define AIM_DETECT_PERIOD_MS		30000	// scan of addresses 1..15 while no AIM answers (AUTO and ON)
#define AIM_DETECT_TIMEOUT_MS		300		// per address in a scan

// ---- PLC window (user spec 2026-12-22) ----
// PLC cycle (main-board spec, 2400 8N1): 충전 100 ms -> main TX 50 ms -> 충전
// 100 ms -> RC reply 50 ms -> 충전 100 ms, about every 350 ms. AIM frames go
// only in the 충전 window right after our PLC reply ends: at most one request
// per PLC cycle, started within AIM_WINDOW_START_MS of the reply end, and the
// whole request + answer done by AIM_WINDOW_MS after it. A late answer is
// dropped (the request is tried again next cycle); it is still listened for
// (nothing sent) up to AIM_MEASURE_MS so the log shows its delay. No PLC burst
// for AIM_PLC_SYNC_MS: no AIM frame at all until the bursts are back.
#define AIM_PLC_WINDOW				1		// 0 = old free timing
#define AIM_WINDOW_MS				90
#define AIM_WINDOW_START_MS			10
#define AIM_PLC_SYNC_MS				1000
#define AIM_MEASURE_MS				300
// A request waits this long for a window while PLC sync holds (site 12-22:
// one burst every ~0.7 s and some cycles have no reply, so 1 s was too short).
#define AIM_WINDOW_WAIT_MS			3000
// AUTO, no AIM yet: addresses are probed for this long at boot (after
// AIM_BOOT_DELAY_MS) and when the user turns the AC on; then nothing is sent
// (no periodic scan). A pass already started finishes.
#define AIM_PROBE_MS				10000

// ---- Bus timing (bench: reply 95-110 ms) ----
#define AIM_GAP_MS					250		// silence after a reply before the next request (AIM needs >= 200)
#define AIM_REPLY_TIMEOUT_MS		500
#define AIM_TRIES					3		// per request; all failed -> retry after AIM_RETRY_MS
#define AIM_POLL_MS					3000	// start of one poll cycle to the next
#define AIM_WRITE_DEBOUNCE_MS		400		// quick ▲▲▲: only the last value is sent
#define AIM_VERIFY_DELAY_MS			2000		// write -> read-back (bench: AC took 5-8 s for mode/fan)
#define AIM_VERIFY_TRIES			5		// read-backs after the first send before "apply failed" (~10 s)
// Mode / fan: the AC echoes the write but may ignore it (bench 2026-12-11:
// 6 of 8 changes to or from heat, the same write was taken later). So it is
// sent again AIM_RESEND_GAP_MS after the last send. Only the first send gets
// read-backs: after that the poll cycle (reg 2-6 every AIM_POLL_MS) shows when
// the AC takes it, so a resend adds one frame to the bus and nothing more.
// Mode asked while the AC is off: sent once, then held (no resend while off)
// and sent again as soon as the AC is on. The fan is resent while off too, on
// the same gap and limit (user 2026-12-17); the AC stays off.
#define AIM_RESEND_GAP_MS			20000
#define AIM_SENDS					4		// fan (not heating): ~80 s before "apply failed"
// Mode, except cool <-> heat: sent every AIM_RESEND_GAP_MS with no limit until the AC
// takes it (stops on a new choice, AC switched off, handheld change, link lost). 0 = no limit.
#define AIM_MODE_SENDS				0
// Cool <-> heat: the outdoor unit may hold the changeover (compressor
// protection, another indoor unit in the other mode), so it is sent every
// 30 s with no limit, same stop conditions as the other modes. "변경 불가"
// only if the AC takes a third mode by itself. 0 = no limit.
#define AIM_CHANGEOVER_SENDS		0
#define AIM_CHANGEOVER_GAP_MS		30000
// Fan / set temp asked while a mode change is applying wait until the AC has
// the mode (it ignores them meanwhile). Held at most this long after the mode
// was asked (user 2026-12-17: 4 min; on site cool <-> heat took 1.5-2.5 min),
// then sent anyway under their own rules, so they never wait forever behind a
// mode the AC does not take.
#define AIM_HOLD_MAX_MS				240000
// Fan while the AC heats: one send, no retries (warm start / defrost holds
// the fan). Not taken -> the AC's own fan is shown after AIM_VERIFY_TRIES.
// Only while the AC is on: off in heat mode, the fan gets the usual sends
// (user 2026-12-17).

// ---- AC values ----
#define AIM_TEMP_STEP_X10			10		// ⚠ 5 if the AC accepts 0.5 °C
#define AIM_TEMP_COOL_MIN_X10		180		// cool / auto / dry
#define AIM_TEMP_HEAT_MIN_X10		160
#define AIM_TEMP_MAX_X10			300
#define AIM_FAN_STEPS				4		// 0 auto, 1 약, 2 중, 3 강 (AIM manual; user 2026-12-17)
#define AIM_BUZZER_ON_VALUE			1		// ⚠ 2022 manual says 0 = on; verify
#define AIM_FEATURE_SWING			0		// ⚠ reg 5: duct units may not support it
#define AIM_FEATURE_PURIFY			0		// ⚠ reg 16: may not be supported (not polled when 0)

// ---- Unit type (reg 1) ⚠ ----
#define AIM_UNIT_ERV_MIN			0x64
#define AIM_UNIT_ERV_MAX			0x66
#define AIM_UNIT_ERV_PLUS			0x6C

// ---- Compressor protection: Source::Schedule / Auto only (user is never limited) ----
#define AIM_COMP_MIN_RUN_S			180		// ⚠ placeholder until the control spec
#define AIM_COMP_MIN_STOP_S			180		// ⚠ placeholder

// ---- UI ----
#define AIM_FOCUS_IDLE_S			30		// ⚠ card frame drops after this without a key
#define AIM_LOST_POPUP_S			10		// lost-link popup closes by itself
#define AIM_SEARCH_POPUP_S			180		// still searching after this = lost (AIM's own 3 min)
#define AIM_ERROR_HISTORY			10		// recent AC errors kept in NVS

// ---- Debug ----
#define AIM_LOG_FRAMES				1		// every [AIM] tx / rx frame in hex + result (ON while bench testing)
// TEMP 로그 확인용 와이파이 (임시). STA 붙으면 http://<설정 IP>:8080/aimlog
// 시리얼 없이 모드 쓰기 vs AIM이 읽은 값을 보기 위함. 끝나면 이 값을 0.
#define AIM_WIFI_LOG				1
#define AIM_WIFI_LOG_PORT			8080
