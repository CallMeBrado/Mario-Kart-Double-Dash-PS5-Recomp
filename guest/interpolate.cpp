// SPDX-License-Identifier: GPL-3.0-or-later
#include "interpolate.h"
#include "gx/render.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace interp {
using namespace gx;

static bool eligible(const Batch &b,const Cmd &c) {
    if (c.type!=CmdType::Draw || c.prim || c.vcount<3 || !c.count || c.count%3 ||
        c.state>=b.states.size() || size_t(c.vfirst)+c.vcount>b.verts.size() ||
        size_t(c.first)+c.count>b.indices.size()) return false;
    const auto &s=b.states[c.state];
    // Leave 2D art, camera-mounted HUD models, z-freeze decals and direct
    // particles (no position-array identity) in the current frame.
    if (s.proj[6] || s.view_space || (s.bp[0]&0x80000) ||
        b.verts[c.vfirst].src_idx==UINT32_MAX) return false;
    const int64_t base=int64_t(c.vfirst)+c.base_vertex;
    return base>=0 && (base+c.vcount)*packed_stride(draw_ntex(s))<=int64_t(b.packed.size());
}

// Array indices survive animation and lighting, unlike the absolute GX draw
// number. Matrix and state numbers are local to each frame too. Recheck the
// actual data below, including when several karts use identical meshes.
static unsigned key(const Batch &b,const Cmd &c) {
    const auto &s=b.states[c.state];
    const auto *v=b.verts.data()+c.vfirst;
    unsigned h=c.vcount*31+c.count;
    h=h*16777619u ^ s.tex_id[0];
    h=h*16777619u ^ s.bp[0];
    h=h*16777619u ^ s.bp[0x41];
    // Split cameras submit the same meshes from different viewpoints.
    // Bucket them separately before the bounded nearest-instance search.
    // compatible() already requires an identical viewport.
    uint32_t centre[2];
    std::memcpy(centre,s.viewport+3,sizeof centre);
    h=h*16777619u ^ centre[0];
    h=h*16777619u ^ centre[1];
    h=h*16777619u ^ v[0].src_idx;
    h=h*16777619u ^ v[c.vcount-1].src_idx;
    return h^(h>>16);
}

static bool compatible(const PixelState &a,const PixelState &b) {
    if (a.num_texgens!=b.num_texgens || a.bp[0]!=b.bp[0] ||
        a.bp[0x40]!=b.bp[0x40] || a.bp[0x41]!=b.bp[0x41] ||
        memcmp(a.tex_id,b.tex_id,sizeof a.tex_id) ||
        memcmp(a.viewport,b.viewport,sizeof a.viewport)) return false;
    // Track gradual zoom during a boost. Reject changes of lens, clip
    // planes, projection offsets or split-screen camera.
    for (int i:{0,2}) {
        const float scale=a.proj[i]/b.proj[i];
        if (!(scale>.92f && scale<1.08f)) return false;
    }
    return a.proj[1]==b.proj[1] && a.proj[3]==b.proj[3] &&
           a.proj[4]==b.proj[4] && a.proj[5]==b.proj[5];
}

static float distance2(const float *a,const float *b) {
    const float x=a[0]-b[0], y=a[1]-b[1], z=a[2]-b[2];
    return x*x+y*y+z*z;
}

// Early large course draws expose the camera in their rigid XF matrix.
// Use it only to predict where an instance was in the previous view: during
// a sharp turn a neighbouring tree can be closer than the same tree was.
struct Camera {
    const PixelState *state=nullptr;
    const float *old=nullptr,*now=nullptr;

