/*
 * AIM-A19N simulator for host tests (header only). Behaves like the bench
 * unit: 03/04/06/16, big-endian registers, CRC-16, no reply to a bad CRC or
 * another address, exception (fc | 0x80) for anything else, ~100 ms reply.
 * Time is a fake clock advanced by every transaction.
 *
 * Fault hooks: aliveAtMs (no reply before this time: AIM still booting),
 * silent (AIM gone), dropFirstAfterOpen (the first frame the AIM hears after
 * the port opened is lost), dropNext, searching (reg 0 = 1, values 0),
 * acLost (reg 0 = 1, values kept), unsupported[], ignoreWrite[] (echo but
 * the AC does not take the value), corruptNext (bad CRC in the reply).
 */
#pragma once

#include <stdint.h>
#include <string.h>

#include <vector>

#include "aim/AcState.h"
#include "aim/AimTransport.h"
#include "aim/ModbusRtu.h"

struct SimFrame {
  uint32_t startMs;  // request sent
  uint32_t endMs;    // reply received / timeout over
  std::vector<uint8_t> tx;
  bool replied;
};

class AimSimulator : public aim::AimTransport {
public:
  explicit AimSimulator(uint32_t *clock) : m_clock(clock) {
    for (int i = 0; i < aim::REG_COUNT; i++) {
      reg[i] = 0;
      unsupported[i] = false;
      ignoreWrite[i] = false;
    }
    for (int i = 13; i <= 15; i++) unsupported[i] = true;  // ERV-only registers
    reg[aim::R_TYPE] = 0x20;                               // some AC type
    reg[aim::R_POWER] = 1;
    reg[aim::R_MODE] = (uint16_t)aim::Mode::Cool;
    reg[aim::R_FAN] = 2;
    reg[aim::R_SET] = 240;
    reg[aim::R_ROOM] = 265;
    reg[aim::R_REMOTE] = 1;
  }

  uint8_t addr = 1;
  uint16_t reg[aim::REG_COUNT];
  bool unsupported[aim::REG_COUNT];
  bool ignoreWrite[aim::REG_COUNT];
  uint32_t replyMs = 100;
  uint32_t aliveAtMs = 0;
  bool silent = false;
  int opens = 0;
  const bool *pcRunning = nullptr;  // set: an AIM frame while it is true = collision
  int collisions = 0;
  bool dropFirstAfterOpen = false;
  int dropNext = 0;
  bool corruptNext = false;
  bool searching = false;
  bool acLost = false;
  bool isOpen = false;
  std::vector<SimFrame> frames;

  bool open() override {
    isOpen = true;
    m_first = true;
    opens++;
    return true;
  }
  void close() override { isOpen = false; }
  void pause(uint32_t ms) override { *m_clock += ms; }

  size_t transact(const uint8_t *tx, size_t txLen, uint8_t *rx, size_t rxWant, uint32_t timeoutMs) override {
    (void)rxWant;
    if (pcRunning && *pcRunning) collisions++;
    SimFrame f;
    f.startMs = *m_clock;
    f.tx.assign(tx, tx + txLen);
    const size_t n = reply(tx, txLen, rx);
    *m_clock += n ? replyMs : timeoutMs;
    f.endMs = *m_clock;
    f.replied = n > 0;
    frames.push_back(f);
    return n;
  }

  int countFc(uint8_t fc) const {
    int c = 0;
    for (auto &f : frames)
      if (f.tx[1] == fc) c++;
    return c;
  }

private:
  uint32_t *m_clock;
  bool m_first = false;

  static uint16_t get16(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }

  size_t finish(uint8_t *out, size_t n) {
    const uint16_t c = modbus::crc16(out, n);
    out[n] = (uint8_t)c;
    out[n + 1] = (uint8_t)(c >> 8);
    if (corruptNext) {
      corruptNext = false;
      out[n] ^= 0x55;
    }
    return n + 2;
  }

  size_t exception(uint8_t fc, uint8_t code, uint8_t *out) {
    out[0] = addr;
    out[1] = fc | 0x80;
    out[2] = code;
    return finish(out, 3);
  }

  uint16_t readValue(int r) const {
    if (r == aim::R_COMM) return (searching || acLost) ? 1 : 0;
    if (r == aim::R_TYPE) return reg[r];
    if (searching) return 0;
    return reg[r];
  }

  size_t reply(const uint8_t *tx, size_t n, uint8_t *out) {
    if (!isOpen || silent || *m_clock < aliveAtMs) return 0;
    if (m_first) {
      m_first = false;
      if (dropFirstAfterOpen) return 0;
    }
    if (dropNext > 0) {
      dropNext--;
      return 0;
    }
    if (n < 4) return 0;
    const uint16_t c = modbus::crc16(tx, n - 2);
    if (tx[n - 2] != (uint8_t)c || tx[n - 1] != (uint8_t)(c >> 8)) return 0;  // bad CRC: silence
    if (tx[0] != addr) return 0;
    const uint8_t fc = tx[1];
    const uint16_t start = get16(tx + 2);
    if (fc == modbus::FC_READ_HOLDING || fc == modbus::FC_READ_INPUT) {
      const uint16_t cnt = get16(tx + 4);
      if (start + cnt > aim::REG_COUNT) return exception(fc, 2, out);
      for (int i = 0; i < cnt; i++)
        if (unsupported[start + i] || start + i == aim::R_FILTER_CLR || start + i == aim::R_BUZZER)
          return exception(fc, 2, out);
      out[0] = addr;
      out[1] = fc;
      out[2] = (uint8_t)(cnt * 2);
      for (int i = 0; i < cnt; i++) {
        const uint16_t v = readValue(start + i);
        out[3 + i * 2] = (uint8_t)(v >> 8);
        out[4 + i * 2] = (uint8_t)v;
      }
      return finish(out, 3 + cnt * 2);
    }
    if (fc == modbus::FC_WRITE_SINGLE) {
      if (start >= aim::REG_COUNT || unsupported[start]) return exception(fc, 2, out);
      if (start == aim::R_FILTER_CLR) {
        reg[aim::R_FILTER] = 0;
      } else if (!ignoreWrite[start]) {
        reg[start] = get16(tx + 4);
      }
      memcpy(out, tx, 6);
      return finish(out, 6);
    }
    if (fc == modbus::FC_WRITE_MULTIPLE) {
      const uint16_t cnt = get16(tx + 4);
      if (start + cnt > aim::REG_COUNT) return exception(fc, 2, out);
      for (int i = 0; i < cnt; i++) reg[start + i] = get16(tx + 7 + i * 2);
      memcpy(out, tx, 6);
      return finish(out, 6);
    }
    return exception(fc, 1, out);
  }
};
