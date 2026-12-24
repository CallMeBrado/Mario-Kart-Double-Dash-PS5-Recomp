// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "gx/render.h"
#include <cmath>
#include <cstring>

namespace gl_render {
// Only centered, full-screen race cameras. A run can include several GX
// draws, so its first vertex span alone cannot prove it is off screen.
// Inspect the same indexed positions GL will actually draw on this refresh.
inline bool outside(const gx::Batch &b,const gx::Cmd &run,const uint8_t *mid) {
    if (run.type!=gx::CmdType::Draw || run.prim || !run.count || run.count%3 ||
        run.state>=b.states.size() || size_t(run.first)+run.count>b.indices.size()) return false;
    const auto &s=b.states[run.state];
    const auto *p=s.proj, *v=s.viewport;
    const auto off=s.bp[0x59];
    if (p[6] || p[1] || p[3] || (s.bp[0]&0x80000) ||
        v[0]!=304 || v[1]!=-224 || v[3]!=304+2*(off&1023) ||
        v[4]!=224+2*((off>>10)&1023)) return false;

    const auto *data=mid ? mid : b.packed.data();
    const size_t stride=gx::packed_stride(gx::draw_ntex(s));
    const size_t limit=b.packed.size()/stride;
    unsigned common=31;
    for (unsigned i=0;i<run.count;++i) {
        const auto index=b.indices[size_t(run.first)+i];
        const auto packed=size_t(int64_t(index)+run.base_vertex);
        if (packed>=limit || index>=b.verts.size()) return false;
        float a[3];
        std::memcpy(a,data+packed*stride,sizeof(a));
        const float x=p[0]*a[0], y=p[2]*a[1], w=-a[2];
        if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(w)) return false;
        // Widescreen spans at most 4/3 of the original camera width.
        // Pad both planes for floating-point error. Using |w| enlarges
        // the volume behind the eye even for triangles crossing w=0.
        const float right=1.34f*std::fabs(w)+.001f;
        const float top=1.0001f*std::fabs(w)+.001f;
        common&=unsigned(x>right) | ((x<-right)<<1) | ((y>top)<<2) |
                ((y<-top)<<3) | ((w<-.001f)<<4);
        if (!common) return false;
    }
    return true;
}
}
