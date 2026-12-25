// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "netplay.h"

namespace tags {
// The renderer can be pillarboxed, widescreen, or padded to an AVX group.
// Both paths use normalized bottom-up coordinates in the actual GX buffer.
inline bool probe(const NetProbe &t,int width,int standard_width,float (&out)[4]) {
    const float scale=float(standard_width)/(1440.f*width);
    const float u=.5f+(t.x-960.f)*scale,v=1.f-t.y/1080.f;
    if (!(t.limit>0 && t.limit<=1 && t.radius>=0 && t.radius<=12 &&
          u>=0 && u<1 && v>0 && v<=1)) return false;
    out[0]=u;
    out[1]=v;
    out[2]=t.limit;
    out[3]=t.radius*scale;
    return true;
}
}
