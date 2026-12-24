// SPDX-License-Identifier: GPL-3.0-or-later
#include "gl_batch.h"
#include "gl_particles.h"
#include "tev.h"
#include <cassert>
#include <cstdio>

using namespace gx;
Batch::~Batch()=default;

static PixelState sprite() {
    PixelState s{};
    s.num_texgens=1;
    s.tex_id[0]=8;
    s.bp[0]=1;
    s.bp[0x28]=0x3803c0;
    s.bp[0x40]=7;
    s.bp[0x41]=0xf4ad;
    s.bp[0x42]=0x1ff;
    s.bp[0x43]=0x41;
    s.bp[0xc0]=0x8428f;
    s.bp[0xc1]=0x8f0f0;
    s.bp[0xf3]=0x3f0000;
    s.bp[0xf6]=4;
    s.bp[0xf7]=14;
    return s;
}

static Batch pair() {
    Batch b;
    b.states={sprite(),sprite()};
    b.verts.resize(8);
    b.indices={0,1,2,2,1,3,4,5,6,6,5,7};
    b.packed.assign(8*packed_stride(1),0x5a);
    for (unsigned i=0;i<2;++i) {
        Cmd c{};
        c.type=CmdType::Draw;
        c.state=c.mtx=i;
        c.first=6*i;
        c.count=6;
        c.vfirst=4*i;
        c.vcount=4;
        b.cmds.push_back(c);
    }
    return b;
}

static void compare_shading() {
    uint32_t seed=1;
    auto rnd=[&] { return seed=seed*1664525+1013904223; };
    for (unsigned round=0;round<256;++round) {
        Batch b=pair();
        for (auto &s:b.states) {
            s.bp[0x41]=round&1 ? 0xf42d : 0xf4ad;
            s.bp[0xf3]=round&2 ? 0x640000u+(round&255) : 0x3f0000;
            for (unsigned i=0;i<4;++i)
                s.bp[0xe2+i]=s.tev_reg[1+i/2][i%2]=rnd()&0x7ff7ff;
        }
        auto original=b.states;
        assert(gl_render::prepare_particles(b)==1);
        size_t index=0;
        assert(gl_render::triangles(b,index).count==12 && index==1);
        assert(b.cmds[1].mtx==1 && b.cmds[1].first==6 && b.cmds[1].state==0);
        Tev after(b.states.front());
        assert(after.textures()==2 && after.rasters()==3);
        for (unsigned i=0;i<8;++i) {
            auto *packed=b.packed.data()+i*packed_stride(1);
            assert(!std::memcmp(b.verts[i].col,packed+12,8));
            for (unsigned j=0;j<packed_stride(1);++j)
                if (j<12 || j>=20) assert(packed[j]==0x5a);
            uint32_t colors[2];
            std::memcpy(colors,packed+12,8);
            Tev before(original[i/4]);
            for (unsigned t=0;t<32;++t) {
                uint32_t tex[16]{},a=0,z=0;
                tex[0]=tex[1]=t<2 ? (t ? 0xffffffffu : 0u) : rnd();
                bool visible=before.shade(0,0,tex,a);
                assert(after.shade(colors[0],colors[1],tex,z)==visible);
                if (visible) assert(a==z);
            }
        }
        const auto packed=b.packed;
        assert(!gl_render::prepare_particles(b) && packed==b.packed);
    }
}

static void signal_lamps() {
    for (uint32_t tint : {0xff064u,0xff0ffu,0xff000u}) {
        auto b=pair();
        auto &s=b.states[0];
        s.num_colors=1;
        s.bp[0]=0x4011;
        s.bp[0x28]=0x387040;
        s.bp[0x40]=0x17;
        s.bp[0x41]=0x3118;
        s.bp[0x88]=0x20fc3f;
        s.bp[0xc0]=0x08f829;
        s.bp[0xc1]=0x08f2f0;
        s.tev_reg[1][0]=tint;
        s.tev_reg[1][1]=0x5a046;
        b.cmds[1].state=0;
        for (auto &v:b.verts) std::memset(v.col,0x5a,sizeof v.col);
        Tev before(s);
        assert(gl_render::prepare_particles(b)==0);
        assert(s.bp[0xc0]==0x08f8a9);
        Tev after(s);
        for (unsigned i=0;i<8;++i) {
            uint32_t rgb;
            std::memcpy(&rgb,b.verts[i].col,4);
            assert(rgb==(0x5a465a00u | (tint&255)));
            assert(!std::memcmp(&rgb,b.packed.data()+packed_stride(1)*i+12,4));
            for (auto pixel:{0u,0x00555555u,0xff000000u,0x55aaaaaau,0xffffffffu}) {
                uint32_t texture[16]={pixel},a=0,z=0;
                assert(before.shade(0x5a5a5a5a,0,texture,a)==after.shade(rgb,0,texture,z));
                assert(a==z);
            }
        }
    }
}

int main() {
    compare_shading();
    signal_lamps();
    auto separate=[](auto change) {
        auto b=pair();
        change(b.states.back());
        assert(!gl_render::prepare_particles(b) && b.cmds[1].state==1);
    };
    separate([](auto &s){s.bp[0x41]=0xf42d;});
    separate([](auto &s){s.bp[0x20]+=1;});
    separate([](auto &s){s.bp[0xf3]=0x640000;});
    separate([](auto &s){s.tev_konst[1][0]++;});
    separate([](auto &s){s.tev_reg[3][1]++;});
    separate([](auto &s){s.tex_id[0]++;});
    separate([](auto &s){s.tex_is_efb[0]=1;});
    separate([](auto &s){s.proj[6]=1;});
    separate([](auto &s){s.bp[0xc1]^=1;});
    separate([](auto &s){s.bp[0xf6]^=1;});

    // Reject a malformed batch before modifying even the valid first draw.
    auto reject=[](auto change) {
        auto b=pair();
        change(b);
        const auto bytes=b.packed;
        const auto state=b.cmds[1].state;
        assert(gl_render::prepare_particles(b)==0 && bytes==b.packed);
        assert(b.states[0].bp[0]==1 && b.cmds[1].state==state);
    };
    reject([](auto &b){b.cmds[1].base_vertex=-1;});
    reject([](auto &b){b.cmds[1].vfirst=3;});
    reject([](auto &b){b.indices[6]=2;});
    reject([](auto &b){b.cmds[0].base_vertex=-1;});
    reject([](auto &b){b.packed.pop_back();});
    reject([](auto &b){b.cmds[1].state=99;});
    reject([](auto &b){b.states[1].bp[0]|=1u<<19;});
    reject([](auto &b){b.cmds[1].prim=1;});
    reject([](auto &b){b.states[1].num_texgens=0;});
    reject([](auto &b){b.states[1].num_texgens=2; b.cmds[1].base_vertex=-4;});
    puts("Particle colors, alpha tests, state boundaries and vertex ownership passed.");
}
