/*
 * Samsung AC control - the one API for the UI, schedules and (later) AI.
 *
 * Owns the AimClient, the "aim" task that talks to the AIM-A19N, the RS-485
 * port hand-over (AIM_SHARES_PC_PORT) and the NVS settings ("aim").
 * All calls are thread-safe and never wait on the bus: setters queue the
 * change and return; state comes back through snapshot() / takeEvents().
 *
 * Link mode (NVS): OFF never touches the port; ON always owns it; AUTO
 * (default) keeps the PC protocol on the port and probes for an AIM every
 * AIM_DETECT_PERIOD_S - found -> link active, gone (no reply for
 * AIM_DETECT_RELEASE_S) -> port back to the PC protocol.
 * Link not active: snapshot().link == Link::Off.
 */
#pragma once

#include <stdint.h>

#include "AcState.h"
#include "AimClient.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

struct AcErrorRecord {
  uint16_t code;
  uint32_t epoch;  // 0 = clock not set
};

class AcController {
public:
  static AcController &instance();

  // Loads NVS and starts the task. If the link is ON the task takes the
  // port, so call it instead of (not after) rs485_link::init() in that case.
  void init();

  // ---- Settings (engineer mode, saved in NVS) ----
  enum class LinkMode : uint8_t { Off = 0, On = 1, Auto = 2 };
  LinkMode linkMode() const { return (LinkMode)m_cfg.mode; }
  void setLinkMode(LinkMode m);
  static const char *linkModeName(LinkMode m);
  // The link owns the port right now (ON, or AUTO and an AIM was found).
  bool enabled() const { return m_active; }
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
  void autoDetect();
  int probe();  // AIM address that answers, 0 = none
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
  volatile bool m_portDirty = true;  // enabled / address changed: task re-applies
  bool m_portOpen = false;
  volatile bool m_active = false;   // link owns the port
  volatile bool m_autoFound = false; // AUTO: an AIM answered the probe
  uint32_t m_nextDetectMs = AIM_DETECT_FIRST_S * 1000u;
  uint32_t m_noReplySinceMs = 0;    // AUTO: link NoReply since (0 = not)
  uint32_t m_uiEvents = 0;
  uint16_t m_lastError = 0;
  AcErrorRecord m_hist[AIM_ERROR_HISTORY] = {};
  int m_histCount = 0;
};
