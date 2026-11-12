/*
 * "AA BB CC" hex text for frame logs (PLC, RS-485 PC protocol, Modbus).
 * Header-only so the PC unit tests need nothing extra.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

namespace hex {

// Writes as many whole bytes as fit; buf is always terminated (bufLen > 0).
inline void toHex(const uint8_t *data, size_t n, char *buf, size_t bufLen) {
  size_t o = 0;
  if (bufLen) buf[0] = 0;
  for (size_t i = 0; i < n && o + 4 <= bufLen; i++) o += snprintf(buf + o, bufLen - o, i ? " %02X" : "%02X", data[i]);
}

}  // namespace hex
