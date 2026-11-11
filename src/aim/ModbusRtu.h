/*
 * Modbus RTU frames (main side): CRC-16/Modbus, request builders and reply
 * checks. No I/O, no ESP calls - builds and is unit-tested on the PC.
 * Registers are 16-bit big-endian; the CRC goes low byte first.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace modbus {

constexpr uint8_t FC_READ_HOLDING = 0x03;
constexpr uint8_t FC_READ_INPUT = 0x04;
constexpr uint8_t FC_WRITE_SINGLE = 0x06;
constexpr uint8_t FC_WRITE_MULTIPLE = 0x10;

constexpr size_t kMaxRegs = 32;                        // per request (our longest read is 5)
constexpr size_t kMaxFrame = 9 + kMaxRegs * 2;         // write-multiple request

enum class Status : uint8_t {
  Ok,
  NoReply,      // nothing came back
  Short,        // fewer bytes than the reply needs
  BadCrc,
  WrongAddr,
  WrongFunc,
  Exception,    // function | 0x80, code in *exc
  BadLength,    // byte count does not match the request
  EchoMismatch  // write reply is not the echo of the request
};

const char *statusName(Status s);

uint16_t crc16(const uint8_t *data, size_t n);

// Each returns the frame length written to out (out needs kMaxFrame bytes for
// write-multiple, 8 for the others), or 0 for bad arguments.
size_t buildRead(uint8_t addr, uint8_t fc, uint16_t reg, uint16_t count, uint8_t *out);
size_t buildWriteSingle(uint8_t addr, uint16_t reg, uint16_t value, uint8_t *out);
size_t buildWriteMultiple(uint8_t addr, uint16_t reg, const uint16_t *values, uint16_t count,
                          uint8_t *out);

// Length of a normal reply to this request (exception replies are 5).
size_t expectedReplyLen(const uint8_t *req, size_t reqLen);

// Checks a reply against the request it answers. For a read, the register
// values go to values[] (count from the request). exc gets the exception code.
Status parseReply(const uint8_t *req, size_t reqLen, const uint8_t *rx, size_t rxLen,
                  uint16_t *values, uint8_t *exc);

void toHex(const uint8_t *data, size_t n, char *buf, size_t bufLen);

}  // namespace modbus
