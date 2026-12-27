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
/* Immutable images that will only be sampled. Never use for EFBs or
   other framebuffer attachments. Returns zero without texture storage. */
int gl_display_sample_storage(int levels,int width,int height,int bc7);
int gl_display_refresh(void);
void gl_display_picture(Picture picture);
void gl_display_game(unsigned texture, int widescreen, int aa, int sharpness);
void gl_display_overlay(const uint32_t *pixels, int x, int y, int w, int h);
/* At GX present, before the EFB clear. Eight body probes then eight head
 * probes (u, v, minimum depth, radius), bottom-up, radius in units of width.
 * Pass NULL to disable occlusion. Only local captures read the bitmask. */
void gl_display_tag_depth(unsigned depth_tex, const float probes[16][4]);
unsigned gl_display_tag_mask(void);
/* Top-down straight-alpha BGRA at stride 320, up to 320x64 pixels.
 * Place in 1920x1080 HUD coordinates after gl_display_game. */
void gl_display_tag(const uint32_t *pixels, unsigned seat, int x, int y, int w, int h, int opacity);
int gl_display_swap(const uint32_t *pixels);
void gl_display_shutdown(void);
/* One game-only picture in flight, 480x270 or 1280x720. Request after
 * gl_display_game on the display thread. Take writes width*height*3
 * top-down RGB bytes, returning 1 on success, 0 while busy or -1 on
 * failure. A large picture is copied over several calls to the same buffer. Cancel on revocation or a change of capture session. */
int gl_display_request_game(int width,int height);
int gl_display_take_game(unsigned char *rgb,int width,int height);
void gl_display_cancel_game(void);
/* Only for explicitly requested screenshots and one-shot driving tests. */
int gl_display_capture(uint32_t *pixels, int stride, int probe);
#ifdef __cplusplus
}
#endif
