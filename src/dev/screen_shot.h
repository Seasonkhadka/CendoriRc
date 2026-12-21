/*
 * "shot" serial command (development build only, see dev_tools.h): sends the
 * panel's frame buffer (800x480 RGB565) over UART0 as text lines, which
 * tools/screenshot.py turns into a PNG. Other log lines may appear in between
 * and are ignored by the script.
 *
 * "shot" sends at the console speed (115200, ~9 s). "shot N" (the script
 * uses 921600, ~1 s) first prints "@BAUD N", waits 100 ms for the PC to
 * switch, sends at N baud and then goes back to 115200 by itself.
 *
 *   @SHOT <w> <h> <bytes> <crc32 hex> <lines>   start (size / CRC-32 of the packed data)
 *   @S<seq, 4 hex> <base64, up to 72 bytes>     one per line, seq from 0
 *   @SEND <lines>                               end
 *
 * Packed data: the pixels in row order (uint16, little-endian) as records
 *   h < 0x80         h + 1 pixels follow (2 bytes each)
 *   h >= 0x80, l     ((h & 0x7F) << 8 | l) + 1 copies of the pixel that follows
 *
 * "shot N z" (the UI preview's "실제 보드" tab, tools/ui_preview/board_link.py): the
 * same lines, but the start line ends with " z" and the data is packed as in
 * dev/shot_lz.h. Much smaller on the light settings screen: 590 KB -> 99 KB, at
 * 3000000 baud 1.1 s in all (plain packing: 5.6 s at 2000000); dashboard 0.6 s.
 * Packing takes 150 - 210 ms, and 768 KB more PSRAM while it runs (a still copy of
 * the screen). Measured on the board, 2026-12-18.
 */
#pragma once

#include "dev/dev_tools.h"

#if RC_DEV_TOOLS
#include "esp_lcd_types.h"

namespace screen_shot {

void begin(esp_lcd_panel_handle_t panel);  // after esp_lcd_new_rgb_panel()
void command(const char* arg);             // "shot" / "shot N" / "shot N z": arg = text after "shot"

}  // namespace screen_shot
#endif
