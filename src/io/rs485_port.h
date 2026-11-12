/*
 * RS-485 port bring-up shared by the PC protocol (rs485_link, 8N1) and the
 * Samsung AIM link (aim_uart, 8E1): DE pin as output held LOW (listen),
 * UART driver installed, pins routed, RX flushed. close() releases it so
 * the other link can take the same transceiver.
 */
#pragma once

namespace rs485_port {

struct Pins {
  int uart, tx, rx, de;
};

// false: UART driver install failed (nothing to close).
bool open(const Pins &p, int baud, bool evenParity, int rxBuf);
void close(const Pins &p);

}  // namespace rs485_port
