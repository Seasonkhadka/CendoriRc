#include "AcController.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "esp_timer.h"
#include "freertos/task.h"
#include "io/aim_uart.h"
#include "io/rs485_link.h"
#include "nvs.h"

using namespace aim;

namespace {

const char *kNvsNs = "aim";
const char *kNvsCfg = "cfg";
const char *kNvsHist = "errh";
constexpr uint8_t kCfgVer = 2;  // 2: enabled -> mode (OFF / ON / AUTO)

aim_uart::UartTransport s_port({AIM_UART_NUM, AIM_PIN_TX, AIM_PIN_RX, AIM_PIN_DE, AIM_BAUD});

uint32_t nowMs() { return (uint32_t)(esp_timer_get_time() / 1000); }

const char *modeName(Mode m) {
  static const char *n[] = {"auto", "cool", "dry", "fan", "heat"};
  return (uint8_t)m <= 4 ? n[(uint8_t)m] : "?";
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
  loadCfg();
  loadHistory();
  m_portDirty = true;
  m_active = linkMode() == LinkMode::On;  // main.cpp: ON -> rs485_link is not started
  xTaskCreatePinnedToCore(taskEntry, "aim", 4096, this, 5, nullptr, 0);
  printf("[AIM] Samsung link mode %s, addr %u, swing %u, purify %u\n", linkModeName(linkMode()), m_cfg.addr,
         m_cfg.swing, m_cfg.purify);
}

// ---- Settings ----

const char *AcController::linkModeName(LinkMode m) {
  return m == LinkMode::On ? "ON" : m == LinkMode::Auto ? "AUTO" : "OFF";
}

void AcController::setLinkMode(LinkMode m) {
  if (!m_mutex || (uint8_t)m > 2 || m_cfg.mode == (uint8_t)m) return;
  m_cfg.mode = (uint8_t)m;
  saveCfg();
  m_autoFound = false;
  m_nextDetectMs = 0;  // AUTO: probe right away
  m_portDirty = true;
  printf("[AIM] Samsung link mode -> %s\n", linkModeName(m));
}

bool AcController::setAddress(uint8_t addr) {
  if (!m_mutex || addr < AIM_ADDR_MIN || addr > AIM_ADDR_MAX) return false;
  if (m_cfg.addr == addr) return true;
  m_cfg.addr = addr;
  saveCfg();
  m_portDirty = true;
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
  if (!m_mutex) return AcState();
  lock();
  const AcState s = m_cli.state();
  unlock();
  return s;
}

uint32_t AcController::takeEvents() {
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
  printf("[AIM] %s %d -> %s\n", what, value, resultName(r));
  return r;
}

#define AC_CALL(expr)          \
  if (!m_mutex) return Result::NotReady; \
  lock();                      \
  const Result r = (expr);     \
  unlock();

Result AcController::setPower(bool on, Source s) {
  AC_CALL(m_cli.setPower(on, s, nowMs()));
  return logResult("power", on, r);
}

Result AcController::setMode(Mode m, Source s) {
  AC_CALL(m_cli.setMode(m, s, nowMs()));
  return logResult("mode", (int)m, r);
}

Result AcController::setTempX10(int t, Source s) {
  AC_CALL(m_cli.setTempX10(t, s, nowMs()));
  return logResult("set temp x10", t, r);
}

Result AcController::setFan(uint8_t fan, Source s) {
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

void AcController::applyPortState() {
  m_portDirty = false;
  const bool want = linkMode() == LinkMode::On || (linkMode() == LinkMode::Auto && m_autoFound);
  m_noReplySinceMs = 0;
  if (want) {
    if (m_portOpen) {  // address / restart: keep the port, start over
      lock();
      m_cli.stop();
      unlock();
    } else {
      if (AIM_SHARES_PC_PORT) rs485_link::stop();
      m_portOpen = s_port.open();
      if (!m_portOpen && AIM_SHARES_PC_PORT) rs485_link::start();
    }
    if (m_portOpen) {
      lock();
      m_cli.setAddress(m_cfg.addr);
      m_cli.setFeatures(m_cfg.swing, m_cfg.purify);
      m_cli.start(nowMs());
      unlock();
    }
  } else {
    lock();
    m_cli.stop();
    unlock();
    if (m_portOpen) {
      s_port.close();
      m_portOpen = false;
      if (AIM_SHARES_PC_PORT) rs485_link::start();
    }
  }
  m_active = want && m_portOpen;
}

// AUTO, link not active: borrow the port, look for an AIM, give it back.
void AcController::autoDetect() {
  const uint32_t now = nowMs();
  if ((int32_t)(now - m_nextDetectMs) < 0) return;
  m_nextDetectMs = now + AIM_DETECT_PERIOD_S * 1000u;
  if (AIM_SHARES_PC_PORT && rs485_link::pcIdleMs() < AIM_DETECT_PC_IDLE_S * 1000ul) return;  // PC is talking

  if (AIM_SHARES_PC_PORT) rs485_link::stop();
  int found = 0;
  if (s_port.open()) {
    found = probe();
    if (!found) s_port.close();
  }
  if (!found) {
    if (AIM_SHARES_PC_PORT) rs485_link::start();
    printf("[AIM] auto-detect: no AIM on 1..%d, next try in %d s\n", AIM_ADDR_MAX, AIM_DETECT_PERIOD_S);
    return;
  }
  printf("[AIM] auto-detect: AIM found at address %d -> Samsung link active\n", found);
  if (m_cfg.addr != found) {
    m_cfg.addr = (uint8_t)found;
    saveCfg();
  }
  m_portOpen = true;  // keep the port, applyPortState starts the client on it
  m_autoFound = true;
  applyPortState();
}

// One read of reg 0 per address, the saved address first. Any valid Modbus
// reply (also an exception) from that address means an AIM is there.
int AcController::probe() {
  uint8_t tx[8], rx[modbus::kMaxFrame];
  // The AIM may drop the first frame after the line was idle: warm-up.
  size_t n = modbus::buildRead(m_cfg.addr, 0x04, 0, 1, tx);
  s_port.transact(tx, n, rx, modbus::expectedReplyLen(tx, n), AIM_DETECT_TIMEOUT_MS);
  for (int i = 0; i <= AIM_ADDR_MAX - AIM_ADDR_MIN + 1; i++) {
    const int addr = i == 0 ? m_cfg.addr : AIM_ADDR_MIN + i - 1;
    if (i > 0 && addr == m_cfg.addr) continue;
    vTaskDelay(pdMS_TO_TICKS(AIM_GAP_MS));
    n = modbus::buildRead((uint8_t)addr, 0x04, 0, 1, tx);
    const size_t got = s_port.transact(tx, n, rx, modbus::expectedReplyLen(tx, n), AIM_DETECT_TIMEOUT_MS);
    uint8_t exc = 0;
    const modbus::Status st = modbus::parseReply(tx, n, rx, got, nullptr, &exc);
    if (st == modbus::Status::Ok || st == modbus::Status::Exception) return addr;
  }
  return 0;
}

void AcController::taskLoop() {
  for (;;) {
    if (m_portDirty) applyPortState();
    if (linkMode() == LinkMode::Auto) {
      if (!m_autoFound) {
        autoDetect();
      } else {  // found earlier: gone for good? (AIM silent; AimLost / Searching = AIM still there)
        lock();
        const bool silent = m_cli.state().link == Link::NoReply;
        unlock();
        const uint32_t now = nowMs();
        if (!silent) m_noReplySinceMs = 0;
        else if (!m_noReplySinceMs) m_noReplySinceMs = now ? now : 1;
        else if (now - m_noReplySinceMs >= AIM_DETECT_RELEASE_S * 1000u) {
          printf("[AIM] auto: no reply for %d s -> port back to the PC protocol, detection resumes\n",
                 AIM_DETECT_RELEASE_S);
          m_autoFound = false;
          m_nextDetectMs = now + AIM_DETECT_PERIOD_S * 1000u;
          applyPortState();
        }
      }
    }

    Request req;
    bool have = false;
    uint32_t ev = 0;
    AcState s;
    lock();
    if (m_portOpen) have = m_cli.next(req, nowMs());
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
    if (AIM_LOG_FRAMES) {
      char a[64], b[64];
      modbus::toHex(req.tx, req.txLen, a, sizeof(a));
      modbus::toHex(rx, n, b, sizeof(b));
      uint8_t exc = 0;
      const modbus::Status st = modbus::parseReply(req.tx, req.txLen, rx, n, nullptr, &exc);
      printf("[AIM] %s -> %s (%s%s)\n", a, n ? b : "-", modbus::statusName(st), req.tries ? ", retry" : "");
    }

    lock();
    m_cli.complete(req, rx, n, nowMs());
    ev = m_cli.takeEvents();
    m_uiEvents |= ev;
    if (ev) s = m_cli.state();
    unlock();
    if (ev) handleEvents(ev, s);
  }
}

void AcController::handleEvents(uint32_t ev, const AcState &s) {
  if (ev & EV_LINK)
    printf("[AIM] link %s (addr %u)%s\n", linkName(s.link), m_cfg.addr, s.controllable() ? ", control OK" : "");
  if ((ev & EV_VALUES) && s.everValid)
    printf("[AIM] AC %s %s set %d.%d room %d.%d fan %u remote %u filter %u err %u type 0x%02X\n",
           s.power() ? "ON" : "OFF", modeName(s.mode()), s.setX10() / 10, s.setX10() % 10, s.roomX10() / 10,
           (s.roomX10() < 0 ? -s.roomX10() : s.roomX10()) % 10, s.fan(), s.remoteAllowed(), s.filterAlarm(),
           s.errorCode(), s.unitType());
  if (ev & EV_APPLIED) printf("[AIM] applied (still pending 0x%05lX)\n", (unsigned long)s.pendingMask);
  if (ev & EV_APPLY_FAILED) printf("[AIM] apply FAILED, regs 0x%05lX\n", (unsigned long)s.failedMask);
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
  nvs_handle_t h;
  if (nvs_open(kNvsNs, NVS_READONLY, &h) != ESP_OK) return;
  Cfg c;
  size_t len = sizeof(c);
  if (nvs_get_blob(h, kNvsCfg, &c, &len) == ESP_OK && len == sizeof(c) && c.ver == kCfgVer) {
    if (c.addr < AIM_ADDR_MIN || c.addr > AIM_ADDR_MAX) c.addr = AIM_ADDR_DEFAULT;
    if (c.mode > (uint8_t)LinkMode::Auto) c.mode = (uint8_t)LinkMode::Auto;
    m_cfg = c;
  }
  nvs_close(h);
}

void AcController::saveCfg() {
  nvs_handle_t h;
  if (nvs_open(kNvsNs, NVS_READWRITE, &h) != ESP_OK) return;
  m_cfg.ver = kCfgVer;
  nvs_set_blob(h, kNvsCfg, &m_cfg, sizeof(m_cfg));
  nvs_commit(h);
  nvs_close(h);
}

void AcController::loadHistory() {
  nvs_handle_t h;
  if (nvs_open(kNvsNs, NVS_READONLY, &h) != ESP_OK) return;
  HistBlob b;
  size_t len = sizeof(b);
  if (nvs_get_blob(h, kNvsHist, &b, &len) == ESP_OK && len == sizeof(b) && b.count <= AIM_ERROR_HISTORY) {
    m_histCount = b.count;
    memcpy(m_hist, b.rec, sizeof(m_hist));
    if (m_histCount) m_lastError = m_hist[0].code;  // same error still there after a reboot: not a new entry
  }
  nvs_close(h);
}

void AcController::saveHistory() {
  nvs_handle_t h;
  if (nvs_open(kNvsNs, NVS_READWRITE, &h) != ESP_OK) return;
  HistBlob b = {};
  b.count = (uint8_t)m_histCount;
  memcpy(b.rec, m_hist, sizeof(m_hist));
  nvs_set_blob(h, kNvsHist, &b, sizeof(b));
  nvs_commit(h);
  nvs_close(h);
}
