// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>
#include "picture.h"
#ifdef __cplusplus
extern "C" {
#endif
/* The display thread owns the context for its entire lifetime. */
int gl_display_init(int height, int cap, void (*record)(const char *,int));
int gl_display_active(void);
int gl_display_bc7_storage(int levels,int width,int height);
int gl_display_refresh(void);
void gl_display_picture(Picture picture);
void gl_display_game(unsigned texture, int widescreen, int aa, int sharpness);
void gl_display_overlay(const uint32_t *pixels, int x, int y, int w, int h);
int gl_display_swap(const uint32_t *pixels);
void gl_display_shutdown(void);
/* Only for explicitly requested screenshots and one-shot driving tests. */
int gl_display_capture(uint32_t *pixels, int stride, int probe);
#ifdef __cplusplus
}
#endif