    static const float *rigid(const Batch &b,const Cmd &c) {
        if ((size_t(c.mtx)+1)*12>b.mtxs.size()) return nullptr;
        const float *m=b.mtxs.data()+size_t(c.mtx)*12;
        for (int i=0;i<12;i+=4) {
            for (int j=0;j<=i;j+=4) {
                float dot=m[i]*m[j]+m[i+1]*m[j+1]+m[i+2]*m[j+2];
                if (!(std::abs(dot-float(i==j))<.001f)) return nullptr;
            }
            if (!std::isfinite(m[i+3])) return nullptr;
        }
        return m;
    }

    void predict(const float *v,float *pos) const {
        if (!state) {
            memcpy(pos,v,3*sizeof(float));
            return;
        }
        // R_old * transpose(R_now) * (v - t_now) + t_old.
        float x=v[0]-now[3],y=v[1]-now[7],z=v[2]-now[11];
        float world[3];
        for (int i=0;i<3;++i) world[i]=now[i]*x+now[i+4]*y+now[i+8]*z;
        for (int i=0;i<3;++i) {
            const float *m=old+4*i;
            pos[i]=m[0]*world[0]+m[1]*world[1]+m[2]*world[2]+m[3];
        }
    }
};

// A wheel can spin almost half a turn per GX frame. Averaging opposing
// spokes collapses it to the hub. For a sharp change of orientation, keep
// the current shape and move only its origin halfway. Compare each XF axis
// separately so that scaled rear wheels get the same treatment as fronts.
static bool fast_rotation(const Batch &prev,const Cmd &p,const Batch &curr,const Cmd &c,
                          float shift[3]) {
    if ((size_t(p.mtx)+1)*12>prev.mtxs.size() || (size_t(c.mtx)+1)*12>curr.mtxs.size())
        return false;
    const float *a=prev.mtxs.data()+size_t(p.mtx)*12;
    const float *b=curr.mtxs.data()+size_t(c.mtx)*12;
    for (int i=0;i<3;++i) {
        float dot=0,aa=0,bb=0;
        for (int j=i;j<12;j+=4) {
            dot+=a[j]*b[j];
            aa+=a[j]*a[j];
            bb+=b[j]*b[j];
        }
        if (dot<0 || dot*dot<.5f*aa*bb) { // axis turned more than 45 degrees
            for (int k=0;k<3;++k) shift[k]=a[4*k+3]-b[4*k+3];
            return true;
        }
    }
    return false;
}

static bool blend(const Batch &prev,const Cmd &p,const Batch &curr,const Cmd &c,Midpoint &out) {
    // The two streams may start at different absolute offsets. Require
    // exactly the same local triangle topology.
    for (unsigned i=0;i<c.count;++i) {
        unsigned index=curr.indices[c.first+i]-c.vfirst;
        if (index>=c.vcount || index!=prev.indices[p.first+i]-p.vfirst) return false;
    }
    const auto &a=prev.states[p.state], &b=curr.states[c.state];
    const auto *old=prev.verts.data()+p.vfirst, *now=curr.verts.data()+c.vfirst;
    const unsigned stride=packed_stride(draw_ntex(b));
    const size_t offset=size_t(int64_t(c.vfirst)+c.base_vertex)*stride;
    auto *dst=out.packed.data()+offset;
    // Express the previous positions through the current lens so that
    // a zoom has a halfway pose too. No division by vertex depth.
    const float sx=a.proj[0]/b.proj[0], sy=a.proj[2]/b.proj[2];
    const float near_motion=std::clamp(6.f*std::abs(b.proj[5]),1.f,64.f);
    float shift[3]{};
    const bool spin=fast_rotation(prev,p,curr,c,shift);
    const float shift2=shift[0]*shift[0]+shift[1]*shift[1]+shift[2]*shift[2];
    unsigned moved=0;
    for (unsigned i=0;i<c.vcount;++i) {
        const auto *v=now[i].pos, *w=old[i].pos;
        const float d2=distance2(v,w);
        const float r2=v[0]*v[0]+v[1]*v[1]+v[2]*v[2];
        // Allow translation close to the camera and rotation farther out.
        // A bad match, teleport or nonfinite point rejects the entire mesh.
        const float limit=near_motion*near_motion+.0225f*r2;
        if (old[i].src_idx!=now[i].src_idx || !(r2<1e20f && d2<=limit && shift2<=limit)) {
            memcpy(dst,curr.packed.data()+offset,size_t(i)*stride);
            return false;
        }
        float translated[3];
        if (spin) {
            for (int k=0;k<3;++k) translated[k]=v[k]+shift[k];
            w=translated;
        }
        const float pos[3]={.5f*(sx*w[0]+v[0]),.5f*(sy*w[1]+v[1]),.5f*(w[2]+v[2])};
        memcpy(dst+size_t(i)*stride,pos,sizeof pos);
        moved+=pos[0]!=v[0] || pos[1]!=v[1] || pos[2]!=v[2];
    }
    out.moved+=moved;
    return true;
}

