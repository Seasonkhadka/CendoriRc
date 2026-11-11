#include "ModbusRtu.h"

#include <stdio.h>
#include <string.h>

namespace modbus {

namespace {

void put16(uint8_t *p, uint16_t v) {
  p[0] = (uint8_t)(v >> 8);
  p[1] = (uint8_t)v;
}

uint16_t get16(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }

size_t addCrc(uint8_t *out, size_t n) {
  const uint16_t c = crc16(out, n);
  out[n] = (uint8_t)c;  // low byte first
  out[n + 1] = (uint8_t)(c >> 8);
  return n + 2;
}

bool crcOk(const uint8_t *f, size_t n) {
  if (n < 4) return false;
  const uint16_t c = crc16(f, n - 2);
  return f[n - 2] == (uint8_t)c && f[n - 1] == (uint8_t)(c >> 8);
}

}  // namespace

const char *statusName(Status s) {
  switch (s) {
    case Status::Ok: return "ok";
    case Status::NoReply: return "no reply";
    case Status::Short: return "short";
    case Status::BadCrc: return "bad crc";
    case Status::WrongAddr: return "wrong addr";
    case Status::WrongFunc: return "wrong func";
    case Status::Exception: return "exception";
    case Status::BadLength: return "bad length";
    case Status::EchoMismatch: return "echo mismatch";
  }
  return "?";
}

uint16_t crc16(const uint8_t *data, size_t n) {
  uint16_t crc = 0xFFFF;
  for (size_t i = 0; i < n; i++) {
    crc ^= data[i];
    for (int b = 0; b < 8; b++) crc = (crc & 1) ? (uint16_t)((crc >> 1) ^ 0xA001) : (uint16_t)(crc >> 1);
  }
  return crc;
}

size_t buildRead(uint8_t addr, uint8_t fc, uint16_t reg, uint16_t count, uint8_t *out) {
  if ((fc != FC_READ_HOLDING && fc != FC_READ_INPUT) || count == 0 || count > kMaxRegs) return 0;
  out[0] = addr;
  out[1] = fc;
  put16(out + 2, reg);
  put16(out + 4, count);
  return addCrc(out, 6);
}

size_t buildWriteSingle(uint8_t addr, uint16_t reg, uint16_t value, uint8_t *out) {
  out[0] = addr;
  out[1] = FC_WRITE_SINGLE;
  put16(out + 2, reg);
  put16(out + 4, value);
  return addCrc(out, 6);
}

size_t buildWriteMultiple(uint8_t addr, uint16_t reg, const uint16_t *values, uint16_t count,
                          uint8_t *out) {
  if (count == 0 || count > kMaxRegs) return 0;
  out[0] = addr;
  out[1] = FC_WRITE_MULTIPLE;
  put16(out + 2, reg);
  put16(out + 4, count);
  out[6] = (uint8_t)(count * 2);
  for (uint16_t i = 0; i < count; i++) put16(out + 7 + i * 2, values[i]);
  return addCrc(out, 7 + count * 2);
}

size_t expectedReplyLen(const uint8_t *req, size_t reqLen) {
  if (reqLen < 8) return 0;
  switch (req[1]) {
    case FC_READ_HOLDING:
    case FC_READ_INPUT: return 5 + get16(req + 4) * 2;
    case FC_WRITE_SINGLE:
    case FC_WRITE_MULTIPLE: return 8;
    default: return 0;
  }
}

Status parseReply(const uint8_t *req, size_t reqLen, const uint8_t *rx, size_t rxLen,
                  uint16_t *values, uint8_t *exc) {
  if (exc) *exc = 0;
  if (rxLen == 0) return Status::NoReply;
  if (rxLen < 5) return Status::Short;
  const uint8_t fc = req[1];
  if (rx[1] == (uint8_t)(fc | 0x80)) {  // exception: addr, fc|0x80, code, crc
    if (!crcOk(rx, 5)) return Status::BadCrc;
    if (rx[0] != req[0]) return Status::WrongAddr;
    if (exc) *exc = rx[2];
    return Status::Exception;
  }
  const size_t want = expectedReplyLen(req, reqLen);
  if (rxLen < want) return crcOk(rx, rxLen) ? Status::BadLength : Status::Short;
  if (!crcOk(rx, want)) return Status::BadCrc;
  if (rx[0] != req[0]) return Status::WrongAddr;
  if (rx[1] != fc) return Status::WrongFunc;
  if (fc == FC_READ_HOLDING || fc == FC_READ_INPUT) {
    const uint16_t count = get16(req + 4);
    if (rx[2] != count * 2) return Status::BadLength;
    for (uint16_t i = 0; i < count; i++)
      if (values) values[i] = get16(rx + 3 + i * 2);
    return Status::Ok;
  }
  // 06: whole echo. 16: echo of address + count.
  if (memcmp(rx, req, 6) != 0) return Status::EchoMismatch;
  return Status::Ok;
}

void toHex(const uint8_t *data, size_t n, char *buf, size_t bufLen) {
  size_t o = 0;
  if (bufLen) buf[0] = 0;
  for (size_t i = 0; i < n && o + 4 <= bufLen; i++) o += snprintf(buf + o, bufLen - o, i ? " %02X" : "%02X", data[i]);
}

}  // namespace modbus
