// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "gl_batch.h"
#include <algorithm>
#include <cmath>
#include <vector>
#if defined(__SSE2__)
#include <emmintrin.h>
#endif

namespace gl_render {
// GX emits a subtract/add pair for each shadow. These operations saturate:
// moving a subtract ahead of an earlier add is safe only if the two cannot
// touch the same pixel. Preserve the order within each side of the group.
class ShadowBatch {
    struct Box {
        float l=1e8f,t=1e8f,r=-1e8f,b=-1e8f;
        bool meets(const Box &o) const {
            return l<=o.r && r>=o.l && t<=o.b && b>=o.t;
        }
    };
    struct Run { uint32_t first,count,last; };
    std::vector<uint32_t> ordered;
    std::vector<Run> runs;

    // The index buffer is shared by both refreshes. Take the union of the
    // original and interpolated bounds, rejecting near-plane singularities.
    static bool bounds(const gx::Batch &b,const gx::Cmd &c,const uint8_t *mid,Box &box) {
        const auto *p=b.states[c.state].proj;
        constexpr size_t stride=gx::kPackedHead; // untextured
        const auto base=size_t(int64_t(c.vfirst)+c.base_vertex);
        const size_t limit=b.packed.size()/stride;
        if (!c.vcount || base>=limit || base+c.vcount>limit ||
            size_t(c.vfirst)+c.vcount>b.verts.size()) return false;
        // Validate once, then walk contiguous vertices instead of visiting
        // the same position once for every triangle that references it.
        for (unsigned i=0;i<c.count;++i) {
            const auto index=b.indices[c.first+i];
            if (index<c.vfirst || index-c.vfirst>=c.vcount) return false;
        }
#if defined(__SSE2__)
        // The fourth lane is packed color. Clear it before doing arithmetic.
        const auto xyz=_mm_castsi128_ps(_mm_set_epi32(0,-1,-1,-1));
        const auto scale=_mm_set_ps(0,0,-p[2],-p[0]);
        __m128 lo=_mm_set1_ps(1e8f),hi=_mm_set1_ps(-1e8f);
#endif
        for (const uint8_t *data : {b.packed.data(),mid}) {
            if (!data) break;
            auto ptr=data+base*stride;
            for (unsigned i=0;i<c.vcount;++i,ptr+=stride) {
#if defined(__SSE2__)
                __m128 a;
                std::memcpy(&a,ptr,sizeof a);
                a=_mm_and_ps(a,xyz);
                const auto valid=_mm_and_ps(_mm_cmplt_ps(a,_mm_set_ps(1,-.01f,1e12f,1e12f)),
                                            _mm_cmpgt_ps(a,_mm_set1_ps(-1e12f)));
                if (_mm_movemask_ps(valid)!=15) return false;
                auto xy=_mm_div_ps(_mm_mul_ps(a,scale),_mm_shuffle_ps(a,a,0xaa));
                lo=_mm_min_ps(lo,xy);
                hi=_mm_max_ps(hi,xy);
#else
                float a[3];
                std::memcpy(a,ptr,sizeof(a));
                if (!(a[2]<-.01f) || !std::isfinite(a[2])) return false;
                const float x=-p[0]*a[0]/a[2], y=-p[2]*a[1]/a[2];
                if (!std::isfinite(x) || !std::isfinite(y)) return false;
                box.l=std::min(box.l,x);
                box.r=std::max(box.r,x);
                box.t=std::min(box.t,y);
                box.b=std::max(box.b,y);
#endif
            }
        }
#if defined(__SSE2__)
        float low[4],high[4];
        _mm_storeu_ps(low,lo);
        _mm_storeu_ps(high,hi);
        box={low[0],low[1],high[0],high[1]};
#endif
        // Leave completely offscreen volumes to the normal run culler.
        box.l-=.002f; box.r+=.002f; box.t-=.002f; box.b+=.002f;
        return box.l<=1.35f && box.r>=-1.35f && box.t<=1.01f && box.b>=-1.01f;
    }

