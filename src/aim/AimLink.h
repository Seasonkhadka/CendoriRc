/*
 * Who owns the RS-485 port, when the AIM client runs, and the address scan.
 * Pure logic (no ESP, no locking): AcController calls it from its task, the
 * host tests call it with the simulator, a fake PC side and a fake clock.
 *
 * Link modes (installer setting, NVS). The PC protocol runs ONLY in OFF.
 *   AUTO (default): the port is the AIM's (8E1). AIM_BOOT_DELAY_MS after boot
 *        addresses 1..15 are probed (saved address first) for AIM_PROBE_MS;
 *        no answer -> nothing is sent until requestProbe() (the user turns
 *        the AC on), which probes for AIM_PROBE_MS again (user 2026-12-22;
 *        before: a scan every 30 s). A found AIM keeps the port
 *        for good (its address is saved): silent -> "no reply" after
 *        AIM_LOST_GRACE_MS, polling never pauses, never handed back.
 *   ON : the port is the AIM's. Polling starts after the boot delay with a
 *        scan; while the AIM is silent the client keeps polling, and the
 *        scan repeats every AIM_DETECT_PERIOD_MS.
 *   OFF: no AIM traffic at all; PC protocol only.
 *
 * Use, from one task ("now" = ms since boot):
 *   lock;  step = service(now);  first = client address;  unlock;
 *   Claim   -> claim()                         (stops the PC protocol)
 *   Release -> release()                       (closes the port, PC back: OFF)
 *   Scan    -> a = scan(first); lock; scanDone(a, now); unlock;
 * The slow parts (scan up to ~9 s, PC stop) run outside the caller's lock.
 */
#pragma once

#include <stdint.h>

#include "AimClient.h"
#include "AimTransport.h"
#include "ModbusRtu.h"

namespace aim {

enum class LinkMode : uint8_t { Off = 0, On = 1, Auto = 2 };

// The PC protocol on the same port (rs485_link on the RC).
class PcPort {
public:
  virtual ~PcPort() {}
  virtual void stop() = 0;
  virtual void start() = 0;
};

// Optional log of every frame on the bus: kind, request, reply (0 bytes = none).
typedef void (*FrameLog)(const char *kind, const uint8_t *tx, size_t txLen, const uint8_t *rx, size_t rxLen,
                         uint8_t tries);

class AimLink {
public:
  enum class Step : uint8_t { None, Claim, Release, Scan };

  // pc may be null (board with its own AIM port). The PC protocol is assumed
  // running at start only in OFF (main.cpp starts it then).
  AimLink(AimTransport &port, AimClient &cli, PcPort *pc, LinkMode mode)
      : m_port(port), m_cli(cli), m_pc(pc), m_mode(mode), m_pcRunning(pc && mode == LinkMode::Off) {}

  void setLog(FrameLog f) { m_log = f; }
  void setMode(LinkMode m) {
    if (m == m_mode) return;
    m_mode = m;
    m_found = false;
    m_nextScan = 0;  // scan right away (after the boot delay)
    m_probeReq = true;
  }
  // AUTO, no AIM found: probe again for AIM_PROBE_MS (next service()).
  void requestProbe() {
    if (m_mode == LinkMode::Auto && !m_found) m_probeReq = true;
  }
  // AUTO, no AIM found, a probe is running.
  bool probing(uint32_t now) const {
    return m_mode == LinkMode::Auto && !m_found && m_open && before(now, m_probeEnd);
  }
  LinkMode mode() const { return m_mode; }
  void restart() { m_restart = true; }

  bool portOpen() const { return m_open; }
  // AIM link in use: ON, or AUTO and an AIM was found.
  bool active() const { return m_mode == LinkMode::On || (m_mode == LinkMode::Auto && m_found); }
  bool pcRunning() const { return m_pcRunning; }