bool prepare(const Batch &prev,const Batch &curr,Midpoint &out) {
    out.total=out.matched=out.moved=0;
    out.packed.clear();
    if (prev.packed.empty() || curr.packed.empty()) return false;
    size_t buckets=64;
    while (buckets<prev.cmds.size()*2) buckets*=2;
    out.heads.assign(buckets,0);
    out.links.resize(prev.cmds.size());
    size_t previous=0;
    for (unsigned i=0;i<prev.cmds.size();++i) {
        const auto &p=prev.cmds[i];
        if (!eligible(prev,p)) continue;
        unsigned &head=out.heads[key(prev,p)&(buckets-1)];
        out.links[i]=head;
        head=i+1;
        previous+=p.vcount;
    }
    if (!previous) return false;
    out.packed=curr.packed;
    Camera camera;
    for (const auto &c:curr.cmds) {
        if (!eligible(curr,c)) continue;
        out.total+=c.vcount;
        const auto *now=curr.verts.data()+c.vfirst;
        const auto &state=curr.states[c.state];
        if (camera.state && memcmp(state.viewport,camera.state->viewport,sizeof state.viewport))
            camera={};
        float first[3],last[3];
        camera.predict(now[0].pos,first);
        camera.predict(now[c.vcount-1].pos,last);
        unsigned *link=&out.heads[key(curr,c)&(buckets-1)], *best=nullptr;
        float nearest=1e20f, second=1e20f;
        // Limit work for long runs of identical particles or scenery.
        for (int n=0;*link && n<64;++n) {
            unsigned i=*link-1;
            unsigned *candidate=link;
            link=&out.links[i];
            const auto &p=prev.cmds[i];
            if (c.vcount!=p.vcount || c.count!=p.count) continue;
            const auto *old=prev.verts.data()+p.vfirst;
            if (old[0].src_idx!=now[0].src_idx ||
                old[c.vcount-1].src_idx!=now[c.vcount-1].src_idx ||
                !compatible(prev.states[p.state],state)) continue;
            float d=distance2(old[0].pos,first)+distance2(old[c.vcount-1].pos,last);
            if (d<nearest) {
                second=nearest;
                nearest=d;
                best=candidate;
            } else if (d<second) second=d;
        }
        if (!best || second<=nearest*1.25f) continue;
        unsigned i=*best-1;
        if (!blend(prev,prev.cmds[i],curr,c,out)) continue;
        if (!camera.state && c.vcount>=1024) {
            auto *a=Camera::rigid(prev,prev.cmds[i]),*b=Camera::rigid(curr,c);
            if (a && b) camera={&state,a,b};
        }
        *best=out.links[i]; // one-to-one assignment, even as draws enter/leave view
        out.matched+=c.vcount;
    }
    // A camera cut can leave a few overlapping objects in either view.
    // Require continuity in both directions before publishing any midpoint.
    if (!out.moved || size_t(out.matched)*3<std::max(previous,size_t(out.total))*2) {
        out.packed.clear();
        return false;
    }
    return true;
}
}
