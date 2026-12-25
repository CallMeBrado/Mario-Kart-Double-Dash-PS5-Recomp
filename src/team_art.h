/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* On the display thread, read the native selection art once. NULL releases it.
 * Successful lookups return 64x64 straight-alpha AARRGGBB pixels valid until
 * the next load. Missing images return NULL and zero dimensions. */
void team_art_load(const char *iso);
const uint32_t *driver_art(unsigned id,int *width,int *height); /* 1..20 */
const uint32_t *kart_art(unsigned id,int *width,int *height);   /* 0..20 */

#ifdef __cplusplus
}
#endif
