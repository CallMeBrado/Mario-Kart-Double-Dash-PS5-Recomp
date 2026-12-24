// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "gx/render.h"
#include "texpack.h"

namespace hd {
// A single reader owns this ZIP. Only publish fully decoded, immutable images.
bool read_image(TexPack *pack, const char *stem, gx::TexData &out, bool native_bc7);
}
