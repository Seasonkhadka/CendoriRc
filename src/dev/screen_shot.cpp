#include "dev/screen_shot.h"

#if RC_DEV_TOOLS
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sdkconfig.h"

#include "driver/uart.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_rgb.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "dev/shot_lz.h"

namespace screen_shot {

namespace {

constexpr int kW = 800;
constexpr int kH = 480;
// 72 bytes = 96 base64 characters: a whole line fits the 128-byte UART FIFO,
// so printf hardly waits and the task sleeps in uart_wait_tx_done() instead.
constexpr size_t kChunk = 72;

// "shot N": the data goes at N baud, then the console is back at its own speed.
// The FTDI (COM7) and UART0 both take 921600 with < 0.2 % error: 8x faster.
constexpr uint32_t kConsoleBaud = CONFIG_ESP_CONSOLE_UART_BAUDRATE;
constexpr uint32_t kFastMin = 115200;
constexpr uint32_t kFastMax = 3000000;
constexpr uint32_t kSwitchMs = 100;  // after "@BAUD": time for the PC to switch its port

esp_lcd_panel_handle_t s_panel = nullptr;

void setBaud(uint32_t baud) {
	uart_wait_tx_done(UART_NUM_0, pdMS_TO_TICKS(100));	// last byte out at the old speed
	uart_set_baudrate(UART_NUM_0, baud);
}

size_t pack(const uint16_t* px, size_t n, uint8_t* out) {
	size_t i = 0, o = 0;
	while( i < n ) {
		size_t r = 1;
		while( i + r < n && r < 32768 && px[i + r] == px[i] ) r++;
		if( r >= 3 ) {
			out[o++] = (uint8_t)(0x80 | ((r - 1) >> 8));
			out[o++] = (uint8_t)((r - 1) & 0xFF);
			out[o++] = (uint8_t)(px[i] & 0xFF);
			out[o++] = (uint8_t)(px[i] >> 8);
			i += r;
			continue;
		}
		const size_t start = i;
		size_t lit = 0;
		while( i < n && lit < 128 && !(i + 2 < n && px[i] == px[i + 1] && px[i] == px[i + 2]) ) {
			i++;
			lit++;
		}
		out[o++] = (uint8_t)(lit - 1);
		memcpy(out + o, px + start, lit * 2);
		o += lit * 2;
	}
	return o;
}

uint32_t crc32(const uint8_t* d, size_t n) {  // same as zlib.crc32
	uint32_t c = 0xFFFFFFFFu;
	for( size_t i = 0 ; i < n ; i++ ) {
		c ^= d[i];
		for( int k = 0 ; k < 8 ; k++ ) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
	}
	return ~c;
}

void base64(const uint8_t* in, size_t n, char* out) {
	static const char k[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	size_t o = 0;
	for( size_t i = 0 ; i < n ; i += 3 ) {
		const uint32_t v = (uint32_t)in[i] << 16 | (i + 1 < n ? (uint32_t)in[i + 1] << 8 : 0u) |
						   (i + 2 < n ? (uint32_t)in[i + 2] : 0u);
		out[o++] = k[(v >> 18) & 63];
		out[o++] = k[(v >> 12) & 63];
		out[o++] = i + 1 < n ? k[(v >> 6) & 63] : '=';
		out[o++] = i + 2 < n ? k[v & 63] : '=';
	}
	out[o] = 0;
}

// "shot N z": a still copy of the screen, packed with shot_lz. A copy points at pixels sent
// before, so it cannot be packed from the frame buffer while the UI draws into it.
// Returns the packed size, 0 = out of memory.
size_t packLz(const uint16_t* fb, size_t n, uint8_t* out) {
	uint16_t* still = (uint16_t*)heap_caps_malloc(n * 2, MALLOC_CAP_SPIRAM);
	uint32_t* table = (uint32_t*)heap_caps_malloc(shot_lz::kTableSize * sizeof(uint32_t), MALLOC_CAP_INTERNAL);
	if( !table ) table = (uint32_t*)heap_caps_malloc(shot_lz::kTableSize * sizeof(uint32_t), MALLOC_CAP_SPIRAM);
	size_t len = 0;
	if( still && table ) {
		memcpy(still, fb, n * 2);
		len = shot_lz::pack(still, n, kW, out, table);
	}
	heap_caps_free(table);
	heap_caps_free(still);
	return len;
}

}  // namespace

void begin(esp_lcd_panel_handle_t panel) { s_panel = panel; }

void command(const char* arg) {
	char* rest = nullptr;
	uint32_t baud = (uint32_t)strtoul(arg, &rest, 10);
	if( baud < kFastMin || baud > kFastMax ) baud = kConsoleBaud;
	const bool lz = strchr(rest, 'z') != nullptr;
	void* fb = nullptr;
	if( !s_panel || esp_lcd_rgb_panel_get_frame_buffer(s_panel, 1, &fb) != ESP_OK || !fb ) {
		printf("[SHOT] no frame buffer\n");
		return;
	}
	const size_t n = (size_t)kW * kH;
	// worst case of both packings: every pixel "as it is" (n * 2 + n / 128 + 16)
	uint8_t* buf = (uint8_t*)heap_caps_malloc(shot_lz::worstCase(n), MALLOC_CAP_SPIRAM);
	if( !buf ) {
		printf("[SHOT] out of memory\n");
		return;
	}
	const int64_t t0 = esp_timer_get_time();
	// plain: ~50 ms, one picture, little tearing
	const size_t len = lz ? packLz((const uint16_t*)fb, n, buf) : pack((const uint16_t*)fb, n, buf);
	const int64_t t1 = esp_timer_get_time();
	if( !len ) {
		printf("[SHOT] out of memory\n");
		heap_caps_free(buf);
		return;
	}
	const unsigned lines = (unsigned)((len + kChunk - 1) / kChunk);
	if( baud != kConsoleBaud ) {
		printf("@BAUD %lu\n", (unsigned long)baud);
		fflush(stdout);
		uart_wait_tx_done(UART_NUM_0, pdMS_TO_TICKS(100));
		vTaskDelay(pdMS_TO_TICKS(kSwitchMs));
		setBaud(baud);
	}
	printf("@SHOT %d %d %u %08lX %u%s\n", kW, kH, (unsigned)len, (unsigned long)crc32(buf, len), lines,
		   lz ? " z" : "");
	char b64[kChunk / 3 * 4 + 1];
	for( unsigned s = 0 ; s < lines ; s++ ) {
		const size_t off = (size_t)s * kChunk;
		base64(buf + off, len - off < kChunk ? len - off : kChunk, b64);
		printf("@S%04X %s\n", s, b64);
		fflush(stdout);
		uart_wait_tx_done(UART_NUM_0, pdMS_TO_TICKS(100));
	}
	printf("@SEND %u\n", lines);
	fflush(stdout);
	if( baud != kConsoleBaud ) setBaud(kConsoleBaud);  // back to normal whatever the PC does
	printf("[SHOT] %u bytes (%u%% of raw), packed in %lld ms, sent in %lld ms at %lu baud\n", (unsigned)len,
		   (unsigned)(len * 100 / (n * 2)), (long long)((t1 - t0) / 1000),
		   (long long)((esp_timer_get_time() - t1) / 1000), (unsigned long)baud);
	heap_caps_free(buf);
}

}  // namespace screen_shot
#endif
