// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "netplay.h"
#include "tuning_runtime.h"
#include "runtime.h"
#include <algorithm>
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
    const float fov=tuning::fov(LDF32(camera+0x148)),aspect=LDF32(camera+0x168);
    const float near_plane=LDF32(camera+0x150),far_plane=LDF32(camera+0x154);
    if (!(fov>1 && fov<179 && aspect>.5f && aspect<3 &&
          near_plane>0 && far_plane>near_plane)) return;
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
        if (!(sx>=0 && sx<1920 && sy>=0 && sy<1080)) continue;

        // Test the driver, not the floating label: a barrier can hide
        // the entire kart even when the label would be above its top.
        auto sample=[&](float y_offset) -> NetProbe {
            const float dy=y_offset-height;
            const float d=depth-dy*view[2][1];
            if (!(d>near_plane && d<far_plane)) return {};
            const float scale=540.f*cot/d;
            const float tx=960.f+720.f*cot*(p[0]+dy*view[0][1])/(aspect*d);
            const float ty=540.f-scale*(p[1]+dy*view[1][1]);
            if (!(tx>=0 && tx<1920 && ty>=0 && ty<1080)) return {};
            // Allow for the kart's own depth-writing surfaces in front
            // of its center. Apply the tolerance before projecting Z.
            const float front=std::max(near_plane+0.01f,d-155.f);
            const float limit=(far_plane/(far_plane-near_plane))*(1.f-near_plane/front);
            return {tx,ty,limit,std::clamp(scale*18.f,2.f,12.f)};
        };
        // Low barriers can cover the body while overhead beams hide
        // only the head. Either visible region should keep the label.
        out[i]={sx,sy,depth,sample(110.f),sample(180.f)};
    }
}

} // namespace tags
