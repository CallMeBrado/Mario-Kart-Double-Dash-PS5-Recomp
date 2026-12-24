// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "gx/render.h"
#include "texpack.h"

namespace hd {
void start(bool native_bc7,bool stream=false);
size_t apply(gx::Batch &batch,bool racing=false);
// The GL cache is indexed by the pack entry, independently of the
// short-lived GX texture IDs. Only the background worker reads file data.
const TexPack *archive();
unsigned take_key(uint32_t id);
bool request(unsigned key);
std::shared_ptr<gx::TexData> receive();
void stop();
// Only the OpenGL upload queue carries BC7. One 16-byte block per 4x4
// tile cannot be mistaken for RGBA8 on a base level at least 4x4.
inline bool compressed(const gx::TexData &t) {
    return t.width>=4 && t.height>=4 && !t.levels.empty() &&
           t.levels[0].size()==size_t((t.width+3)/4)*((t.height+3)/4)*4;
}
}
