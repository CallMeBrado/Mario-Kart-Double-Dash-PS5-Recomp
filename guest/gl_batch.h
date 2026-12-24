// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "gx/render.h"
#include <cstring>
#include <cstddef>

namespace gl_render {
// The two sides of a shadow volume alternate front/back culling, adding
// and subtracting with factors ONE,ONE. Never reorder or combine them.
inline bool shadow_switch(const gx::PixelState &a,const gx::PixelState &b) {
    auto side=[](const gx::PixelState &s) {
        return (s.bp[0]==0x4010 || s.bp[0]==0x8010) &&
               (s.bp[0x41]==0x5935 || s.bp[0x41]==0x5135);
    };
    if (!side(a) || !side(b) || a.bp[0]==b.bp[0] || a.bp[0x41]==b.bp[0x41] || b.proj[6] ||
        b.bp[0x42] || b.bp[0x43]!=0x41) return false;
    constexpr auto tail=offsetof(gx::PixelState,bp)+0x42*sizeof(uint32_t);
    return !std::memcmp(a.bp+1,b.bp+1,0x40*sizeof(uint32_t)) &&
           !std::memcmp(reinterpret_cast<const unsigned char*>(&a)+tail,
                        reinterpret_cast<const unsigned char*>(&b)+tail,sizeof(a)-tail);
}
// Vertices already have their model transforms. Different matrix indices
// are therefore safe to combine, but changing the packed base vertex is not.
// Keep the command list intact for HUD placement and end-of-frame copies.
inline gx::Cmd triangles(const gx::Batch &batch,size_t &index) {
    gx::Cmd run=batch.cmds[index];
    if (run.prim || run.count%3 || batch.states[run.state].proj[6]) return run;
    while (index+1<batch.cmds.size()) {
        const auto &next=batch.cmds[index+1];
        if (next.type!=gx::CmdType::Draw || next.prim || next.state!=run.state ||
            next.base_vertex!=run.base_vertex || next.first!=run.first+run.count ||
            next.count%3) break;
        run.count+=next.count;
        ++index;
    }
    return run;
}
}
