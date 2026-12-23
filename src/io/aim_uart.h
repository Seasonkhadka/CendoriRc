/*
 * AimTransport over an ESP32 UART + RS-485 transceiver, 8E1 (AIM-A19N).
 * Any UART / pins: today AimConfig.h gives UART1 / GPIO17,18,48 (shared with
 * rs485_link, which AcController stops first). The UART driver is installed
 * in open() and removed in close(), so the port can be handed back.
 */
#pragma once

#include "aim/AimTransport.h"

namespace aim_uart {

struct Port {
  int uart, tx, rx, de, baud;
};

class UartTransport : public aim::AimTransport {
public:
  explicit UartTransport(const Port &p) : m_p(p) {}
  bool open() override;
  void close() override;
  size_t transact(const uint8_t *tx, size_t txLen, uint8_t *rx, size_t rxWant, uint32_t timeoutMs) override;
  void pause(uint32_t ms) override;
  bool isOpen() const { return m_open; }
  // Last transact (AIM_PLC_WINDOW): TX end -> first RX byte in ms, -1 = no
  // answer, -2 = no window (nothing sent); late = answered after the window.
  int lastDelayMs() const { return m_lastDelayMs; }
  bool lastLate() const { return m_lastLate; }

private:
  size_t transactFree(const uint8_t *tx, size_t txLen, uint8_t *rx, size_t rxWant, uint32_t timeoutMs);
  size_t transactInWindow(const uint8_t *tx, size_t txLen, uint8_t *rx, size_t rxWant);
  Port m_p;
  bool m_open = false;
  int m_lastDelayMs = -1;
  bool m_lastLate = false;
};

}  // namespace aim_uart
