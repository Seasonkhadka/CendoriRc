/*
 * Samsung AC control - the one API for the UI, schedules and (later) AI.
 *
 * Owns the AimClient, the "aim" task that talks to the AIM-A19N, the AimLink
 * (port + boot delay) and the NVS settings ("aim").
 * All calls are thread-safe and never wait on the bus: setters queue the
 * change and return; state comes back through snapshot() / takeEvents().
 *
 * Link mode (NVS, installer setting, default AUTO) - details in AimLink.h.
 * The RS-485 port is the AIM's in AUTO and ON; the PC protocol runs only in OFF.
 *   AUTO: from 10 s after boot an AIM scan of addresses 1..15 every 30 s;
 *         found -> link in use for good (silent: retried every 15 s).
 *   ON  : polling + scan from 10 s after boot, never gives up.
 *   OFF : PC protocol only, no AIM traffic.
 * Link not in use: snapshot().link == Link::Off.
 */
#pragma once

#include <stdint.h>

#include "AcState.h"
#include "AimClient.h"
#include "AimLink.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

struct AcErrorRecord {
  uint16_t code;
  uint32_t epoch;  // 0 = clock not set
};

class AcController {
public:
  static AcController &instance();

  // Loads NVS and starts the task. Call rs485_link::init() only when
  // linkMode() is OFF (main.cpp): in AUTO and ON the port is the AIM's.
  void init();

  // ---- Settings (engineer mode, saved in NVS) ----
  using LinkMode = aim::LinkMode;
  LinkMode linkMode() const { return (LinkMode)m_cfg.mode; }
  void setLinkMode(LinkMode m);
  static const char *linkModeName(LinkMode m);
  // AIM link in use: ON (also while waiting / searching), or AUTO and an
  // AIM was found. The AC screens and menu items follow this.
  bool enabled() const { return m_active; }
  // AUTO, no AIM yet: a probe is running (boot, or after the AC was turned on).
  bool probing() const { return m_probing; }
  uint8_t address() const { return m_cfg.addr; }
  bool setAddress(uint8_t addr);  // 1..15, restarts the link
  bool swingSupported() const { return m_cfg.swing; }
  bool purifySupported() const { return m_cfg.purify; }
  void setFeatures(bool swing, bool purify);

  // ---- State ----
  aim::AcState snapshot();
  uint32_t takeEvents();  // aim::EV_* since the last call (UI task)
  aim::Stats stats();

  // ---- Control (Source::User unless the caller is a schedule / AI) ----
  aim::Result setPower(bool on, aim::Source s = aim::Source::User);
  aim::Result setMode(aim::Mode m, aim::Source s = aim::Source::User);
  aim::Result setTempX10(int t, aim::Source s = aim::Source::User);
  aim::Result setFan(uint8_t fan, aim::Source s = aim::Source::User);
  aim::Result setSwing(bool on);
  aim::Result setPurify(bool on);
  aim::Result clearFilterAlarm();
  aim::Result setRemoteAllowed(bool allowed);  // engineer setting only
  aim::Result setBuzzer(bool on);
  uint32_t powerGuardLeftMs(bool on);

  // ---- Engineer ----
  bool requestTest();
  bool testBusy();
  void testRows(aim::TestRow out[aim::REG_COUNT]);
  int errorHistory(AcErrorRecord *out, int max);  // newest first
  void clearErrorHistory();

private:
  struct Cfg {
    uint8_t ver;
    uint8_t mode;  // LinkMode
    uint8_t addr;
    uint8_t swing;
    uint8_t purify;
  };

  AcController() = default;
  static void taskEntry(void *arg);
  void taskLoop();
  void applyPortState();
  void handleEvents(uint32_t ev, const aim::AcState &s);
  void loadCfg();
  void saveCfg();
  void loadHistory();
  void saveHistory();
  aim::Result logResult(const char *what, int value, aim::Result r);
  void lock() { xSemaphoreTake(m_mutex, portMAX_DELAY); }
  void unlock() { xSemaphoreGive(m_mutex); }

  SemaphoreHandle_t m_mutex = nullptr;
  aim::AimClient m_cli;
  Cfg m_cfg = {2, (uint8_t)LinkMode::Auto, AIM_ADDR_DEFAULT, AIM_FEATURE_SWING, AIM_FEATURE_PURIFY};
  aim::AimLink *m_link = nullptr;      // created in init() (needs the UART transport)
  volatile bool m_modeDirty = false;   // link mode changed: task hands the port over
  volatile bool m_addrDirty = false;   // address changed: task restarts the client
  volatile bool m_active = false;      // AimLink::active()
  volatile bool m_probing = false;     // AimLink::probing()
  bool m_powerOnPending = false;       // AC on asked before the AIM was found (probe running)
  bool m_syncLost = false;             // PLC sync lost: no AIM frames (logged once)
  uint32_t m_uiEvents = 0;
  uint16_t m_lastError = 0;
  AcErrorRecord m_hist[AIM_ERROR_HISTORY] = {};
  int m_histCount = 0;
};
