#include "rs485_port.h"

#include "driver/gpio.h"
#include "driver/uart.h"

namespace rs485_port {

bool open(const Pins &p, int baud, bool evenParity, int rxBuf) {
  const uart_port_t u = (uart_port_t)p.uart;
  gpio_reset_pin((gpio_num_t)p.de);
  gpio_set_direction((gpio_num_t)p.de, GPIO_MODE_OUTPUT);
  gpio_set_level((gpio_num_t)p.de, 0);  // listen

  uart_config_t cfg = {};
  cfg.baud_rate = baud;
  cfg.data_bits = UART_DATA_8_BITS;
  cfg.parity = evenParity ? UART_PARITY_EVEN : UART_PARITY_DISABLE;
  cfg.stop_bits = UART_STOP_BITS_1;
  cfg.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
  cfg.source_clk = UART_SCLK_DEFAULT;
  if (uart_driver_install(u, rxBuf, 0, 0, nullptr, 0) != ESP_OK) return false;
  uart_param_config(u, &cfg);
  uart_set_pin(u, p.tx, p.rx, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
  uart_flush_input(u);
  return true;
}

void close(const Pins &p) {
  gpio_set_level((gpio_num_t)p.de, 0);
  uart_driver_delete((uart_port_t)p.uart);
}

}  // namespace rs485_port
