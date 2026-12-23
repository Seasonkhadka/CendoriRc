#include "AcController.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "esp_timer.h"
#include "exhibit/Exhibit.h"
#include "freertos/task.h"
#include "io/aim_uart.h"
#include "io/plc_window.h"
#include "io/rs485_link.h"
#include "net/AimWifiLog.h"
#include "port/nvs_util.h"

using namespace aim;

namespace {

const char *kNvsNs = "aim";
const char *kNvsCfg = "cfg";
const char *kNvsHist = "errh";
constexpr uint8_t kCfgVer = 2;  // mode OFF / ON / AUTO

aim_uart::UartTransport s_port({AIM_UART_NUM, AIM_PIN_TX, AIM_PIN_RX, AIM_PIN_DE, AIM_BAUD});

// The PC protocol on the shared port (runs only in OFF), for AimLink.
class RsPcPort : public PcPort {
public:
  void stop() override { rs485_link::stop(); }
  void start() override { rs485_link::start(); }
};
RsPcPort s_pc;

uint32_t nowMs() { return (uint32_t)(esp_timer_get_time() / 1000); }

const char *modeName(Mode m) {
  static const char *n[] = {"auto", "cool", "dry", "fan", "heat"};
  return (uint8_t)m <= 4 ? n[(uint8_t)m] : "?";
}

// Every frame on the bus (AIM_LOG_FRAMES): kind, TX, RX, result.
// Write frames start with the time in ms (same clock as the other [AIM] lines).
void logFrame(const char *kind, const uint8_t *tx, size_t txLen, const uint8_t *rx, size_t n, uint8_t tries) {
  if (!AIM_LOG_FRAMES) return;
  const bool write = !strcmp(kind, "write");
  char a[64], b[64];
  modbus::toHex(tx, txLen, a, sizeof(a));
  modbus::toHex(rx, n, b, sizeof(b));
  uint8_t exc = 0;
  const modbus::Status st = modbus::parseReply(tx, txLen, rx, n, nullptr, &exc);
  const char *res = st == modbus::Status::Ok          ? "ok"
                    : st == modbus::Status::NoReply   ? "timeout"
                    : st == modbus::Status::BadCrc    ? "crc"
                    : st == modbus::Status::Exception ? "exception"
                                                      : modbus::statusName(st);
#if AIM_PLC_WINDOW
  if (s_port.lastDelayMs() == -2) res = "not sent (no PLC window)";
#endif
  if (write) printf("[AIM] %lu ms write  TX %s | RX %s | %s", (unsigned long)nowMs(), a, n ? b : "-", res);
  else printf("[AIM] %-6s TX %s | RX %s | %s", kind, a, n ? b : "-", res);
#if AIM_WIFI_LOG
  // TEMP 로그 확인용 와이파이: 전원/모드/풍량/설정온도 쓰기만 (폴링 hex 제외)
  if (write && txLen >= 6 && tx[1] == 0x06) {
    const uint16_t reg = (uint16_t)((tx[2] << 8) | tx[3]);
    const uint16_t val = (uint16_t)((tx[4] << 8) | tx[5]);
    if (reg == R_MODE && val <= 4)
      AimWifiLog::add("%lu write mode %u (%s) %s", (unsigned long)nowMs(), val, modeName((Mode)val), res);
    else if (reg == R_POWER)
      AimWifiLog::add("%lu write power %u %s", (unsigned long)nowMs(), val, res);
    else if (reg == R_FAN)
      AimWifiLog::add("%lu write fan %u %s", (unsigned long)nowMs(), val, res);
    else if (reg == R_SET)
      AimWifiLog::add("%lu write set %u %s", (unsigned long)nowMs(), val, res);
  }
#endif
  if (st == modbus::Status::Exception) printf(" %02X", exc);
  if (tries) printf(" (try %u/%d)", tries + 1, AIM_TRIES);
#if AIM_PLC_WINDOW
  // TX end -> first RX byte (limit AIM_WINDOW_MS after our PLC reply ends)
  const int d = s_port.lastDelayMs();
  if (d >= 0) printf(" | reply %d ms%s", d, s_port.lastLate() ? " LATE, dropped" : "");
#endif
  printf("\n");
}

struct HistBlob {
  uint8_t count;
  AcErrorRecord rec[AIM_ERROR_HISTORY];
};

}  // namespace