  Step service(uint32_t now) {
    if (m_mode == LinkMode::Off) {
      if (m_cli.running()) m_cli.stop();
      return (m_open || (m_pc && !m_pcRunning)) ? Step::Release : Step::None;
    }
    // ON / AUTO: the port is the AIM's.
    if (m_pcRunning) return Step::Claim;
    const bool searching = m_mode == LinkMode::Auto && !m_found;
    if (searching && m_cli.running()) m_cli.stop();  // AUTO: nothing between scans
    if (m_mode == LinkMode::On && !m_cli.running()) m_cli.start(now);  // "searching" from boot on
    if (before(now, AIM_BOOT_DELAY_MS)) return Step::None;
    if (!m_open) {
      if (before(now, m_nextOpen)) return Step::None;
      m_open = m_port.open();
      if (!m_open) {
        m_nextOpen = now + AIM_RETRY_MS;
        return Step::None;
      }
      m_lastAlive = now;
      m_nextScan = now + AIM_DETECT_PERIOD_MS;  // ON: 30 s from the start of this scan
      m_probeEnd = now + AIM_PROBE_MS;          // AUTO: the boot probe
      m_probeReq = false;
      return Step::Scan;
    }
    if (searching) {
      if (m_probeReq) {
        m_probeReq = false;
        m_probeEnd = now + AIM_PROBE_MS;
      }
      return before(now, m_probeEnd) ? Step::Scan : Step::None;  // passes until the probe time is over
    }
    // Client running (ON, or AUTO found): it keeps polling itself.
    trackAlive(now);
    if (m_restart) {
      m_restart = false;
      m_cli.start(now);
    }
    if (m_mode == LinkMode::On && now - m_lastAlive >= AIM_DETECT_PERIOD_MS && !before(now, m_nextScan)) {
      m_nextScan = now + AIM_DETECT_PERIOD_MS;
      return Step::Scan;
    }
    return Step::None;
  }

  void claim() {
    if (m_pc && m_pcRunning) m_pc->stop();
    m_pcRunning = false;
  }

  // OFF: port closed, PC protocol back.
  void release() {
    if (m_open) m_port.close();
    m_open = false;
    if (m_mode != LinkMode::Off) return;
    if (m_pc && !m_pcRunning) m_pc->start();
    m_pcRunning = m_pc != nullptr;
  }

  // Scans addresses (first, then 1..15) on the open port. Returns the
  // address that answered, 0 = none.
  int scan(uint8_t first) {
    if (!m_open) return 0;
    const int a = probe(first);
    if (a) m_port.pause(AIM_GAP_MS);
    return a;
  }

  void scanDone(int addr, uint32_t now) {
    if (addr <= 0) return;
    if (m_mode == LinkMode::Auto) m_found = true;
    m_cli.setAddress((uint8_t)addr);
    m_cli.start(now);  // throw-away frame, then a full poll
    m_lastAlive = now;
  }

private:
  static bool before(uint32_t now, uint32_t at) { return (int32_t)(now - at) < 0; }

  // Any reply from the AIM (also an exception) counts as alive.
  void trackAlive(uint32_t now) {
    const Stats &s = m_cli.stats();
    const uint32_t n = s.ok + s.exceptions;
    if (n != m_aliveCount) {
      m_aliveCount = n;
      m_lastAlive = now;
    }
  }

  size_t xfer(const char *kind, const uint8_t *tx, size_t n, uint8_t *rx) {
    const size_t got = m_port.transact(tx, n, rx, modbus::expectedReplyLen(tx, n), AIM_DETECT_TIMEOUT_MS);
    if (m_log) m_log(kind, tx, n, rx, got, 0);
    return got;
  }

  // One read of reg 0 per address. Any valid Modbus reply (also an
  // exception) from that address means an AIM is there.
  int probe(uint8_t first) {
    if (first < AIM_ADDR_MIN || first > AIM_ADDR_MAX) first = AIM_ADDR_DEFAULT;
    uint8_t tx[8], rx[modbus::kMaxFrame];
    m_port.pause(AIM_GAP_MS);
    size_t n = modbus::buildRead(first, modbus::FC_READ_INPUT, R_COMM, 1, tx);
    xfer("warmup", tx, n, rx);  // the AIM may drop the first frame on a quiet line
    for (int i = 0; i <= AIM_ADDR_MAX - AIM_ADDR_MIN + 1; i++) {
      const int addr = i == 0 ? first : AIM_ADDR_MIN + i - 1;
      if (i > 0 && addr == first) continue;
      m_port.pause(AIM_GAP_MS);
      n = modbus::buildRead((uint8_t)addr, modbus::FC_READ_INPUT, R_COMM, 1, tx);
      const size_t got = xfer("scan", tx, n, rx);
      uint8_t exc = 0;
      const modbus::Status st = modbus::parseReply(tx, n, rx, got, nullptr, &exc);
      if (st == modbus::Status::Ok || st == modbus::Status::Exception) return addr;
    }
    return 0;
  }

  AimTransport &m_port;
  AimClient &m_cli;
  PcPort *m_pc;
  FrameLog m_log = nullptr;
  LinkMode m_mode;
  bool m_pcRunning;
  bool m_open = false;
  bool m_found = false;  // AUTO: an AIM answered the scan (keeps the port for good)
  bool m_restart = false;
  uint32_t m_nextOpen = 0;
  uint32_t m_nextScan = 0;
  uint32_t m_probeEnd = 0;  // AUTO: probing until this time
  bool m_probeReq = false;
  uint32_t m_lastAlive = 0;
  uint32_t m_aliveCount = 0;
};

}  // namespace aim