    void emit(const gx::Batch &b,size_t begin,size_t end) {
        if (end-begin<4) return;
        if (runs.empty()) {
            runs.resize(b.cmds.size());
            ordered=b.indices;
        }
        uint32_t dst=b.cmds[begin].first;
        for (unsigned side=0;side<2;++side) {
            const uint32_t first=dst;
            for (size_t j=begin+side;j<end;j+=2) {
                const auto &c=b.cmds[j];
                std::memcpy(ordered.data()+dst,b.indices.data()+c.first,c.count*sizeof(uint32_t));
                dst+=c.count;
            }
            runs[begin+side]={first,dst-first,uint32_t(side ? end-1 : begin)};
        }
    }

public:
    // Prepare only when uploading a new element buffer. Never mutate the
    // guest batch, which the receiver also reads for interpolation.
    void prepare(const gx::Batch &b,const uint8_t *mid,bool enabled) {
        runs.clear();
        if (!enabled || b.cmds.size()<4 || b.indices.size()>UINT32_MAX) return;
        const auto &cmds=b.cmds;
        size_t last=0;
        bool tiled=false;
        for (const auto &s:b.states) {
            if (s.bp[0]&0x80000) return;
            if (s.viewport[0]==151.5f && s.viewport[1]==-111.5f) tiled=true;
        }
        if (!tiled) return;
        // The transformed spans must not alias another command's indices.
        for (const auto &c:cmds) if (c.type==gx::CmdType::Draw) {
            if (c.first<last || c.state>=b.states.size()) return;
            last=size_t(c.first)+c.count;
            if (last>b.indices.size()) return;
        }
        constexpr size_t cap=32;
        Box deferred[cap];
        size_t begin=0,count=0;
        for (size_t i=0;i+1<cmds.size();++i) {
            const auto &a=cmds[i],&z=cmds[i+1];
            if (a.type!=gx::CmdType::Draw || a.prim || !a.count || a.count%3 ||
                z.type!=gx::CmdType::Draw || z.prim || z.count!=a.count ||
                z.first!=a.first+a.count || a.base_vertex!=z.base_vertex) continue;
            const auto &s=b.states[a.state];
            if (s.bp[0]!=0x8010 || s.bp[0x41]!=0x5935 || s.bp[0x40]!=0xd ||
                s.num_texgens || s.proj[1] || s.proj[3] || s.proj[6] ||
                !(std::fabs(s.proj[0])<1e8f && std::fabs(s.proj[2])<1e8f) ||
                s.viewport[0]!=151.5f || s.viewport[1]!=-111.5f ||
                !shadow_switch(s,b.states[z.state])) continue;
            Box sub,add;
            if (!bounds(b,a,mid,sub) || !bounds(b,z,mid,add)) {
                ++i;
                continue;
            }
            bool join=count && count<cap && begin+count*2==i &&
                cmds[i-1].first+cmds[i-1].count==a.first &&
                cmds[begin].base_vertex==a.base_vertex &&
                !std::memcmp(&b.states[cmds[begin].state],&s,sizeof(s));
            for (size_t k=0;join && k<count;++k)
                if (deferred[k].meets(sub)) join=false;
            if (!join) {
                if (count) emit(b,begin,begin+2*count);
                begin=i;
                count=0;
                // An ordinary triangle run immediately before this pair
                // must not be able to consume its first draw.
                if (i && cmds[i-1].type==gx::CmdType::Draw && cmds[i-1].state==a.state) continue;
            }
            deferred[count++]=add;
            ++i;
        }
        if (count) emit(b,begin,begin+2*count);
    }
    const uint32_t *indices(const gx::Batch &b) const {
        return runs.empty() ? b.indices.data() : ordered.data();
    }
    bool draw(const gx::Batch &b,size_t &i,gx::Cmd &run) const {
        if (runs.empty() || !runs[i].count) return false;
        const auto &r=runs[i];
        run=b.cmds[i];
        run.first=r.first;
        run.count=r.count;
        i=r.last;
        return true;
    }
};
}
