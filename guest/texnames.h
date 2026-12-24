// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

namespace gx { struct TexData; struct TexParams; }
namespace hd {
// Dolphin's tex1 name without a directory, extension or per-level suffix.
bool texture_name(char (&stem)[64], const gx::TexParams &p,
                  const uint8_t *base, uint32_t bytes,
                  const uint8_t *palette, uint32_t entries);
bool enabled();
void replace(gx::TexData &texture, const char *stem);
}
