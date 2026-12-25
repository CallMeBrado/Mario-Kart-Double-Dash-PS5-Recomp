// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "netplay.h"
#include "runtime.h"
#include <cmath>

namespace tags {

// GM4E01 only. Read on the game thread while RaceDirector is running.
// Keep the caller's zero depth for seats that should have no label.
inline void project(CPU *,unsigned director,unsigned seat,unsigned count,unsigned mode,NetTag *out) {
    const auto valid=[](unsigned p) {
        return !(p&3) && p>=0x80000000u && p<=0x80000000u+RAM_SIZE-0x1000;
    };
    if (count>8 || seat>=count || !valid(director) || !mem_r32(director+0x30)) return;
    const unsigned mgr=mem_r32(0x803cb7e8),ctrl=mem_r32(0x803cc588);
    if (!valid(mgr) || !valid(ctrl)) return;
    const unsigned camera=mem_r32(ctrl+0x200),drawer=mem_r32(mgr+0x1c);
    if (!valid(camera) || !valid(drawer)) return;
    const unsigned karts=mem_r32(drawer+0x44);
    if (!valid(karts) || mem_r32(camera)!=mem_r32(ctrl+0xa0+4*seat)) return;

    // KartCam uses a GX 3x4 view matrix. KartMtxPerspective uses the
    // live vertical FOV in degrees and the native viewport aspect.
    const float fov=LDF32(camera+0x148),aspect=LDF32(camera+0x168);
    if (!(fov>1 && fov<179 && aspect>.5f && aspect<3)) return;
    const float cot=1.f/std::tan(fov*(3.14159265f/360.f));
    float view[3][4];
    for (unsigned r=0;r<3;r++) for (unsigned j=0;j<4;j++)
        view[r][j]=LDF32(camera+0x80+16*r+4*j);
    for (unsigned i=0;i<count;i++) {
        // KartDrawer::drawKart tests bit 0 for our single viewport.
        if (i==seat || (mem_r16(karts+0x178*i+0x18)&1)) continue;
        const unsigned body=mem_r32(ctrl+0xa0+4*i);
        if (!valid(body)) continue;
        // Translation column of KartBody's world matrix. Offset along
        // world up so spins and flips never rotate the tag under a kart.
        const float x=LDF32(body+0x11c),y=LDF32(body+0x12c),z=LDF32(body+0x13c);
        // Leave room for balloons and items raised by the rear driver.
        const float height=mode==3 ? 230.f : mode==4 ? 320.f : 300.f;
        float p[3];
        for (unsigned r=0;r<3;r++)
            p[r]=view[r][0]*x+view[r][1]*(y+height)+view[r][2]*z+view[r][3];
        const float depth=-p[2];
        if (!(depth>10.f && depth<=6000.f)) continue;
        // Widescreen admits extra geometry on both sides, preserving
        // the focal length of the centered 1440x1080 play area.
        const float sx=960.f+720.f*cot*p[0]/(aspect*depth);
        const float sy=540.f-540.f*cot*p[1]/depth;
        if (sx>=0 && sx<1920 && sy>=0 && sy<1080) out[i]={sx,sy,depth};
    }
}

} // namespace tags
