// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "gx/render.h"

namespace gl_render {
// The platform owns the current GL context and loads GLAD before this call.
bool configure(int height, bool widescreen, const char *cache_path);
bool submit(gx::Batch &batch);
// RGBA8, row zero at the bottom. The last presented image stays valid on
// ticks without a new GX batch, including while the settings menu is open.
unsigned texture();
bool wide_visible();
bool results_visible();
void shutdown();
}
