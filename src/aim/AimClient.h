/*
 * AIM-A19N protocol state machine (Modbus main side). Pure logic: no ESP,
 * no locking, no I/O of its own - time comes in as "now" (ms).
 *
 * One request at a time, split so the caller can do the slow bus I/O
 * outside its mutex:
 *     if (next(req, now)) { n = transport.transact(...); complete(req, rx, n, now2); }
 * step() does exactly that for tests.
 *
 * Order of work in next():  comm test > write > read-back > poll.
 *   - AIM_GAP_MS of silence after every reply.
 *   - A write slot per register: a newer value replaces an unsent one, and
 *     it is sent AIM_WRITE_DEBOUNCE_MS after the last change.
 *   - A value equal to what the AC has is never sent.
 *   - Read-back AIM_VERIFY_DELAY_MS after the echo, up to AIM_VERIFY_TRIES.
 *     A pending value is also taken as applied when the poll cycle reads it.
 *   - Mode / fan only: an ignored write is sent again, but not after the AC
 *     was switched off or took another value by itself. Mode: every
 *     AIM_RESEND_GAP_MS with no limit (AIM_MODE_SENDS 0); cool <-> heat: every
 *     AIM_CHANGEOVER_GAP_MS, also with no limit (AIM_CHANGEOVER_SENDS 0);
 *     refusedMask ("변경 불가") only when its retries stop unapplied. Fan:
 *     AIM_SENDS in all; while heating sent once, no retries. A resend gets no
 *     read-backs (the poll cycle watches it). Asked while the AC is off: held
 *     after the first send, sent again as soon as the AC is on.
 *   - Poll cycle every AIM_POLL_MS: 04 0-1 | 03 2-6 | 04 7 | 03 8 | 04 9 |
 *     04 11 | 03 16 (purify only). The cycle stops after the first job
 *     unless reg 0 == 0, so values are only taken while the AIM sees the AC.
 *   - A request is tried AIM_TRIES times. All failed: the link is NoReply
 *     (Searching if the AIM never answered yet) and the next attempt comes
 *     AIM_RETRY_MS later, forever.
 *   - The first frame after start() and before every retry is a throw-away
 *     reg 0 read (bench: the first frame after opening the port was lost).
 *   - Nothing is written until a full poll with reg 0 == 0 (never defaults).
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "AcState.h"
#include "AimTransport.h"
#include "ModbusRtu.h"

namespace aim {

struct Request {
  enum Kind : uint8_t { None, Warmup, Poll, Write, Verify, Test };
  Kind kind = None;
  uint8_t index = 0;   // poll job / register
  uint8_t tries = 0;   // attempts already made
  uint8_t tx[modbus::kMaxFrame];
  size_t txLen = 0;
  size_t rxWant = 0;
};

struct TestRow {
  uint8_t fc = 0;
  modbus::Status status = modbus::Status::NoReply;
  uint8_t exc = 0;
  uint16_t value = 0;
};

struct Stats {
  uint32_t requests = 0, ok = 0, noReply = 0, badFrame = 0, exceptions = 0;
};

class AimClient {
public:
  void setAddress(uint8_t addr) { m_addr = addr; }
  uint8_t address() const { return m_addr; }
  void setFeatures(bool swing, bool purify);

  void start(uint32_t now);  // link Searching, poll at once (state kept until then)
  void stop();               // link Off, queue cleared
  bool running() const { return m_state.link != Link::Off; }

  bool next(Request &req, uint32_t now);
  void complete(const Request &req, const uint8_t *rx, size_t rxLen, uint32_t now);
  void step(AimTransport &t, uint32_t (*nowFn)());

  const AcState &state() const { return m_state; }
  uint32_t takeEvents() {
    const uint32_t e = m_events;
    m_events = 0;
    return e;
  }
  const Stats &stats() const { return m_stats; }
  uint8_t sends(uint8_t r) const { return r < REG_COUNT ? m_sends[r] : 0; }        // for the log
  uint8_t sendsMax(uint8_t r) const { return r < REG_COUNT ? m_sendsMax[r] : 0; }

  // ---- Control (only while controllable) ----
  Result setPower(bool on, Source s, uint32_t now);
  Result setMode(Mode m, Source s, uint32_t now);
  Result setTempX10(int t, Source s, uint32_t now);
  Result setFan(uint8_t fan, Source s, uint32_t now);
  Result setSwing(bool on, uint32_t now);
  Result setPurify(bool on, uint32_t now);
  Result setRemoteAllowed(bool allowed, uint32_t now);
  Result setBuzzer(bool on, uint32_t now);
  Result clearFilterAlarm(uint32_t now);

  // ms until a non-user source may switch the compressor to `on` (0 = now).
  uint32_t powerGuardLeftMs(bool on, uint32_t now) const;
  static int tempMinX10(Mode m) { return m == Mode::Heat ? AIM_TEMP_HEAT_MIN_X10 : AIM_TEMP_COOL_MIN_X10; }

  // ---- Engineer communication test: reads registers 0..16 one by one ----
  bool requestTest();  // false while one is running
  bool testBusy() const { return m_testIdx >= 0; }
  const TestRow *testRows() const { return m_test; }

private:
  struct PollJob {
    uint8_t fc, reg, count;
  };
  static const PollJob kPoll[];
  static const int kPollJobs;

  Result queueWrite(Reg r, uint16_t value, uint32_t now);
  void buildRead(Request &req, Request::Kind k, uint8_t index, uint8_t fc, uint8_t reg, uint8_t count);
  void failed(const Request &req, uint32_t now);
  void setLink(Link l);
  void dropControl();
  void storeReg(uint8_t r, uint16_t v, uint32_t now);
  bool mayResend(uint8_t r) const;
  void applied(uint8_t r, uint32_t now);
  void giveUp(uint8_t r);
  bool pollJobEnabled(int i) const;

  uint8_t m_addr = AIM_ADDR_DEFAULT;
  bool m_swing = AIM_FEATURE_SWING, m_purify = AIM_FEATURE_PURIFY;
  AcState m_state;
  uint32_t m_events = 0;
  Stats m_stats;

  bool m_warmup = false;
  bool m_hold = false;          // AIM silent: nothing sent before m_holdUntil
  uint32_t m_holdUntil = 0;
  bool m_idle = true;           // no reply received yet -> no gap to wait
  uint32_t m_lastEnd = 0;       // end of the last transaction
  bool m_cycleDue = true;
  uint32_t m_cycleStart = 0;
  int m_pollIdx = -1;           // job in this cycle, -1 = waiting for the next cycle
  bool m_cycleGood = false;     // reg 0 == 0 in this cycle

  Request m_retry;              // failed request waiting for its next try
  uint32_t m_wDirty = 0;
  uint16_t m_wVal[REG_COUNT] = {};
  uint32_t m_wAt[REG_COUNT] = {};
  uint32_t m_vDue[REG_COUNT] = {};  // read-back time for pending registers
  uint8_t m_vTries[REG_COUNT] = {};
  uint32_t m_verifyMask = 0;        // echo seen, read-back scheduled
  uint8_t m_sends[REG_COUNT] = {};  // writes of the pending value so far
  uint8_t m_sendsMax[REG_COUNT] = {};  // writes allowed for the pending value, 0 = no limit
  bool m_changeover = false;        // pending mode is cool <-> heat
  uint32_t m_modeAskedAt = 0;       // when the pending mode was asked (fan / temp hold limit)
  uint32_t m_sentAt[REG_COUNT] = {};  // last write of the pending value
  uint32_t m_waitMask = 0;          // ignored so far: next send after the gap, poll cycle watches
  uint32_t m_offHold = 0;           // waiting while the AC is off: sent as soon as it is on
  uint16_t m_from[REG_COUNT] = {};  // AC value when the change was asked
  bool m_fromOn[REG_COUNT] = {};    // AC was on then

  int m_testIdx = -1;
  TestRow m_test[REG_COUNT];
};

}  // namespace aim