AcController &AcController::instance() {
  static AcController s;
  return s;
}

void AcController::init() {
  if (m_mutex) return;
  m_mutex = xSemaphoreCreateMutex();
  plc_window::init();
  loadCfg();
  loadHistory();
  if (exhibit::on()) {
    exhibit::init();
    m_active = true;
    return;
  }
  m_cli.setAddress(m_cfg.addr);
  m_cli.setFeatures(m_cfg.swing, m_cfg.purify);
  // main.cpp starts the PC protocol only when the link is OFF.
  m_link = new aim::AimLink(s_port, m_cli, AIM_SHARES_PC_PORT ? &s_pc : nullptr, linkMode());
  m_link->setLog(logFrame);
  m_active = linkMode() == LinkMode::On;
  xTaskCreatePinnedToCore(taskEntry, "aim", 4096, this, 5, nullptr, 0);
  printf("[AIM] Samsung link mode %s, addr %u, swing %u, purify %u%s\n", linkModeName(linkMode()), m_cfg.addr,
         m_cfg.swing, m_cfg.purify,
         linkMode() == LinkMode::Off ? "" : ", AIM probe 10 s after boot (addresses 1..15, for 10 s), again only when the AC is turned on");
}

// ---- Settings ----

const char *AcController::linkModeName(LinkMode m) {
  return m == LinkMode::On ? "ON" : m == LinkMode::Auto ? "AUTO" : "OFF";
}

void AcController::setLinkMode(LinkMode m) {
  if (!m_mutex || (uint8_t)m > (uint8_t)LinkMode::Auto || m_cfg.mode == (uint8_t)m) return;
  m_cfg.mode = (uint8_t)m;
  saveCfg();
  m_modeDirty = true;
  printf("[AIM] Samsung link mode -> %s\n", linkModeName(m));
}

bool AcController::setAddress(uint8_t addr) {
  if (!m_mutex || addr < AIM_ADDR_MIN || addr > AIM_ADDR_MAX) return false;
  if (m_cfg.addr == addr) return true;
  m_cfg.addr = addr;
  saveCfg();
  m_addrDirty = true;
  printf("[AIM] address -> %u\n", addr);
  return true;
}

void AcController::setFeatures(bool swing, bool purify) {
  if (!m_mutex) return;
  m_cfg.swing = swing;
  m_cfg.purify = purify;
  saveCfg();
  lock();
  m_cli.setFeatures(swing, purify);
  unlock();
}

// ---- State ----

AcState AcController::snapshot() {
  if (exhibit::on()) return exhibit::acSnapshot();
  if (!m_mutex) return AcState();
  lock();
  const AcState s = m_cli.state();
  unlock();
  return s;
}

uint32_t AcController::takeEvents() {
  if (exhibit::on()) return exhibit::takeAcEvents();
  if (!m_mutex) return 0;
  lock();
  const uint32_t e = m_uiEvents;
  m_uiEvents = 0;
  unlock();
  return e;
}

Stats AcController::stats() {
  if (!m_mutex) return Stats();
  lock();
  const Stats s = m_cli.stats();
  unlock();
  return s;
}

// ---- Control ----

Result AcController::logResult(const char *what, int value, Result r) {
  printf("[AIM] %lu ms %s %d -> %s\n", (unsigned long)nowMs(), what, value, resultName(r));
#if RC_DEV_TOOLS
  // same form as the simulator (scenario tests): "AC mode 4", "AC set 240", "AC fan 3", "AC power 1"
  printf("[CMD] AC %s %d\n", strcmp(what, "set temp x10") == 0 ? "set" : what, value);
#endif
#if AIM_WIFI_LOG
  // TEMP 로그 확인용 와이파이
  if (!strcmp(what, "mode") && value >= 0 && value <= 4)
    AimWifiLog::add("%lu ask mode %d (%s) -> %s", (unsigned long)nowMs(), value, modeName((Mode)value), resultName(r));
  else if (!strcmp(what, "power") || !strcmp(what, "fan") || !strcmp(what, "set temp x10"))
    AimWifiLog::add("%lu ask %s %d -> %s", (unsigned long)nowMs(), what, value, resultName(r));
#endif
  return r;
}

