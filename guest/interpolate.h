// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <vector>

namespace gx { struct Batch; }

namespace interp {
struct Midpoint {
    std::vector<uint8_t> packed;
    unsigned matched=0, moved=0, total=0; // vertex counts

private:
    // Retain the previous-draw lookup between frames on the feed worker.
    std::vector<unsigned> heads, links;
    friend bool prepare(const gx::Batch &,const gx::Batch &,Midpoint &);
};

// On success, draw curr with this replacement vertex buffer. Neither GX
// batch changes, and the game still advances exactly once per real frame.
bool prepare(const gx::Batch &prev,const gx::Batch &curr,Midpoint &dst);
}
