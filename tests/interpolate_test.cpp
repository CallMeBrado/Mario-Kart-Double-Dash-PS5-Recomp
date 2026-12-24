// SPDX-License-Identifier: GPL-3.0-or-later
// Standalone host test with synthetic GX draws, no game or GPU required.
#include "interpolate.h"
#include "gx/render.h"
#include <algorithm>
#include <cassert>
#include <cstring>
#include <limits>

using namespace gx;
gx::Batch::~Batch()=default;
static const unsigned stride=packed_stride(1);

static void mesh(Batch &b,unsigned tex,float x,unsigned count=3) {
    Cmd c{};
    c.type=CmdType::Draw;
    c.state=b.states.size();
    c.vfirst=b.verts.size();
    c.first=b.indices.size();
    c.vcount=c.count=count;
    PixelState s{};
    s.num_texgens=1;
    s.tex_id[0]=tex;
    s.proj[0]=s.proj[2]=1;
    s.proj[5]=-10;
    s.viewport[0]=304;
    s.viewport[1]=-224;
    b.cmds.push_back(c);
    b.states.push_back(s);
    b.verts.resize(c.vfirst+count);
    b.packed.resize(b.verts.size()*stride);
    for (unsigned i=0;i<count;++i) {
        auto &v=b.verts[c.vfirst+i];
        v.pos[0]=x+(i%3==1);
        v.pos[1]=float(i%3==2);
        v.pos[2]=-500;
        v.src_idx=i;
        v.src_draw=c.state;
        memset(v.col,int(c.state),sizeof v.col);
        memset(v.tex,0,sizeof v.tex);
        v.tex[0][0]=float(c.state);
        b.indices.push_back(c.vfirst+i);
        memcpy(b.packed.data()+(c.vfirst+i)*stride,&v,stride);
    }
}

static void reverse_packing(Batch &b) {
    std::swap_ranges(b.packed.begin(),b.packed.begin()+3*stride,b.packed.begin()+3*stride);
    b.cmds[0].base_vertex=3;
    b.cmds[1].base_vertex=-3;
}

static void reordered() {
    Batch prev,curr,expected;
    mesh(prev,1,100); mesh(prev,1,-100); mesh(prev,2,10);
    mesh(curr,1,-98); mesh(curr,3,0); mesh(curr,1,104); mesh(curr,2,14);
    mesh(expected,1,-99); mesh(expected,3,0); mesh(expected,1,102); mesh(expected,2,12);
    reverse_packing(curr);
    reverse_packing(expected);
    const auto a=prev.packed,b=curr.packed;
    interp::Midpoint m;
    assert(interp::prepare(prev,curr,m));
    assert(m.total==12 && m.matched==9 && m.moved==9);
    assert(m.packed==expected.packed); // includes current colours, UVs and new mesh
    assert(prev.packed==a && curr.packed==b);
    assert(prev.verts[0].pos[0]==100 && curr.verts[0].pos[0]==-98);
    assert(!interp::prepare(curr,curr,m)); // no movement, no stale midpoint
    assert(!m.moved && m.packed.empty());
}

static void exclusions() {
    Batch prev,curr,expected;
    for (auto *b:{&prev,&curr,&expected}) {
        mesh(*b,1,b==&prev ? 0 : b==&curr ? 4 : 2);
        for (unsigned i=1;i<6;++i) mesh(*b,i+1,b==&prev ? 0 : 4);
        b->states[1].proj[6]=1; // orthographic
        b->states[2].view_space=1;
        b->states[3].bp[0]=0x80000;
        b->verts[b->cmds[4].vfirst].src_idx=UINT32_MAX;
        b->cmds[5].prim=1;
    }
    interp::Midpoint m;
    assert(interp::prepare(prev,curr,m));
    assert(m.total==3 && m.moved==3 && m.packed==expected.packed);
}