#define AC_CALL(expr)          \
  if (!m_mutex) return Result::NotReady; \
  lock();                      \
  const Result r = (expr);     \
  unlock();

Result AcController::setPower(bool on, Source s) {
  if (exhibit::on()) return logResult("power", on, exhibit::setPower(on));
  if (!m_mutex) return Result::NotReady;
  lock();
  // AUTO, no AIM found: turning the AC on probes again (AIM_PROBE_MS); the
  // power-on is sent once the AIM answers (user 2026-12-22).
  const bool probe = on && s == Source::User && linkMode() == LinkMode::Auto && !m_link->active();
  if (probe) {
    m_link->requestProbe();
    m_powerOnPending = true;
    m_probing = true;
  }
  const Result r = probe ? Result::NotReady : m_cli.setPower(on, s, nowMs());
  unlock();
  if (probe) printf("[AIM] %lu ms AC on asked, no AIM yet: probing %d s\n", (unsigned long)nowMs(), AIM_PROBE_MS / 1000);
  return logResult("power", on, r);
}

Result AcController::setMode(Mode m, Source s) {
  if (exhibit::on()) return logResult("mode", (int)m, exhibit::setMode(m));
  AC_CALL(m_cli.setMode(m, s, nowMs()));
  return logResult("mode", (int)m, r);
}

Result AcController::setTempX10(int t, Source s) {
  if (exhibit::on()) return logResult("set temp x10", t, exhibit::setTempX10(t));
  AC_CALL(m_cli.setTempX10(t, s, nowMs()));
  return logResult("set temp x10", t, r);
}

Result AcController::setFan(uint8_t fan, Source s) {
  if (exhibit::on()) return logResult("fan", fan, exhibit::setFan(fan));
  AC_CALL(m_cli.setFan(fan, s, nowMs()));
  return logResult("fan", fan, r);
}

Result AcController::setSwing(bool on) {
  AC_CALL(m_cli.setSwing(on, nowMs()));
  return logResult("swing", on, r);
}

Result AcController::setPurify(bool on) {
  AC_CALL(m_cli.setPurify(on, nowMs()));
  return logResult("purify", on, r);
}

Result AcController::clearFilterAlarm() {
  AC_CALL(m_cli.clearFilterAlarm(nowMs()));
  return logResult("clear filter", 1, r);
}

Result AcController::setRemoteAllowed(bool allowed) {
  AC_CALL(m_cli.setRemoteAllowed(allowed, nowMs()));
  return logResult("remote allowed", allowed, r);
}

Result AcController::setBuzzer(bool on) {
  AC_CALL(m_cli.setBuzzer(on, nowMs()));
  return logResult("buzzer", on, r);
}

#undef AC_CALL

uint32_t AcController::powerGuardLeftMs(bool on) {
  if (!m_mutex) return 0;
  lock();
  const uint32_t left = m_cli.powerGuardLeftMs(on, nowMs());
  unlock();
  return left;
}

// ---- Engineer ----

bool AcController::requestTest() {
  if (!m_mutex) return false;
  lock();
  const bool ok = m_cli.requestTest();
  unlock();
  printf("[AIM] communication test %s\n", ok ? "started" : "not started (link off or busy)");
  return ok;
}

bool AcController::testBusy() {
  if (!m_mutex) return false;
  lock();
  const bool b = m_cli.testBusy();
  unlock();
  return b;
}

void AcController::testRows(TestRow out[REG_COUNT]) {
  if (!m_mutex) return;
  lock();
  memcpy(out, m_cli.testRows(), sizeof(TestRow) * REG_COUNT);
  unlock();
}

int AcController::errorHistory(AcErrorRecord *out, int max) {
  if (!m_mutex) return 0;
  lock();
  int n = 0;
  for (; n < m_histCount && n < max; n++) out[n] = m_hist[n];
  unlock();
  return n;
}

void AcController::clearErrorHistory() {
  if (!m_mutex) return;
  lock();
  m_histCount = 0;
  unlock();
  saveHistory();
}

