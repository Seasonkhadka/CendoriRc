/*
 * Byte transport to one AIM-A19N. The ESP version is io/aim_uart (any UART /
 * pins, 8E1, DE pin); tests use a simulator. The client never knows which.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace aim {

class AimTransport {
public:
  virtual ~AimTransport() {}
  virtual bool open() = 0;
  virtual void close() = 0;
  // Sends tx, then collects the reply into rx. rxWant = length of a normal
  // reply (an exception reply is 5 bytes; the transport stops there too).
  // Returns the bytes received (0 = no reply within timeoutMs).
  virtual size_t transact(const uint8_t *tx, size_t txLen, uint8_t *rx, size_t rxWant,
                          uint32_t timeoutMs) = 0;
  // Bus silence between frames (scan); the simulator advances its clock.
  virtual void pause(uint32_t ms) { (void)ms; }
};

}  // namespace aim
