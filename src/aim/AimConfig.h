/*
 * Samsung AIM-A19N (Modbus RTU repeater) - every tunable and every value
 * still unconfirmed (⚠) lives here. Change after field testing.
 *
 * Sources: Samsung 2024 SAC Control System Installation Guidebook (register
 * map), our bench test (timing), UI request deck 2026-11-09.
 */
#pragma once

// ---- Port (only this block knows which UART / pins the AIM is on) ----
// Today the board has one RS-485 transceiver (U10 on UART1), shared with the
// PC monitoring protocol: Samsung link ON takes the port over (8E1 master)
// and stops rs485_link; OFF gives it back. A board with a second RS-485 port
// sets AIM_SHARES_PC_PORT 0 and its own pins.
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

// ---- Auto-detect (link mode AUTO, the default) ----
// While the link is not active, the port is briefly switched to 8E1 and
// addresses 1..15 are probed (one read of reg 0 each). A reply turns the
// link on with that address. Only while the PC protocol has been quiet.
// An auto-found link that gets no reply at all for RELEASE_S gives the
// port back to the PC protocol and detection resumes.
#define AIM_DETECT_FIRST_S			3		// first probe after boot
#define AIM_DETECT_PERIOD_S			120		// next probe while nothing found (every boot probes too)
#define AIM_DETECT_PC_IDLE_S		10		// skip probing if a PC frame came this recently
#define AIM_DETECT_TIMEOUT_MS		300		// per address
#define AIM_DETECT_RELEASE_S		120

// ---- Bus timing (bench: reply 95-110 ms) ----
#define AIM_GAP_MS					250		// silence after a reply before the next request (AIM needs >= 200)
#define AIM_REPLY_TIMEOUT_MS		500
#define AIM_TRIES					3		// per request; all failed -> link "no reply"
#define AIM_POLL_MS					3000	// start of one poll cycle to the next
#define AIM_WRITE_DEBOUNCE_MS		400		// quick ▲▲▲: only the last value is sent
#define AIM_VERIFY_DELAY_MS			2000		// write -> read-back (bench: AC took 5-8 s for mode/fan)
#define AIM_VERIFY_TRIES			5		// read-backs before "apply failed" (~10 s)

// ---- AC values ----
#define AIM_TEMP_STEP_X10			10		// ⚠ 5 if the AC accepts 0.5 °C
#define AIM_TEMP_COOL_MIN_X10		180		// cool / auto / dry
#define AIM_TEMP_HEAT_MIN_X10		160
#define AIM_TEMP_MAX_X10			300
#define AIM_FAN_STEPS				4		// ⚠ 0 auto, 1 breeze, 2 low, 3 high - verify labels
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
#define AIM_FOCUS_IDLE_S			30		// ⚠ focus returns to the AC block
#define AIM_LOST_POPUP_S			10		// lost-link popup closes by itself
#define AIM_SEARCH_POPUP_S			180		// still searching after this = lost (AIM's own 3 min)
#define AIM_ERROR_HISTORY			10		// recent AC errors kept in NVS

// ---- Debug ----
#define AIM_LOG_FRAMES				1		// [AIM] tx / rx hex on the console
