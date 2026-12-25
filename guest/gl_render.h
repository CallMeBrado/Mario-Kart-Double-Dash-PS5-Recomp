// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "gx/render.h"
#include "netplay.h"

namespace gl_render {
struct FrameStats { unsigned draws, culled, pairs, shadows; };
FrameStats stats();
// The platform owns the current GL context and loads GLAD before this call.
bool configure(int height, bool widescreen, const char *cache_path);
// Display thread. 1 disables anisotropy. The driver limit is rounded
// down to a supported menu choice, up to 16x.
int anisotropy_limit();
void set_anisotropy(int factor);
// Only a complete race frame with no guest writeback can be drawn twice.
bool replayable(const gx::Batch &batch);
// Draw either one normal batch or an intermediate view followed by its
// unmodified endpoint. Both passes share the original texture lifetime.
bool submit(gx::Batch &batch, const uint8_t *mid_vertices=nullptr, bool endpoint=false,
            const NetTag *tags=nullptr);
// RGBA8, row zero at the bottom. The last presented image stays valid on
// ticks without a new GX batch, including while the settings menu is open.
unsigned texture();
bool wide_visible();
bool results_visible();
void shutdown();
}
