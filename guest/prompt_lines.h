// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "prompts.h"
#include "tuning.h"
#include "gx/render.h"
#include <cmath>
#include <cstring>

namespace prompts {
class Guides {
    uint32_t pad=0, line=0;

    static bool quad(const gx::Batch &b,const gx::Cmd &c,uint32_t id) {
        if (c.type!=gx::CmdType::Draw || c.prim || c.count!=6 || c.vcount!=4 ||
            c.state>=b.states.size() || size_t(c.vfirst)+4>b.verts.size() ||
            size_t(c.first)+6>b.indices.size()) return false;
        const auto &s=b.states[c.state];
        const int64_t base=int64_t(c.vfirst)+c.base_vertex;
        return s.proj[6] && s.tex_id[s.bp[0x28]&7]==id &&
               (b.packed.empty() || (base>=0 &&
                (base+4)*gx::packed_stride(gx::draw_ntex(s))<=int64_t(b.packed.size())));
    }

    static void route(gx::Batch &b,const gx::Cmd *cmd,bool coop,uint64_t map) {
        // Work in the diagram's original coordinate system. The pad quad
        // provides both axes, including the pause menu's animated transform.
        const auto *v=b.verts.data()+cmd->vfirst;
        auto segment=[&](float x,float y,float u,float w) {
            const auto &c=*++cmd;
            const unsigned stride=gx::packed_stride(gx::draw_ntex(b.states[c.state]));
            const float dx=u-x,dy=w-y,r=1.f/std::sqrt(std::max(1.f,dx*dx+dy*dy));
            for (int i=0;i<4;++i) {
                // Only the top half of the 8x8 strip is opaque. Overlap
                // adjacent ends by one pixel to keep the elbows closed.
                const bool end=i==1 || i==2;
                const float along=end ? r : -r, across=i<2 ? -r : 3*r;
                const float a=((end?u:x)+along*dx-across*dy-218.5f)/167;
                const float d=((end?w:y)+along*dy+across*dx-121)/122;
                auto *p=b.verts[c.vfirst+i].pos;
                for (int k=0;k<2;++k) p[k]=v[0].pos[k]+a*(v[1].pos[k]-v[0].pos[k])
                                                       +d*(v[3].pos[k]-v[0].pos[k]);
                if (!b.packed.empty()) {
                    const size_t base=int64_t(c.vfirst)+c.base_vertex+i;
                    std::memcpy(b.packed.data()+base*stride,p,2*sizeof(float));
                }
            }
        };
        // Centers in the existing 167 x 122 DualSense pane. Keep the
        // animated panel endpoints and split long leaders into elbows.
        struct Pin { float x,y; };
        constexpr Pin pins[]={{},{275,184},{327,184},{342,140},
            {251,151},{260,161},{251,171},{242,161},{251,128},{347,128},
            {247,134},{356,133},{350,148},{362,161},{350,174},{338,161}};
        auto pin=[&](int action) { return pins[bound_key(map,action)]; };
        auto left=pin(5),right=pin(6),swap=pin(4),item=pin(3),other=pin(2);
        auto brake=pin(1),gas=pin(0),stick=pins[map&(1ull<<62) ? 2 : 1];
        if (coop) segment(201,128,left.x,left.y);
        else {
            segment(201,114,left.x-14,114);
            segment(left.x-14,114,left.x,left.y);
        }
        const int top=coop ? 121 : 104;
        segment(201,top,right.x-25,top);
        segment(right.x-25,top,right.x,right.y);
        segment(201,coop?205:199,stick.x,stick.y);
        segment(swap.x,swap.y,swap.x+10,swap.y);
        segment(swap.x+10,swap.y,376,125);
        segment(376,125,coop?376:407,coop?110:72);
        segment(item.x,item.y,375,141);
        segment(375,141,406,126);
        segment(other.x,other.y,375,150);
        segment(375,150,406,137);
        segment(brake.x,brake.y,brake.x-8,brake.y+7);
        segment(brake.x-8,brake.y+7,342,199);
        segment(342,199,342,coop?274:260);
        segment(gas.x,gas.y,coop?407:415,coop?208:235);
    }

public:
    bool apply(gx::Batch &b,uint64_t map) {
        bool shown=false;
        for (const auto &t:b.new_textures) {
            if (pad==t->id) pad=0;
            if (line==t->id) line=0;
            if (is_diagram(*t)) pad=t->id;
            if (t->width==8 && t->height==8 && t->hash==0x7f4deb11bc1383ceULL) line=t->id;
        }
        // The same strip draws panel dividers later. Only change the
        // complete run immediately after the pause guide's controller.
        if (pad && line) for (size_t i=0;i<b.cmds.size();++i) {
            if (!quad(b,b.cmds[i],pad)) continue;
            size_t next=i+1;
            while (next<b.cmds.size() && quad(b,b.cmds[next],line)) ++next;
            const size_t n=next-i-1;
            if (n==15 || n==16) {
                route(b,&b.cmds[i],n==15,map);
                shown=true;
            }
        }
        for (auto id:b.dead_textures) {
            if (id==pad) pad=0;
            if (id==line) line=0;
        }
        return shown;
    }
};
}
