/*
 * Packing for "shot N z" (dev/screen_shot.h): pixels that repeat an earlier part of
 * the picture are sent as "copy <length> pixels from <distance> pixels back".
 *
 * Why: the light settings screen has a dithered background (colours change every
 * 1-2 pixels in a pattern 4 pixels wide), so the run packing of plain "shot" saves
 * almost nothing there (595 KB of 768 KB). This packing: ~92 KB, and a dark
 * dashboard 70 KB -> ~27 KB (measured on real pictures, 2026-12-18).
 *
 * Records (pixels are uint16 little-endian, in row order):
 *   h < 0x80          h + 1 pixels follow as they are
 *   h >= 0x80         copy pixels already sent
 *       h & 0x3F      0x3F: the length (1..65535) follows as 2 bytes, little-endian
 *                     else: length = (h & 0x3F) + 2 (same distance) or + 4 (new distance)
 *       h & 0x40      set: the distance (1..65535 pixels) follows as 2 bytes, after the length
 *                     clear: same distance as the copy before
 *   A copy may reach into itself (distance < length): it repeats the last pixels.
 *
 * Only standard C++ here, so the PC can build it too. Included from screen_shot.cpp
 * only, inside RC_DEV_TOOLS: not in the product build.
 * The unpacker is _unpack_lz() in tools/ui_preview/board_link.py.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace shot_lz {

constexpr size_t kTableSize = 4096;	 // uint32_t each: where 4 pixels with this hash were last seen
constexpr size_t kMaxLen = 65535;
constexpr size_t kMaxDist = 65535;
constexpr size_t kMinSame = 2;	// shortest copy worth its record: 1 byte at the same distance,
constexpr size_t kMinNew = 4;	// 3 bytes at a new one

inline size_t worstCase(size_t n) { return n * 2 + n / 128 + 16; }  // nothing repeats: all "as they are"

inline size_t matchLen(const uint16_t* px, size_t n, size_t i, size_t dist) {
	if( dist == 0 || dist > i ) return 0;
	const size_t lim = n - i < kMaxLen ? n - i : kMaxLen;
	size_t m = 0;
	while( m < lim && px[i + m - dist] == px[i + m] ) m++;
	return m;
}

inline size_t putPixels(const uint16_t* px, size_t start, size_t end, uint8_t* out, size_t o) {
	while( start < end ) {
		const size_t k = end - start < 128 ? end - start : 128;
		out[o++] = (uint8_t)(k - 1);
		memcpy(out + o, px + start, k * 2);
		o += k * 2;
		start += k;
	}
	return o;
}

// px: n pixels, w pixels per row. out: worstCase(n) bytes. table: kTableSize entries.
// The pixels must not change while this runs (a copy points at pixels sent before).
inline size_t pack(const uint16_t* px, size_t n, size_t w, uint8_t* out, uint32_t* table) {
	memset(table, 0, kTableSize * sizeof(uint32_t));
	// A dither pattern repeats every 2 or 4 pixels, along the row and down the rows.
	const size_t nearby[4] = {4, 2, w * 4, w * 2};
	size_t i = 0, o = 0, plain = 0, last = 0;  // plain: first pixel not sent yet; last: distance of the last copy
	while( i < n ) {
		size_t len = 0, dist = 0;
		long gain = 0;	// bytes saved against sending the pixels as they are
		if( last ) {
			const size_t m = matchLen(px, n, i, last);
			if( m >= kMinSame ) {
				gain = (long)m * 2 - (m <= 0x3E + kMinSame ? 1 : 3);
				len = m;
				dist = last;
			}
		}
		size_t cand[5];
		int cands = 0;
		for( size_t d : nearby )
			if( d <= kMaxDist ) cand[cands++] = d;
		if( i + 4 <= n ) {
			const uint32_t a = (uint32_t)px[i] | (uint32_t)px[i + 1] << 16;
			const uint32_t b = (uint32_t)px[i + 2] | (uint32_t)px[i + 3] << 16;
			const uint32_t h = (a * 2654435761u + b * 2246822519u) >> 20;  // 12 bits: kTableSize
			const uint32_t seen = table[h];								   // position + 1
			table[h] = (uint32_t)i + 1;
			if( seen && i + 1 - seen <= kMaxDist ) cand[cands++] = i + 1 - seen;
		}
		for( int c = 0 ; c < cands ; c++ ) {
			if( cand[c] == last ) continue;
			const size_t m = matchLen(px, n, i, cand[c]);
			if( m < kMinNew ) continue;
			const long g = (long)m * 2 - (m <= 0x3E + kMinNew ? 3 : 5);
			if( g > gain ) {
				gain = g;
				len = m;
				dist = cand[c];
			}
		}
		if( !len ) {
			i++;
			continue;
		}
		o = putPixels(px, plain, i, out, o);
		const bool same = dist == last;
		const size_t base = len - (same ? kMinSame : kMinNew);
		const uint8_t head = (uint8_t)(0x80 | (same ? 0 : 0x40));
		if( base < 0x3F ) {
			out[o++] = (uint8_t)(head | base);
		} else {
			out[o++] = (uint8_t)(head | 0x3F);
			out[o++] = (uint8_t)(len & 0xFF);
			out[o++] = (uint8_t)(len >> 8);
		}
		if( !same ) {
			out[o++] = (uint8_t)(dist & 0xFF);
			out[o++] = (uint8_t)(dist >> 8);
		}
		last = dist;
		i += len;
		plain = i;
	}
	return putPixels(px, plain, n, out, o);
}

}  // namespace shot_lz
