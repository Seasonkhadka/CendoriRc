#include "aim_uart.h"

#include <stdio.h>

#include "driver/gpio.h"
#include "driver/uart.h"
#include "aim/AimConfig.h"
#include "esp_timer.h"
#include "io/plc_window.h"
#include "io/rs485_port.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace aim_uart {

namespace {
constexpr int kRxBuf = 256;  // driver minimum is above the FIFO size (128)
}

bool UartTransport::open() {
  if (m_open) return true;
  if (!rs485_port::open({m_p.uart, m_p.tx, m_p.rx, m_p.de}, m_p.baud, true, kRxBuf)) {
    printf("[AIM] UART%d driver install failed\n", m_p.uart);
    return false;
  }
  // One byte is enough to wake the reader: the first-byte time is the AIM's delay.
  uart_set_rx_full_threshold((uart_port_t)m_p.uart, 1);
  uart_set_rx_timeout((uart_port_t)m_p.uart, 2);
  m_open = true;
  printf("[AIM] UART%d %d 8E1 TX=%d RX=%d DE=%d open\n", m_p.uart, m_p.baud, m_p.tx, m_p.rx, m_p.de);
  return true;
}

void UartTransport::close() {
  if (!m_open) return;
  rs485_port::close({m_p.uart, m_p.tx, m_p.rx, m_p.de});
  m_open = false;
  printf("[AIM] UART%d closed\n", m_p.uart);
}

void UartTransport::pause(uint32_t ms) { vTaskDelay(pdMS_TO_TICKS(ms)); }

size_t UartTransport::transact(const uint8_t *tx, size_t txLen, uint8_t *rx, size_t rxWant,
                               uint32_t timeoutMs) {
  if (!m_open || rxWant < 5) return 0;
#if AIM_PLC_WINDOW
  (void)timeoutMs;  // the window end is the limit
  return transactInWindow(tx, txLen, rx, rxWant);
#else
  return transactFree(tx, txLen, rx, rxWant, timeoutMs);
#endif
}

namespace {
void sendFrame(uart_port_t u, int de, const uint8_t *tx, size_t txLen) {
  uart_flush_input(u);  // drop anything left from a late reply
  gpio_set_level((gpio_num_t)de, 1);
  uart_write_bytes(u, (const char *)tx, txLen);
  uart_wait_tx_done(u, pdMS_TO_TICKS(100));
  gpio_set_level((gpio_num_t)de, 0);
}

TickType_t ticksUntil(int64_t atUs) {
  const int64_t left = atUs - esp_timer_get_time();
  return left > 0 ? pdMS_TO_TICKS((uint32_t)((left + 999) / 1000)) : 0;
}
}  // namespace

size_t UartTransport::transactFree(const uint8_t *tx, size_t txLen, uint8_t *rx, size_t rxWant,
                                   uint32_t timeoutMs) {
  const uart_port_t u = (uart_port_t)m_p.uart;
  sendFrame(u, m_p.de, tx, txLen);
  // Header first: an exception reply (fc | 0x80) is only 5 bytes long.
  int got = uart_read_bytes(u, rx, 3, pdMS_TO_TICKS(timeoutMs));
  if (got < 3) return got > 0 ? (size_t)got : 0;
  const size_t total = (rx[1] & 0x80) ? 5 : rxWant;
  // 8E1 at 9600 = 1.15 ms a byte; allow 2 ms a byte + 20 ms.
  const uint32_t restMs = 20 + (uint32_t)(total - 3) * 2;
  const int more = uart_read_bytes(u, rx + 3, total - 3, pdMS_TO_TICKS(restMs));
  return 3 + (more > 0 ? (size_t)more : 0);
}

// One request in the PLC 충전 window after our reply (plc_window.h); the
// answer counts only if complete by the window end. A late answer is still
// timed (listening only) and then dropped: the client asks again next cycle.
size_t UartTransport::transactInWindow(const uint8_t *tx, size_t txLen, uint8_t *rx, size_t rxWant) {
  const uart_port_t u = (uart_port_t)m_p.uart;
  m_lastLate = false;
  int64_t deadline = 0;
  if (!plc_window::wait(AIM_WINDOW_WAIT_MS, &deadline)) {
    m_lastDelayMs = -2;
    plc_window::noteNoWindow();
    return 0;
  }
  sendFrame(u, m_p.de, tx, txLen);
  const int64_t txEnd = esp_timer_get_time();

  int got = uart_read_bytes(u, rx, 1, ticksUntil(deadline));
  if (got < 1) {
    // Not even started in time: listen on (nothing is sent) only to log the delay.
    got = uart_read_bytes(u, rx, 1, ticksUntil(txEnd + (int64_t)AIM_MEASURE_MS * 1000));
    m_lastDelayMs = got > 0 ? (int)((esp_timer_get_time() - txEnd) / 1000) : -1;
    m_lastLate = got > 0;
    plc_window::noteAim(m_lastDelayMs, false);
    return 0;
  }
  m_lastDelayMs = (int)((esp_timer_get_time() - txEnd) / 1000);
  size_t have = 1;
  int more = uart_read_bytes(u, rx + have, 2, ticksUntil(deadline));  // header: exception replies are 5 bytes
  if (more > 0) have += (size_t)more;
  if (have >= 3) {
    const size_t total = (rx[1] & 0x80) ? 5 : rxWant;
    if (total > have) {
      more = uart_read_bytes(u, rx + have, total - have, ticksUntil(deadline));
      if (more > 0) have += (size_t)more;
    }
    if (have >= total) {
      plc_window::noteAim(m_lastDelayMs, true);
      return total;
    }
  }
  m_lastLate = true;  // started in time, not finished: dropped
  plc_window::noteAim(m_lastDelayMs, false);
  return 0;
}

}  // namespace aim_uart
