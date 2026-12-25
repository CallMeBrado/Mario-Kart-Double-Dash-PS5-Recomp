/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdint.h>
void course_previews_load(const char *iso);
/* Zero-based index in cup order. NULL if the preview was unavailable. */
const uint32_t *course_preview(unsigned index);
/* Zero-based in arena menu order. Both preview types use 256x184 opaque
 * AARRGGBB pixels. Missing images return NULL. */
const uint32_t *arena_preview(unsigned index);
/* 0 Balloon Battle, 1 Shine Thief, 2 Bob-omb Blast. Straight alpha. */
const uint32_t *battle_icon(unsigned index,int *width,int *height);
/* Same order as battle_icon, using the 272x160 mode selection photos. */
const uint32_t *battle_scene(unsigned index,int *width,int *height);
