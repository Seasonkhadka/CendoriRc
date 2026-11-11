#include "aim_uart.h"

#include <stdio.h>

#include "driver/gpio.h"
#include "driver/uart.h"
#include "freertos/FreeRTOS.h"

namespace aim_uart {

namespace {
constexpr int kRxBuf = 256;  // driver minimum is above the FIFO size (128)
}

bool UartTransport::open() {
  if (m_open) return true;
  const uart_port_t u = (uart_port_t)m_p.uart;
  gpio_reset_pin((gpio_num_t)m_p.de);
  gpio_set_direction((gpio_num_t)m_p.de, GPIO_MODE_OUTPUT);
  gpio_set_level((gpio_num_t)m_p.de, 0);  // listen

  uart_config_t cfg = {};
  cfg.baud_rate = m_p.baud;
  cfg.data_bits = UART_DATA_8_BITS;
  cfg.parity = UART_PARITY_EVEN;
  cfg.stop_bits = UART_STOP_BITS_1;
  cfg.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
  cfg.source_clk = UART_SCLK_DEFAULT;
  if (uart_driver_install(u, kRxBuf, 0, 0, nullptr, 0) != ESP_OK) {
    printf("[AIM] UART%d driver install failed\n", m_p.uart);
    return false;
  }
  uart_param_config(u, &cfg);
  uart_set_pin(u, m_p.tx, m_p.rx, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
  uart_flush_input(u);
  m_open = true;
  printf("[AIM] UART%d %d 8E1 TX=%d RX=%d DE=%d open\n", m_p.uart, m_p.baud, m_p.tx, m_p.rx, m_p.de);
  return true;
}

void UartTransport::close() {
  if (!m_open) return;
  gpio_set_level((gpio_num_t)m_p.de, 0);
  uart_driver_delete((uart_port_t)m_p.uart);
  m_open = false;
  printf("[AIM] UART%d closed\n", m_p.uart);
}

size_t UartTransport::transact(const uint8_t *tx, size_t txLen, uint8_t *rx, size_t rxWant,
                               uint32_t timeoutMs) {
  if (!m_open || rxWant < 5) return 0;
  const uart_port_t u = (uart_port_t)m_p.uart;
  uart_flush_input(u);  // drop anything left from a late reply
  gpio_set_level((gpio_num_t)m_p.de, 1);
  uart_write_bytes(u, (const char *)tx, txLen);
  uart_wait_tx_done(u, pdMS_TO_TICKS(100));
  gpio_set_level((gpio_num_t)m_p.de, 0);

  // Header first: an exception reply (fc | 0x80) is only 5 bytes long.
  int got = uart_read_bytes(u, rx, 3, pdMS_TO_TICKS(timeoutMs));
  if (got < 3) return got > 0 ? (size_t)got : 0;
  const size_t total = (rx[1] & 0x80) ? 5 : rxWant;
  // 8E1 at 9600 = 1.15 ms a byte; allow 2 ms a byte + 20 ms.
  const uint32_t restMs = 20 + (uint32_t)(total - 3) * 2;
  const int more = uart_read_bytes(u, rx + 3, total - 3, pdMS_TO_TICKS(restMs));
  return 3 + (more > 0 ? (size_t)more : 0);
}

}  // namespace aim_uart
