/* SPDX-License-Identifier: GPL-3.0-or-later
 * 64 KiB R_X address layout adapted from PS5_Vulkan src/demo_renderer.cpp
 * Copyright (C) 2026 BlackBearReloaded, Mihawk-99.
 * https://github.com/mihawk-99/PS5_Vulkan/blob/main/src/demo_renderer.cpp
 */
#pragma once

#include <stdint.h>
#include <emmintrin.h>

enum { FRAME_W = 1920, FRAME_H = 1080, FRAME_SLOT = 16 << 20 };
_Static_assert(FRAME_W % 128 == 0 && FRAME_H % 8 == 0, "expected full microtiles");
_Static_assert((FRAME_W / 128) * ((FRAME_H + 127) / 128) * 65536 <= FRAME_SLOT,
               "scanout slot is too small");

/* Each 4x8 group occupies two full cache lines. Stream into the aligned WC
 * mapping in complete lines and drain stores before submitting the flip. */
static void scanout_copy(void *dst, const uint32_t *src)
{
    for (unsigned y = 0; y < FRAME_H; y += 8) {
        unsigned row = (y >> 7) * (FRAME_W / 128);
        unsigned y_bits = ((y & 120) << 5) ^ ((y & 8) << 9) ^ ((y & 64) << 8);
        for (unsigned x = 0; x < FRAME_W; x += 4) {
            unsigned x_bits = ((x & 28) << 5) ^ ((x & 64) << 4) ^
                              ((x & 32) << 6) ^ ((x & 80) << 9);
            unsigned offset = ((row + (x >> 7)) << 16) | (x_bits ^ y_bits);
            __m128i *tile = (__m128i *)((uint8_t *)dst + offset);
            for (unsigned i = 0; i < 8; ++i) {
                const uint32_t *p = src + (y + i) * FRAME_W + x;
                _mm_stream_si128(tile + i, _mm_loadu_si128((const __m128i *)p));
            }
        }
    }
    _mm_sfence();
}