// ---- Task ----

void AcController::taskEntry(void *arg) { static_cast<AcController *>(arg)->taskLoop(); }

// Settings changes, boot delay, scan, port hand-over (AimLink). The slow
// parts (scan, stopping the PC protocol) run outside the lock.
void AcController::applyPortState() {
  if (m_modeDirty || m_addrDirty) {
    lock();
    if (m_modeDirty) m_link->setMode(linkMode());
    if (m_addrDirty) {
      m_cli.setAddress(m_cfg.addr);
      m_link->restart();
    }
    m_modeDirty = false;
    m_addrDirty = false;
    unlock();
  }
  lock();
  const AimLink::Step step = m_link->service(nowMs());
  const uint8_t first = m_cli.address();
  unlock();
  switch (step) {
    case AimLink::Step::Claim: m_link->claim(); break;
    case AimLink::Step::Release: m_link->release(); break;
    case AimLink::Step::Scan: {
      const int found = m_link->scan(first);
      lock();
      m_link->scanDone(found, nowMs());
      unlock();
      if (found) {
        printf("[AIM] scan: AIM found at address %d -> Samsung link active\n", found);
        if (m_cfg.addr != found) {
          m_cfg.addr = (uint8_t)found;
          saveCfg();
        }
      } else if (linkMode() == LinkMode::Auto) {
        lock();
        const bool more = m_link->probing(nowMs());
        if (!more) m_powerOnPending = false;
        unlock();
        if (more) printf("[AIM] scan: no AIM on %d..%d, probing on\n", AIM_ADDR_MIN, AIM_ADDR_MAX);
        else printf("[AIM] probe: no AIM on %d..%d, stopped (next probe when the AC is turned on)\n", AIM_ADDR_MIN, AIM_ADDR_MAX);
      } else {
        printf("[AIM] scan: no AIM on %d..%d, next scan in %d s\n", AIM_ADDR_MIN, AIM_ADDR_MAX,
               AIM_DETECT_PERIOD_MS / 1000);
      }
      break;
    }
    case AimLink::Step::None: break;
  }
  m_active = m_link->active();
  lock();
  m_probing = m_link->probing(nowMs());
  unlock();
}

void AcController::taskLoop() {
  for (;;) {
    if (plc_window::aimBlocked()) {  // "plctime" PLC measurement: AIM completely off, no log
      vTaskDelay(pdMS_TO_TICKS(50));
      continue;
    }
#if AIM_PLC_WINDOW
    // No PLC burst for AIM_PLC_SYNC_MS: no AIM frame at all until it is back.
    if (linkMode() != LinkMode::Off && !plc_window::synced()) {
      if (!m_syncLost) printf("[AIM] %lu ms PLC sync lost: AIM paused\n", (unsigned long)nowMs());
      m_syncLost = true;
      vTaskDelay(pdMS_TO_TICKS(50));
      continue;
    }
    if (m_syncLost) printf("[AIM] %lu ms PLC sync back: AIM resumes\n", (unsigned long)nowMs());
    m_syncLost = false;
#endif
    applyPortState();

    Request req;
    bool have = false;
    uint32_t ev = 0;
    AcState s;
    lock();
    if (m_link->portOpen()) have = m_cli.next(req, nowMs());
    if (!have) {
      ev = m_cli.takeEvents();
      m_uiEvents |= ev;
      if (ev) s = m_cli.state();
    }
    unlock();
    if (!have) {
      if (ev) handleEvents(ev, s);
      vTaskDelay(pdMS_TO_TICKS(10));
      continue;
    }

    uint8_t rx[modbus::kMaxFrame];
    const size_t n = s_port.transact(req.tx, req.txLen, rx, req.rxWant, AIM_REPLY_TIMEOUT_MS);
    static const char *kKind[] = {"-", "warmup", "poll", "write", "verify", "test"};
    logFrame(kKind[req.kind], req.tx, req.txLen, rx, n, req.tries);

    lock();
    m_cli.complete(req, rx, n, nowMs());
    if (AIM_LOG_FRAMES && req.kind == Request::Write && m_cli.sendsMax(req.index) != 1) {
      if (m_cli.sendsMax(req.index)) printf("[AIM]   reg %u send %u/%u\n", req.index, m_cli.sends(req.index), m_cli.sendsMax(req.index));
      else printf("[AIM]   reg %u send %u (no limit)\n", req.index, m_cli.sends(req.index));
    }
    ev = m_cli.takeEvents();
    m_uiEvents |= ev;
    if (ev) s = m_cli.state();
    unlock();
    if (ev) handleEvents(ev, s);
  }
}