static void cuts_and_bad_data() {
    Batch prev,curr;
    mesh(prev,1,0);
    mesh(curr,1,2);
    interp::Midpoint m;
    auto reject=[&] { assert(!interp::prepare(prev,curr,m) && m.packed.empty()); };
    prev.states[0].proj[0]=1.03125f;
    assert(interp::prepare(prev,curr,m));
    float x;
    memcpy(&x,m.packed.data()+stride,sizeof x);
    assert(x==2.015625f); // halfway through a small zoom
    prev.states[0].proj[0]=2; reject();
    prev.states[0].proj[0]=1;
    curr.states[0].viewport[3]=304; reject();
    curr.states[0].viewport[3]=0;
    curr.indices[1]=2; reject();
    curr.indices[1]=1;
    curr.verts[1].src_idx=3; reject();
    curr.verts[1].src_idx=1;
    curr.verts[1].pos[0]=std::numeric_limits<float>::infinity(); reject();
    curr.verts[1].pos[0]=std::numeric_limits<float>::quiet_NaN(); reject();
    curr.verts[1].pos[0]=10000; reject();
    curr.verts[1].pos[0]=3;
    curr.cmds[0].base_vertex=-1; reject();
    curr.cmds[0].base_vertex=1; reject();
    curr.cmds[0].base_vertex=0;
    curr.cmds[0].vfirst=UINT32_MAX; reject();
    curr.cmds[0].vfirst=0;
    curr.cmds[0].state=1; reject();
    curr.cmds[0].state=0;
    assert(interp::prepare(prev,curr,m));
    mesh(prev,2,0); mesh(curr,2,5000);
    reject(); // one overlapping object across a cut
    mesh(prev,3,0); mesh(curr,3,2);
    prev.verts[4].pos[0]=std::numeric_limits<float>::quiet_NaN();
    assert(interp::prepare(prev,curr,m) && m.matched==6);
    assert(!memcmp(m.packed.data()+3*stride,curr.packed.data()+3*stride,3*stride));
}

static void instances() {
    Batch prev,curr,expected;
    for (auto *b:{&prev,&curr,&expected}) {
        float x=b==&prev ? 0 : b==&curr ? 9 : 4.5f;
        b->mtxs={1,0,0,x, 0,1,0,0, 0,0,1,0};
        mesh(*b,1,x,1026);
        // The camera moves farther than the gap between two copies.
        mesh(*b,2,x);
        mesh(*b,2,x+8);
    }
    interp::Midpoint m;
    assert(interp::prepare(prev,curr,m) && m.packed==expected.packed);
    Batch a,b;
    mesh(a,1,0); mesh(a,1,8);
    mesh(b,1,4); mesh(b,1,4);
    assert(!interp::prepare(a,b,m)); // equally plausible previous instances
}

static void half_turn() {
    Batch prev,curr,expected;
    mesh(prev,1,0);
    mesh(curr,1,4);
    mesh(expected,1,2);
    prev.mtxs={-1,0,0,0, 0,-1,0,0, 0,0,1,-500};
    curr.mtxs={ 1,0,0,4, 0, 1,0,0, 0,0,1,-500};
    prev.verts[1].pos[0]=prev.verts[2].pos[1]=-1;
    for (unsigned i=1;i<3;++i) memcpy(prev.packed.data()+i*stride,prev.verts[i].pos,12);
    interp::Midpoint m;
    // All three vertices collapse to (2,0,-500) under a naive average.
    assert(interp::prepare(prev,curr,m) && m.packed==expected.packed);
}

static void four_views() {
    Batch prev,curr,expected;
    for (unsigned camera=0;camera<4;++camera) for (int i=0;i<24;++i) {
        mesh(prev,1,i*10);
        mesh(curr,1,i*10+2);
        mesh(expected,1,i*10+1);
        for(auto b:{&prev,&curr,&expected}) {
            auto &s=b->states.back();
            s.viewport[0]=151.5f;
            s.viewport[1]=-111.5f;
            s.viewport[3]=493.5f+(camera%2)*305;
            s.viewport[4]=453.5f+(camera/2)*225;
        }
    }
    interp::Midpoint m;
    assert(interp::prepare(prev,curr,m) && m.matched==curr.verts.size());
    assert(m.packed==expected.packed);
}

int main() {
    reordered();
    exclusions();
    cuts_and_bad_data();
    instances();
    half_turn();
    four_views();
}
