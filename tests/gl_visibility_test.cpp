// SPDX-License-Identifier: GPL-3.0-or-later
#include "gl_visibility.h"
#include "gl_batch.h"
#include <cassert>
#include <limits>

using namespace gx;
Batch::~Batch()=default;
static const size_t stride=packed_stride(2);
static void vertex(std::vector<uint8_t> &bytes,unsigned i,float x,float y,float z=-1) {
    const float a[]={x,y,z};
    std::memcpy(bytes.data()+stride*i,a,sizeof(a));
}

int main() {
    Batch b;
    auto &s=b.states.emplace_back();
    s.num_texgens=2;
    s.proj[0]=s.proj[2]=1;
    s.viewport[0]=304;
    s.viewport[1]=-224;
    s.bp[0x59]=171|(171<<10);
    s.viewport[3]=646;
    s.viewport[4]=566;
    b.packed.resize(stride*6);
    b.verts.resize(8);
    b.indices={2,3,4,5,7,6};
    Cmd c{};
    c.base_vertex=-2;
    c.count=c.vcount=3;
    c.vfirst=2;
    auto outside=[&]{return gl_render::outside(b,c,nullptr);};
    for (int sign:{-1,1}) {
        for (int i=0;i<3;++i) vertex(b.packed,i,0,2*sign);
        assert(outside());
        vertex(b.packed,0,0,sign);
        assert(!outside());
        for (int i=0;i<3;++i) vertex(b.packed,i,2*sign,0);
        assert(outside());
        vertex(b.packed,0,sign*4.f/3,0);
        assert(!outside());
    }
    vertex(b.packed,0,-2,0);
    assert(!outside()); // Individual vertices outside opposite edges.
    vertex(b.packed,0,2,0);
    auto mid=b.packed;
    vertex(mid,1,0,0);
    assert(outside() && !gl_render::outside(b,c,mid.data()));
    b.cmds={c,c};
    b.cmds[1].first=3;
    b.cmds[1].vfirst=5;
    size_t i=0;
    auto run=gl_render::triangles(b,i);
    assert(i==1 && !gl_render::outside(b,run,nullptr));
    for (int j=3;j<6;++j) vertex(b.packed,j,2,0);
    assert(gl_render::outside(b,run,nullptr));
    s.proj[6]=1;
    assert(!outside());
    s.proj[6]=0;
    s.viewport[0]=152;
    assert(!outside());
    s.viewport[0]=304;
    s.viewport[3]+=1;
    assert(!outside());
    s.viewport[3]-=1;
    for (int dx:{0,305}) for (int dy:{0,225}) {
        s.viewport[0]=151.5f; s.viewport[1]=-111.5f;
        s.viewport[3]=342+dx+151.5f; s.viewport[4]=342+dy+111.5f;
        s.bp[0x20]=((342+dx)<<12)|(342+dy);
        s.bp[0x21]=((342+dx+302)<<12)|(342+dy+222);
        assert(outside() && !gl_render::outside(b,c,mid.data()));
        vertex(b.packed,1,1.34f,0);
        assert(!outside());
        vertex(b.packed,1,2,0);
        s.bp[0x21]+=1u<<12;
        assert(!outside());
    }
    s.viewport[0]=304; s.viewport[1]=-224;
    s.viewport[3]=646; s.viewport[4]=566;
    vertex(b.packed,2,2,std::numeric_limits<float>::quiet_NaN());
    assert(!outside());
    for (int j=0;j<3;++j) vertex(b.packed,j,0,0,1);
    assert(outside());
    c.base_vertex=-3;
    assert(!outside());
    c.base_vertex=99;
    assert(!outside());

    // Results draw two columns with the same rank textures. Keep the
    // visible ranks and any sliding across an edge, including at 120 Hz.
    s.proj[6]=1;
    s.proj[0]=2.f/608;
    s.proj[1]=-1;
    s.bp[0x40]=6;
    s.bp[0x41]=0xf4ad;
    s.bp[0x28]=0x3c0;
    s.bp[0x88]=0x21fc7f;
    c.count=6;
    c.vcount=4;
    c.base_vertex=-2;
    b.indices={2,3,4,4,3,5};
    auto rank=[&](float left) {
        for (int i=0;i<4;++i) {
            auto &v=b.verts[2+i];
            v.pos[0]=left+42*(i&1);
            v.pos[1]=82+42*(i>>1);
            vertex(b.packed,i,v.pos[0],v.pos[1]);
        }
        mid=b.packed;
        assert(outside()==gl_render::outside(b,c,mid.data()));
        return outside();
    };
    assert(rank(-138) && rank(650));
    assert(!rank(35) && !rank(-41) && !rank(607));
    s.viewport[0]=151.5f;
    assert(!rank(-138));
    s.viewport[0]=304;
    s.bp[0x88]=31|(31<<10);
    assert(!rank(-138));
    s.bp[0x88]=0x21fc7f;
    s.bp[0x41]=0x4a9;
    assert(!rank(-138));
    s.bp[0x88]=559|(63<<10);
    auto headline=[&](float x) {
        for (int i=0;i<4;++i) b.verts[2+i].pos[0]=x+560*(i&1);
        return outside();
    };
    assert(headline(-623) && headline(671));
    assert(!headline(25) && !headline(-552) && !headline(600));
    // Full-screen battle title sprites, including the digits at the left
    // and the arena title leaving the scene at the right.
    s.bp[0]=0x11;
    s.bp[0x41]=0x34b9;
    s.bp[0x88]=0x207c1f;
    auto intro=[&](float x,float width) {
        for (int i=0;i<4;++i) b.verts[2+i].pos[0]=x+width*(i&1);
        return outside();
    };
    assert(intro(-111,32) && intro(-63,32) && !intro(88,32));
    s.bp[0x88]=0x519ccf;
    assert(intro(687,205) && !intro(550,205));
    s.bp[0x88]=0x20bc57;
    assert(!intro(687,49)); // the separately anchored player badge
}
