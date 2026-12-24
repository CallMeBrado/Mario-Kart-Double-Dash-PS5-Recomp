// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "gx/render.h"

namespace gl_render {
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