void AcController::handleEvents(uint32_t ev, const AcState &s) {
  if (ev & EV_LINK) {
    const bool waiting = s.link == Link::Searching || s.link == Link::NoReply;
    printf("[AIM] link %s (addr %u)%s\n", linkName(s.link), m_cfg.addr,
           s.controllable() ? ", control OK" : waiting ? ", retrying until the AIM answers" : "");
#if AIM_WIFI_LOG
    AimWifiLog::add("%lu link %s addr %u", (unsigned long)nowMs(), linkName(s.link), m_cfg.addr);
#endif
    if (s.controllable() && m_powerOnPending) {  // AC on was pressed before the AIM answered
      m_powerOnPending = false;
      setPower(true);
    }
  }
  // Handheld remote: always allowed. If the AIM reports it blocked, allow it
  // again (at most every 30 s, so a write that does not stick is not spammed).
  if ((ev & EV_VALUES) && s.everValid && !s.remoteAllowed()) {
    static uint32_t s_lastFixMs = 0;
    const uint32_t now = nowMs();
    if (s_lastFixMs == 0 || now - s_lastFixMs >= 30000) {
      s_lastFixMs = now;
      setRemoteAllowed(true);
    }
  }
  if ((ev & EV_VALUES) && s.everValid) {
    printf("[AIM] AC %s %s set %d.%d room %d.%d fan %u remote %u filter %u err %u type 0x%02X\n",
           s.power() ? "ON" : "OFF", modeName(s.mode()), s.setX10() / 10, s.setX10() % 10, s.roomX10() / 10,
           (s.roomX10() < 0 ? -s.roomX10() : s.roomX10()) % 10, s.fan(), s.remoteAllowed(), s.filterAlarm(),
           s.errorCode(), s.unitType());
#if AIM_WIFI_LOG
    // TEMP: 모드/전원/pending이 바뀌거나 15초마다. shown vs reg 가 이번 조사 핵심.
    {
      static uint16_t lp, lrm, lsm, lwant;
      static uint32_t lpend, lastMs;
      const uint32_t now = nowMs();
      const uint16_t pwr = s.reg[R_POWER] ? 1 : 0;
      const uint16_t rm = s.reg[R_MODE];
      const uint16_t sm = (uint16_t)s.mode();
      const uint16_t wm = s.want[R_MODE];
      const bool ch = pwr != lp || rm != lrm || sm != lsm || wm != lwant || s.pendingMask != lpend ||
                      lastMs == 0 || now - lastMs >= 15000;
      if (ch) {
        lp = pwr;
        lrm = rm;
        lsm = sm;
        lwant = wm;
        lpend = s.pendingMask;
        lastMs = now;
        const int room = s.roomX10();
        AimWifiLog::add("%lu AC pwr=%u shown=%s reg=%s want=%s pend=0x%lX set=%d.%d room=%d.%d fan=%u",
                        (unsigned long)now, pwr, modeName(s.mode()),
                        modeName((Mode)(rm <= 4 ? rm : 0)), modeName((Mode)(wm <= 4 ? wm : 0)),
                        (unsigned long)s.pendingMask, s.setX10() / 10, s.setX10() % 10, room / 10,
                        (room < 0 ? -room : room) % 10, s.fan());
      }
    }
#endif
  }
  if (ev & EV_APPLIED) {
    printf("[AIM] %lu ms applied: AC %s fan %u (still pending 0x%05lX)\n", (unsigned long)nowMs(), modeName(s.mode()),
           s.fan(), (unsigned long)s.pendingMask);
#if AIM_WIFI_LOG
    AimWifiLog::add("%lu applied shown=%s pend=0x%lX", (unsigned long)nowMs(), modeName(s.mode()),
                    (unsigned long)s.pendingMask);
#endif
  }
  if (ev & EV_APPLY_FAILED) {
    printf("[AIM] %lu ms apply FAILED, regs 0x%05lX%s: AC %s fan %u\n", (unsigned long)nowMs(),
           (unsigned long)s.failedMask, s.refusedMask ? " (cool<->heat refused, \"변경 불가\")" : "",
           modeName((Mode)(s.reg[R_MODE] <= 4 ? s.reg[R_MODE] : 0)), (unsigned)s.reg[R_FAN]);
#if AIM_WIFI_LOG
    AimWifiLog::add("%lu FAILED mask=0x%lX refused=0x%lX ac=%s", (unsigned long)nowMs(), (unsigned long)s.failedMask,
                    (unsigned long)s.refusedMask, modeName((Mode)(s.reg[R_MODE] <= 4 ? s.reg[R_MODE] : 0)));
#endif
  }
  if ((ev & EV_ERROR) && s.everValid && s.errorCode() != m_lastError) {
    m_lastError = s.errorCode();
    printf("[AIM] AC error %s%u\n", m_lastError ? "E" : "cleared ", m_lastError);
    if (m_lastError) {
      const time_t t = time(nullptr);
      lock();
      const int n = m_histCount < AIM_ERROR_HISTORY ? m_histCount + 1 : AIM_ERROR_HISTORY;
      for (int i = n - 1; i > 0; i--) m_hist[i] = m_hist[i - 1];
      m_hist[0].code = m_lastError;
      m_hist[0].epoch = t > 1700000000 ? (uint32_t)t : 0;
      m_histCount = n;
      unlock();
      saveHistory();
    }
  }
  if (ev & EV_FILTER) printf("[AIM] AC filter alarm %u\n", s.filterAlarm());
  if (ev & EV_TEST_DONE) {
    TestRow rows[REG_COUNT];
    testRows(rows);
    printf("[AIM] communication test (addr %u):\n", m_cfg.addr);
    for (int i = 0; i < REG_COUNT; i++)
      printf("[AIM]   reg %2d fc %02X  %-13s %5u (0x%04X)%s\n", i, rows[i].fc, modbus::statusName(rows[i].status),
             rows[i].value, rows[i].value, rows[i].status == modbus::Status::Exception ? " exc" : "");
  }
}

