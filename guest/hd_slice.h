// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "gx/render.h"
#include <algorithm>
#include <cstddef>

namespace hd {
struct Slice {
    unsigned level,x,y,w,h; // Destination in texels, even for BC7.
    std::size_t offset,bytes; // Source byte range within this level.
};

// One cursor per immutable texture. A slice never crosses a mip boundary.
// Full rows are contiguous, as is a short run within a single row.
struct Cursor {
    bool done(const gx::TexData &t) const { return level>=t.levels.size(); }

    bool next(const gx::TexData &t,bool bc7,std::size_t budget,Slice &out) {
        const unsigned side=bc7 ? 4 : 1;
        const std::size_t unit=bc7 ? 16 : 4;
        if (done(t) || budget<unit || level>=32) return false;
        const unsigned w=std::max(1u,t.width>>level), h=std::max(1u,t.height>>level);
        const std::size_t cols=1+(w-1)/side, rows=1+(h-1)/side;
        if (t.levels[level].size()!=cols*rows*(unit/4)) return false;

        const std::size_t col=block%cols, row=block/cols, room=budget/unit;
        const std::size_t across=std::min(cols-col,room);
        const std::size_t down=across==cols ? std::min(rows-row,room/cols) : 1;
        const unsigned x=unsigned(col)*side, y=unsigned(row)*side;
        // BC7 edge blocks retain all 16 bytes, but the GL rectangle must
        // stop at the true mip dimensions, including the 2x2 and 1x1 tails.
        out={level,x,y,std::min(w-x,unsigned(across)*side),std::min(h-y,unsigned(down)*side),
             block*unit,across*down*unit};
        block+=across*down;
        if (block==cols*rows) {
            block=0;
            ++level;
        }
        return true;
    }
private:
    unsigned level=0;
    std::size_t block=0;
};
}
