// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "gx/render.h"
#include <algorithm>
#include <cstddef>
#include <cstring>

namespace gl_render {
namespace particles {
// The starting lamps combine intensity, highlights and a constant tint.
// Keep RGB live in the vertex input to avoid holes on the PS5 driver.
inline bool signal(const gx::PixelState &s) {
    const auto *bp=s.bp;
    return bp[0]==0x4011 && !s.proj[6] && s.num_texgens==1 && s.num_colors==1 &&
           s.tex_id[0] && !s.tex_is_efb[0] && bp[0x88]==0x20fc3f &&
           (bp[0x28]&0xfff)==0x40 && bp[0x40]==0x17 && bp[0x41]==0x3118 &&
           bp[0xc0]==0x08f829 && bp[0xc1]==0x08f2f0 &&
           (bp[0xf6]&15)==4 && (bp[0xf7]&15)==14;
}

// The race particle material mixes C1 and C0 using texture RGB and
// multiplies the texture alpha by C0.a. Neither vertex color is read.
inline bool particle(const gx::PixelState &s) {
    const auto *bp=s.bp;
    return !s.proj[6] && s.num_texgens==1 && !s.num_colors && s.tex_id[0] && !s.tex_is_efb[0] &&
           bp[0]==1 && bp[0x40]==7 && (bp[0x41]==0xf4ad || bp[0x41]==0xf42d) &&
           (bp[0x28]&0xfff)==0x3c0 && !(bp[0xf5]&12) && !bp[0x10] &&
           bp[0xc0]==0x8428f && bp[0xc1]==0x8f0f0 &&
           (bp[0xf6]&15)==4 && (bp[0xf7]&15)==14;
}

inline bool same(const gx::PixelState &a,const gx::PixelState &b) {
    // Ignore only the two transferred registers and their BP mirrors.
    // The alpha test, konst values, projection, scissor and all texture
    // bindings must still match.
    constexpr auto tail=offsetof(gx::PixelState,tev_reg)+3*sizeof(a.tev_reg[0]);
    return !std::memcmp(a.bp,b.bp,0xe2*sizeof(uint32_t)) &&
           !std::memcmp(a.bp+0xe6,b.bp+0xe6,(256-0xe6)*sizeof(uint32_t)) &&
           !std::memcmp(a.tev_reg,b.tev_reg,sizeof(a.tev_reg[0])) &&
           !std::memcmp(reinterpret_cast<const unsigned char*>(&a)+tail,
                        reinterpret_cast<const unsigned char*>(&b)+tail,sizeof(a)-tail);
}

// XF assigns disjoint vertex spans in draw order. Packed storage has a
// separate region per texgen count. Check ownership before modifying any
// colors, including commands with a different stride that could alias them.
inline bool owns_vertices(const gx::Batch &b) {
    size_t end=0, packed_end=0, lower=0, upper=b.packed.size(), first=upper;
    for (const auto &c:b.cmds) {
        if (c.type!=gx::CmdType::Draw) continue;
        if (c.state>=b.states.size() || !c.count || !c.vcount || c.vfirst<end ||
            size_t(c.first)+c.count>b.indices.size()) return false;
        end=size_t(c.vfirst)+c.vcount;
        if (end>b.verts.size()) return false;
        const auto &s=b.states[c.state];
        unsigned n=gx::draw_ntex(s);
        size_t stride=gx::packed_stride(n);
        int64_t base=int64_t(c.vfirst)+c.base_vertex;
        if (base<0 || size_t(base+c.vcount)>b.packed.size()/stride) return false;
        size_t start=size_t(base)*stride, limit=start+c.vcount*stride;
        if (!n) lower=std::max(lower,limit);
        else if (n>1) upper=std::min(upper,start);
        else {
            if (start<packed_end || ((particle(s) || signal(s)) && (c.prim || c.count%3))) return false;
            first=std::min(first,start);
            packed_end=limit;
        }
        // Unsigned subtraction rejects both lower and upper bound violations.
        uint32_t largest=0;
        for (unsigned i=0;i<c.count;++i)
            largest=std::max(largest,b.indices[size_t(c.first)+i]-c.vfirst);
        if (largest>=c.vcount) return false;
    }
    return lower<=first && packed_end<=upper;
}

inline void paint(gx::Batch &b,const gx::Cmd &c,const gx::PixelState &s,bool lamp=false) {
    // TEV masks its lerp operands to eight bits, even for signed registers.
    uint8_t colors[2][4];
    for (unsigned k=0;k<2;++k) {
        const auto *r=s.tev_reg[k+1];
        colors[k][0]=uint8_t(r[0]);
        colors[k][1]=uint8_t(r[1]>>12);
        colors[k][2]=uint8_t(r[1]);
        colors[k][3]=uint8_t(r[0]>>12);
    }
    const size_t stride=gx::packed_stride(1);
    auto *p=b.packed.data()+size_t(int64_t(c.vfirst)+c.base_vertex)*stride;
    // Only RGB is unused on a lamp. Preserve its original vertex alpha.
    const size_t bytes=lamp ? 3 : sizeof colors;
    for (unsigned i=0;i<c.vcount;++i,p+=stride) {
        std::memcpy(p+offsetof(gx::GpuVertex,col),colors,bytes);
        std::memcpy(b.verts[c.vfirst+i].col,colors,bytes);
    }
}

inline void rewrite(gx::PixelState &s) {
    // Use the standard TEV shader generator, retaining integer rounding.
    // Stage 0 copies raster 1 to PREV. Stage 1 lerps PREV and raster 0
    // with texture 0 and computes the original alpha with raster 0.a.
    s.num_colors=2;
    s.bp[0]=0x421;
    s.bp[0x28]=0x40080;
    s.bp[0x11]=0;
    s.bp[0xc0]=0x8fffa; s.bp[0xc1]=0x8ffd0;
    s.bp[0xc2]=0x80a8f; s.bp[0xc3]=0x8f2f0;
}
}

// Run once on the GL receiver before interpolation can copy the packed
// vertices. Preserve every command, index, model matrix and blend order.
// The GL triangle joiner will submit contiguous commands sharing a state.
inline unsigned prepare_particles(gx::Batch &b) {
    bool any=false;
    for (const auto &s:b.states) {
        if (s.bp[0]&0x80000) return 0; // preserve every Z-freeze plane
        if (particles::particle(s) || particles::signal(s)) any=true;
    }
    if (!any || !particles::owns_vertices(b)) return 0;
    unsigned joined=0;
    const gx::Cmd *prev=nullptr;
    for (auto &c:b.cmds) {
        if (c.type==gx::CmdType::Draw && particles::signal(b.states[c.state])) {
            particles::paint(b,c,b.states[c.state],true);
            prev=nullptr;
            continue;
        }
        if (c.type!=gx::CmdType::Draw || !particles::particle(b.states[c.state])) {
            prev=nullptr;
            continue;
        }
        const auto &s=b.states[c.state];
        particles::paint(b,c,s);
        if (prev && prev->base_vertex==c.base_vertex && prev->first+prev->count==c.first &&
            c.state!=prev->state && particles::same(b.states[prev->state],s)) {
            c.state=prev->state;
            ++joined;
        }
        prev=&c;
    }
    // A state can be referenced by several draws. Read all its original
    // colors before changing either stage.
    for (auto &s:b.states) {
        if (particles::particle(s)) particles::rewrite(s);
        else if (particles::signal(s)) s.bp[0xc0]=0x08f8a9; // C0.rgb -> raster 0.rgb
    }
    return joined;
}
}
