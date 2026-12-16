#include "AimClient.h"

#include <string.h>

namespace aim {

using modbus::FC_READ_HOLDING;
using modbus::FC_READ_INPUT;
using modbus::Status;

const AimClient::PollJob AimClient::kPoll[] = {
    {FC_READ_INPUT, R_COMM, 2},     // must stay first: gates the rest of the cycle
    {FC_READ_HOLDING, R_POWER, 5},  // power, mode, fan, swing, set temp
    {FC_READ_INPUT, R_ROOM, 1},
    {FC_READ_HOLDING, R_REMOTE, 1},
    {FC_READ_INPUT, R_FILTER, 1},
    {FC_READ_INPUT, R_ERROR, 1},
    {FC_READ_HOLDING, R_PURIFY, 1},
};
const int AimClient::kPollJobs = sizeof(kPoll) / sizeof(kPoll[0]);

namespace {

// Settings before power, so a unit switched on starts with the new values.
const Reg kWriteOrder[] = {R_MODE, R_SET, R_FAN, R_SWING, R_PURIFY, R_REMOTE, R_BUZZER, R_FILTER_CLR, R_POWER};

bool writeOnly(uint8_t r) { return r == R_FILTER_CLR || r == R_BUZZER; }

// Registers the AC may ignore for a while: sent again (AIM_SENDS).
bool resent(uint8_t r) { return r == R_MODE || r == R_FAN; }

bool inputReg(uint8_t r) { return r == R_COMM || r == R_TYPE || r == R_ROOM || r == R_FILTER || r == R_ERROR; }

bool due(uint32_t now, uint32_t at) { return (int32_t)(now - at) >= 0; }

}  // namespace

const char *linkName(Link l) {
  switch (l) {
    case Link::Off: return "off";
    case Link::Searching: return "searching";
    case Link::Ok: return "ok";
    case Link::AimLost: return "aim lost ac";
    case Link::NoReply: return "no reply";
  }
  return "?";
}

const char *resultName(Result r) {
  switch (r) {
    case Result::Ok: return "ok";
    case Result::Unchanged: return "unchanged";
    case Result::NotReady: return "not ready";
    case Result::OutOfRange: return "out of range";
    case Result::NotInMode: return "not in this mode";
    case Result::Unsupported: return "unsupported";
    case Result::Guarded: return "compressor guard";
  }
  return "?";
}

void AimClient::setFeatures(bool swing, bool purify) {
  m_swing = swing;
  m_purify = purify;
}

void AimClient::start(uint32_t now) {
  m_state = AcState();
  m_state.link = Link::Searching;
  m_events |= EV_LINK | EV_VALUES;
  m_warmup = true;
  m_idle = true;
  m_lastEnd = now;
  m_cycleDue = true;
  m_pollIdx = -1;
  m_retry.kind = Request::None;
  m_hold = false;
  m_wDirty = m_verifyMask = 0;
  m_testIdx = -1;
}

void AimClient::stop() {
  if (m_state.link != Link::Off) m_events |= EV_LINK;
  m_state.link = Link::Off;
  m_state.pendingMask = 0;
  m_wDirty = m_verifyMask = 0;
  m_retry.kind = Request::None;
  m_pollIdx = -1;
  if (m_testIdx >= 0) m_events |= EV_TEST_DONE;
  m_testIdx = -1;
}

void AimClient::buildRead(Request &req, Request::Kind k, uint8_t index, uint8_t fc, uint8_t reg, uint8_t count) {
  req.kind = k;
  req.index = index;
  req.tries = 0;
  req.txLen = modbus::buildRead(m_addr, fc, reg, count, req.tx);
  req.rxWant = modbus::expectedReplyLen(req.tx, req.txLen);
}

bool AimClient::pollJobEnabled(int i) const {
  const PollJob &j = kPoll[i];
  if (j.reg == R_PURIFY && !m_purify) return false;
  return !(j.count == 1 && (m_state.unsupportedMask & bit(j.reg)));
}

bool AimClient::next(Request &req, uint32_t now) {
  if (!running()) return false;
  if (!m_idle && now - m_lastEnd < AIM_GAP_MS) return false;
  if (m_hold) {  // AIM silent: wait for the retry time (a comm test goes now)
    if (m_testIdx < 0 && !due(now, m_holdUntil)) return false;
    m_hold = false;
  }

  if (m_retry.kind != Request::None) {
    req = m_retry;
    m_retry.kind = Request::None;
    return true;
  }
  if (m_warmup) {
    buildRead(req, Request::Warmup, 0, FC_READ_INPUT, R_COMM, 1);
    return true;
  }
  if (m_testIdx >= 0) {
    const uint8_t r = (uint8_t)m_testIdx;
    buildRead(req, Request::Test, r, inputReg(r) ? FC_READ_INPUT : FC_READ_HOLDING, r, 1);
    return true;
  }
  if (m_state.controllable()) {
    for (Reg r : kWriteOrder) {
      if (!(m_wDirty & bit(r)) || now - m_wAt[r] < AIM_WRITE_DEBOUNCE_MS) continue;
      m_wDirty &= ~bit(r);
      m_verifyMask &= ~bit(r);
      req.kind = Request::Write;
      req.index = r;
      req.tries = 0;
      req.txLen = modbus::buildWriteSingle(m_addr, r, m_wVal[r], req.tx);
      req.rxWant = modbus::expectedReplyLen(req.tx, req.txLen);
      return true;
    }
    for (uint8_t r = 0; r < REG_COUNT; r++) {
      if (!(m_verifyMask & bit(r)) || (m_wDirty & bit(r)) || !due(now, m_vDue[r])) continue;
      buildRead(req, Request::Verify, r, FC_READ_HOLDING, r, 1);
      return true;
    }
  }
  if (m_pollIdx < 0) {
    if (!m_cycleDue && now - m_cycleStart < AIM_POLL_MS) return false;
    m_cycleDue = false;
    m_cycleStart = now;
    m_cycleGood = false;
    m_pollIdx = 0;
  }
  while (m_pollIdx < kPollJobs && !pollJobEnabled(m_pollIdx)) m_pollIdx++;
  if (m_pollIdx >= kPollJobs) {  // nothing left (cannot happen: job 0 is always on)
    m_pollIdx = -1;
    return false;
  }
  const PollJob &j = kPoll[m_pollIdx];
  buildRead(req, Request::Poll, (uint8_t)m_pollIdx, j.fc, j.reg, j.count);
  return true;
}

void AimClient::setLink(Link l) {
  if (m_state.link == l) return;
  m_state.link = l;
  m_events |= EV_LINK;
}

bool AimClient::mayResend(uint8_t r) const {
  return resent(r) && (m_sendsMax[r] == 0 || m_sends[r] < m_sendsMax[r]) &&  // 0 = no limit
         m_state.reg[r] == m_from[r] &&       // else: changed on the AC's own remote
         (m_state.power() || !m_fromOn[r]);  // else: switched off meanwhile
}

void AimClient::dropControl() {
  if (m_state.pendingMask) {
    m_state.failedMask |= m_state.pendingMask;
    m_events |= EV_APPLY_FAILED;
  }
  m_state.pendingMask = 0;
  m_wDirty = m_verifyMask = 0;
}

void AimClient::storeReg(uint8_t r, uint16_t v, uint32_t now) {
  const bool known = (m_state.validMask & bit(r)) != 0;
  if (known && m_state.reg[r] == v) return;
  if (r == R_POWER && known) m_state.powerSinceMs = now;  // also changed by the handheld remote
  if (r == R_ERROR) m_events |= EV_ERROR;
  if (r == R_FILTER) m_events |= EV_FILTER;
  m_events |= EV_VALUES;
  m_state.reg[r] = v;
  m_state.validMask |= bit(r);
  // "apply failed", but the AC got there later (slow unit): it is applied after all
  if ((m_state.failedMask & bit(r)) && v == m_state.want[r]) {
    m_state.failedMask &= ~bit(r);
    m_state.refusedMask &= ~bit(r);
    m_events |= EV_APPLIED;
  }
}

// All tries failed. Never gives up: AIM_RETRY_MS later the line gets a
// throw-away frame (the AIM may drop the first one after a quiet line) and
// the poll cycle starts again. An AIM that never answered yet is still
// "searching"; one that answered before is "no reply" (values kept, grey).
void AimClient::failed(const Request &req, uint32_t now) {
  (void)req;
  setLink(m_state.everValid ? Link::NoReply : Link::Searching);
  dropControl();
  m_pollIdx = -1;
  m_cycleDue = true;
  m_warmup = true;
  m_hold = true;
  m_holdUntil = now + AIM_RETRY_MS;
}

void AimClient::complete(const Request &req, const uint8_t *rx, size_t rxLen, uint32_t now) {
  m_idle = false;
  m_lastEnd = now;
  m_stats.requests++;
  uint16_t vals[modbus::kMaxRegs] = {};
  uint8_t exc = 0;
  const Status st = modbus::parseReply(req.tx, req.txLen, rx, rxLen, vals, &exc);
  if (st == Status::Ok) m_stats.ok++;
  else if (st == Status::NoReply) m_stats.noReply++;
  else if (st == Status::Exception) m_stats.exceptions++;
  else m_stats.badFrame++;

  if (req.kind == Request::Test) {  // one try each, the list shows what happened
    if (m_testIdx < 0) return;     // stopped meanwhile
    TestRow &row = m_test[req.index];
    row.fc = req.tx[1];
    row.status = st;
    row.exc = exc;
    row.value = vals[0];
    if (++m_testIdx >= REG_COUNT) {
      m_testIdx = -1;
      m_events |= EV_TEST_DONE;
    }
    return;
  }
  if (req.kind == Request::Warmup) {  // result ignored either way
    m_warmup = false;
    return;
  }
  if (st == Status::Exception && !(req.kind == Request::Poll && req.index == 0)) {
    const PollJob *j = req.kind == Request::Poll ? &kPoll[req.index] : nullptr;
    if (j) {
      for (uint8_t i = 0; i < j->count; i++) m_state.unsupportedMask |= bit(j->reg + i);
    } else {
      const uint32_t b = bit(req.index);
      m_state.unsupportedMask |= b;
      m_state.failedMask |= b;
      m_state.pendingMask &= ~b;
      m_wDirty &= ~b;
      m_verifyMask &= ~b;
      m_events |= EV_APPLY_FAILED;
      return;
    }
  } else if (st != Status::Ok) {
    if (req.tries + 1 < AIM_TRIES) {
      m_retry = req;
      m_retry.tries++;
    } else {
      failed(req, now);
    }
    return;
  }

  switch (req.kind) {
    case Request::Poll: {
      const PollJob &j = kPoll[req.index];
      if (st == Status::Ok) {
        if (j.reg == R_COMM) {
          storeReg(R_COMM, vals[0], now);
          storeReg(R_TYPE, vals[1], now);
          if (vals[0] != 0) {  // AIM up, AC not seen: values not trusted, stop here
            setLink(m_state.everValid ? Link::AimLost : Link::Searching);
            dropControl();
            m_pollIdx = -1;
            return;
          }
          m_cycleGood = true;
          setLink(Link::Ok);
        } else {
          for (uint8_t i = 0; i < j.count; i++) storeReg(j.reg + i, vals[i], now);
        }
      }
      m_pollIdx++;
      while (m_pollIdx < kPollJobs && !pollJobEnabled(m_pollIdx)) m_pollIdx++;
      if (m_pollIdx >= kPollJobs) {
        m_pollIdx = -1;
        if (m_cycleGood && !m_state.everValid) {
          m_state.everValid = true;
          m_state.powerSinceMs = now;  // unknown before: count from now (safe side)
          m_events |= EV_LINK | EV_VALUES;
        }
      }
      return;
    }
    case Request::Write: {
      const uint8_t r = req.index;
      if (writeOnly(r)) {
        m_state.pendingMask &= ~bit(r);
        m_events |= EV_APPLIED;
      } else if (!(m_wDirty & bit(r))) {  // a newer value is queued: it gets its own read-back
        m_verifyMask |= bit(r);
        m_vDue[r] = now + AIM_VERIFY_DELAY_MS;
        m_vTries[r] = 0;
        if (m_sends[r] < 255) m_sends[r]++;  // stays 255 after that (log only)
        if (r == R_MODE) m_sentAt = now;
      }
      return;
    }
    case Request::Verify: {
      const uint8_t r = req.index;
      storeReg(r, vals[0], now);
      if (!(m_state.pendingMask & bit(r))) {
        m_verifyMask &= ~bit(r);
      } else if (vals[0] == m_state.want[r]) {
        m_state.pendingMask &= ~bit(r);
        m_verifyMask &= ~bit(r);
        if (r == R_POWER) m_state.powerSinceMs = now;
        m_events |= EV_APPLIED;
      } else if (r == R_MODE && m_changeover ? now - m_sentAt < AIM_CHANGEOVER_GAP_MS - AIM_VERIFY_DELAY_MS / 2
                                             : ++m_vTries[r] < (mayResend(r) || m_sends[r] > 1 ? AIM_RESEND_TRIES
                                                                                               : AIM_VERIFY_TRIES)) {
        m_vDue[r] = now + AIM_VERIFY_DELAY_MS;
      } else if (mayResend(r)) {
        m_verifyMask &= ~bit(r);
        m_wDirty |= bit(r);
        m_wVal[r] = m_state.want[r];
        m_wAt[r] = now - AIM_WRITE_DEBOUNCE_MS;
      } else {
        m_state.pendingMask &= ~bit(r);
        m_verifyMask &= ~bit(r);
        m_state.failedMask |= bit(r);
        if (r == R_MODE && m_changeover) m_state.refusedMask |= bit(r);
        m_events |= EV_APPLY_FAILED;
      }
      return;
    }
    default:
      return;
  }
}

void AimClient::step(AimTransport &t, uint32_t (*nowFn)()) {
  Request req;
  if (!next(req, nowFn())) return;
  uint8_t rx[modbus::kMaxFrame];
  const size_t n = t.transact(req.tx, req.txLen, rx, req.rxWant, AIM_REPLY_TIMEOUT_MS);
  complete(req, rx, n, nowFn());
}

// ---- Control ----

Result AimClient::queueWrite(Reg r, uint16_t value, uint32_t now) {
  if (!m_state.controllable()) return Result::NotReady;
  const uint32_t b = bit(r);
  if (m_state.unsupportedMask & b) return Result::Unsupported;
  m_state.failedMask &= ~b;
  m_state.refusedMask &= ~b;
  if (!writeOnly(r)) {
    const uint16_t eff = (m_wDirty & b) ? m_wVal[r] : m_state.shown(r);
    if (value == eff) return Result::Unchanged;
    if ((m_wDirty & b) && !(m_verifyMask & b) && value == m_state.reg[r]) {
      m_wDirty &= ~b;  // back to what the AC has before it was sent
      m_state.pendingMask &= ~b;
      return Result::Ok;
    }
    m_state.pendingMask |= b;
    m_state.want[r] = value;
    m_sends[r] = 0;
    m_from[r] = m_state.reg[r];
    m_fromOn[r] = m_state.power();
    m_sendsMax[r] = resent(r) ? AIM_SENDS : 1;
    if (r == R_MODE) {
      const uint16_t from = m_state.reg[R_MODE], c = (uint16_t)Mode::Cool, h = (uint16_t)Mode::Heat;
      m_changeover = (from == c && value == h) || (from == h && value == c);
      m_sendsMax[r] = m_changeover ? AIM_CHANGEOVER_SENDS : AIM_MODE_SENDS;
    } else if (r == R_FAN && m_state.mode() == Mode::Heat) {
      m_sendsMax[r] = 1;  // heating holds the fan: show the AC's fan, no loop
    }
  }
  m_wDirty |= b;
  m_wVal[r] = value;
  m_wAt[r] = now;
  m_events |= EV_VALUES;  // shown value / "Applying..." changed
  return Result::Ok;
}

uint32_t AimClient::powerGuardLeftMs(bool on, uint32_t now) const {
  if (on == m_state.power()) return 0;
  const uint32_t need = (on ? AIM_COMP_MIN_STOP_S : AIM_COMP_MIN_RUN_S) * 1000u;
  const uint32_t el = now - m_state.powerSinceMs;
  return el >= need ? 0 : need - el;
}

Result AimClient::setPower(bool on, Source s, uint32_t now) {
  if (!m_state.controllable()) return Result::NotReady;
  if (s != Source::User && powerGuardLeftMs(on, now)) return Result::Guarded;
  return queueWrite(R_POWER, on ? 1 : 0, now);
}

Result AimClient::setMode(Mode m, Source s, uint32_t now) {
  (void)s;
  if ((uint8_t)m > (uint8_t)Mode::Heat) return Result::OutOfRange;
  return queueWrite(R_MODE, (uint16_t)m, now);
}

Result AimClient::setTempX10(int t, Source s, uint32_t now) {
  (void)s;
  if (!m_state.controllable()) return Result::NotReady;
  const Mode m = m_wDirty & bit(R_MODE) ? (Mode)m_wVal[R_MODE] : m_state.mode();
  if (m == Mode::Fan) return Result::NotInMode;
  if (t < 0) return Result::OutOfRange;
  t = (t + AIM_TEMP_STEP_X10 / 2) / AIM_TEMP_STEP_X10 * AIM_TEMP_STEP_X10;
  if (t < tempMinX10(m) || t > AIM_TEMP_MAX_X10) return Result::OutOfRange;
  return queueWrite(R_SET, (uint16_t)t, now);
}

Result AimClient::setFan(uint8_t fan, Source s, uint32_t now) {
  (void)s;
  if (fan >= AIM_FAN_STEPS) return Result::OutOfRange;
  return queueWrite(R_FAN, fan, now);
}

Result AimClient::setSwing(bool on, uint32_t now) {
  if (!m_swing) return Result::Unsupported;
  return queueWrite(R_SWING, on ? 1 : 0, now);
}

Result AimClient::setPurify(bool on, uint32_t now) {
  if (!m_purify) return Result::Unsupported;
  return queueWrite(R_PURIFY, on ? 1 : 0, now);
}

Result AimClient::setRemoteAllowed(bool allowed, uint32_t now) { return queueWrite(R_REMOTE, allowed ? 1 : 0, now); }

Result AimClient::setBuzzer(bool on, uint32_t now) {
  return queueWrite(R_BUZZER, on ? AIM_BUZZER_ON_VALUE : (AIM_BUZZER_ON_VALUE ? 0 : 1), now);
}

Result AimClient::clearFilterAlarm(uint32_t now) { return queueWrite(R_FILTER_CLR, 1, now); }

bool AimClient::requestTest() {
  if (!running() || m_testIdx >= 0) return false;
  for (auto &r : m_test) r = TestRow();
  m_testIdx = 0;
  return true;
}

}  // namespace aim