// ---- NVS ----

void AcController::loadCfg() {
  Cfg c;
  // Same layout in every version so far (3 = a short-lived OFF / ON only build).
  if (nvs_util::loadBlob(kNvsNs, kNvsCfg, &c, sizeof(c)) && (c.ver == kCfgVer || c.ver == 3)) {
    if (c.addr < AIM_ADDR_MIN || c.addr > AIM_ADDR_MAX) c.addr = AIM_ADDR_DEFAULT;
    if (c.mode > (uint8_t)LinkMode::Auto) c.mode = (uint8_t)LinkMode::Auto;
    const bool upgrade = c.ver != kCfgVer;
    m_cfg = c;
    if (upgrade) saveCfg();
  }
  m_cfg.mode = (uint8_t)LinkMode::Auto;  // fixed: AUTO (scan, keep the address found)
}

void AcController::saveCfg() {
  m_cfg.ver = kCfgVer;
  nvs_util::saveBlob(kNvsNs, kNvsCfg, &m_cfg, sizeof(m_cfg));
}

void AcController::loadHistory() {
  HistBlob b;
  if (nvs_util::loadBlob(kNvsNs, kNvsHist, &b, sizeof(b)) && b.count <= AIM_ERROR_HISTORY) {
    m_histCount = b.count;
    memcpy(m_hist, b.rec, sizeof(m_hist));
    if (m_histCount) m_lastError = m_hist[0].code;  // same error still there after a reboot: not a new entry
  }
}

void AcController::saveHistory() {
  HistBlob b = {};
  b.count = (uint8_t)m_histCount;
  memcpy(b.rec, m_hist, sizeof(m_hist));
  nvs_util::saveBlob(kNvsNs, kNvsHist, &b, sizeof(b));
}
