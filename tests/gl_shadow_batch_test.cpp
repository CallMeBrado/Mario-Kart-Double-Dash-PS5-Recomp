// SPDX-License-Identifier: GPL-3.0-or-later
#include "gl_shadow_batch.h"
#include <cassert>
#include <limits>

using namespace gx;
Batch::~Batch()=default;

static void vertex(std::vector<uint8_t> &packed,unsigned i,float x,float y,float z=-1) {
    float pos[]={x,y,z};
    std::memcpy(packed.data()+i*kPackedHead,pos,sizeof pos);
}

static void pair(Batch &b,float x,float y) {
    for (int i=0;i<2;++i) {
        Cmd c{};
        c.type=CmdType::Draw;
        c.first=b.indices.size();
        c.count=c.vcount=3;
        c.vfirst=b.verts.size();
        c.state=b.states.size();
        auto &s=b.states.emplace_back();
        s.bp[0]=i ? 0x4010 : 0x8010;
        s.bp[0x40]=0xd;
        s.bp[0x41]=i ? 0x5135 : 0x5935;
        s.bp[0x43]=0x41;
        s.proj[0]=s.proj[2]=1;
        s.viewport[0]=s.viewport[3]=151.5f;
        s.viewport[1]=-111.5f;
        s.viewport[4]=111.5f;
        b.cmds.push_back(c);
        b.verts.resize(c.vfirst+3);
        b.packed.resize(b.verts.size()*kPackedHead);
        for (unsigned j=0;j<3;++j) {
            b.indices.push_back(c.vfirst+j);
            vertex(b.packed,c.vfirst+j,x+(j==1 ? .1f : 0),y+(j==2 ? .1f : 0));
        }
    }
}

int main() {
    gl_render::ShadowBatch plan;
    Batch b;
    pair(b,-.7f,0);
    pair(b,.3f,0);
    pair(b,.3f,.5f);
    const auto original=b.indices;
    auto fallback=[&](const uint8_t *mid=nullptr) {
        plan.prepare(b,mid,true);
        assert(plan.indices(b)==b.indices.data());
        Cmd c{};
        for (size_t i=0;i<b.cmds.size();++i) assert(!plan.draw(b,i,c));
    };
    auto mid=b.packed;
    plan.prepare(b,mid.data(),true);
    const uint32_t expected[]={0,1,2,6,7,8,12,13,14,3,4,5,9,10,11,15,16,17};
    assert(!std::memcmp(plan.indices(b),expected,sizeof expected));
    // Reuse the program for the endpoint without a second index upload.
    for (int pass=0;pass<2;++pass) {
        size_t i=0;
        Cmd c{};
        assert(plan.draw(b,i,c) && i==0 && c.state==0 && !c.first && c.count==9);
        ++i;
        assert(plan.draw(b,i,c) && i==5 && c.state==1 && c.first==9 && c.count==9);
    }
    assert(original==b.indices && mid==b.packed && b.cmds[1].first==3);
    plan.prepare(b,nullptr,false);
    assert(plan.indices(b)==b.indices.data());

    // The last subtract overlaps the first add only. It must remain a
    // separate pair even though the immediately previous pair is disjoint.
    vertex(mid,12,-.7f,0);
    plan.prepare(b,mid.data(),true);
    Cmd run{};
    size_t i=0;
    assert(plan.draw(b,i,run) && run.count==6);
    ++i;
    assert(plan.draw(b,i,run) && i==3 && run.count==6);
    ++i;
    assert(!plan.draw(b,i,run));

    b.cmds.resize(4);
    mid=b.packed;
    vertex(mid,6,-.65f,.02f);
    fallback(mid.data());
    b.packed.swap(mid);
    fallback(mid.data());
    b.packed.swap(mid);
    vertex(mid,6,.3f,0,0);
    fallback(mid.data());
    vertex(mid,6,std::numeric_limits<float>::quiet_NaN(),0);
    fallback(mid.data());
    vertex(mid,6,.3f,0,-std::numeric_limits<float>::infinity());
    fallback(mid.data());
    b.cmds[2].vcount=2;
    fallback();
    b.cmds[2].vcount=3;
    b.states[3].bp[0x40]|=16;
    fallback();
    b.states[3].bp[0x40]=0xd;
    b.states[2].viewport[3]=b.states[3].viewport[3]=456.5f;
    fallback();
    b.states[2].viewport[3]=b.states[3].viewport[3]=151.5f;
    b.cmds[2].base_vertex=-1;
    fallback();
    b.cmds[2].base_vertex=0;
    b.states[0].bp[0]|=1u<<19;
    fallback();
    b.states[0].bp[0]=0x8010;
    b.cmds.push_back(b.cmds[0]); // aliases the original indices
    fallback();
    b.cmds.pop_back();
    b.indices[2]=UINT32_MAX;
    fallback();
    b.indices[2]=2;
    b.packed.resize(kPackedHead*11);
    fallback();
}
