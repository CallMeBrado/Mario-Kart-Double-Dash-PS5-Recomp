// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "gx/render.h"
#include <cstddef>

namespace gl_hd {
struct Stats {
    unsigned completed=0, preloaded=0, reused=0, binds=0, failed=0;
    std::size_t resident=0;
};
// Pass a batch only for a new GX frame. Intermediate refreshes may upload
// more slices, but never switch which image a pair of draws samples.
void start();
std::size_t pump(gx::Batch *batch,bool racing);
Stats stats();
void stop();
}

namespace gx {
// The pack cache owns the GL object. A GX entry borrows it until eviction.
void bind_hd(uint32_t id,uint64_t hash,unsigned name,unsigned w,unsigned h,unsigned levels);
}
