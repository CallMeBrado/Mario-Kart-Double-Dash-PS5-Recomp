// SPDX-License-Identifier: GPL-3.0-or-later
// Eight adjacent pixels, same coverage, rounding and texture modes as the
// scalar rasterizer. Included in namespace raster after its shared helpers.
#pragma once
#ifdef __AVX2__
namespace wide {
using F = __m256;
using I = __m256i;
static inline F real(float v) { return _mm256_set1_ps(v); }
static inline I word(unsigned v) { return _mm256_set1_epi32(v); }
static inline I bits(F v) { return _mm256_castps_si256(v); }
static inline F floats(I v) { return _mm256_castsi256_ps(v); }

static inline I coordinate(F u,int size,unsigned mode) {
    if (mode==1) u-=_mm256_floor_ps(u);
    if (mode==2) {
        F t=u-real(2)*_mm256_floor_ps(u*real(.5f))-real(1);
        u=real(1)-_mm256_andnot_ps(real(-0.f),t);
    }
    // Invalid samples including those outside the triangle must never
    // produce an out-of-bounds gather. Clamp NaN to the zero operand.
    u=_mm256_min_ps(_mm256_max_ps(u,real(0)),real(1));
    return _mm256_min_epi32(_mm256_cvttps_epi32(u*real(size)),word(size-1));
}

// The common race materials use a projective coordinate of one at
// all vertices. Preserve interpolation rounding by dividing by a+b+c.
template<int wrap=-1>
static inline I fetch(const Sample& s,const GpuVertex *const *v,F a,F b,F c) {
    if (!s.image) return word(~0u);
    const TexData &t=*s.image;
    auto interp=[&](int j) {
        return real(v[0]->tex[s.coord][j])*a+real(v[1]->tex[s.coord][j])*b+
               real(v[2]->tex[s.coord][j])*c;
    };
    F q=wrap<0 ? interp(2) : a+b+c;
    q=_mm256_blendv_ps(q,real(1),_mm256_cmp_ps(q,real(0),_CMP_EQ_OQ));
    unsigned mode=wrap<0 ? s.mode : unsigned(wrap);
    I x=coordinate(interp(0)/q,t.width,mode&3);
    I y=coordinate(interp(1)/q,t.height,(mode>>2)&3);
    I idx=_mm256_add_epi32(_mm256_mullo_epi32(y,word(t.width)),x);
    return _mm256_i32gather_epi32(reinterpret_cast<const int*>(t.levels[0].data()),idx,4);
}

static inline I vertex_color(const GpuVertex *const *v,F a,F b,F c) {
    const uint8_t *p=v[0]->col[0],*q=v[1]->col[0],*r=v[2]->col[0];
    if (!memcmp(p,q,4) && !memcmp(p,r,4)) {
        uint32_t value;
        memcpy(&value,p,4);
        return word(value);
    }
    auto channel=[&](int j) {
        F value=real(p[j])*a+real(q[j])*b+real(r[j])*c+real(.5f);
        return _mm256_cvttps_epi32(_mm256_min_ps(real(255),_mm256_max_ps(real(0),value)));
    };
    return channel(0) | _mm256_slli_epi32(channel(1),8) |
           _mm256_slli_epi32(channel(2),16) | _mm256_slli_epi32(channel(3),24);
}

static inline F zpass(unsigned mode,F s,F d) {
    switch ((mode>>1)&7) {
        case 0: return real(0);
        case 1: return _mm256_cmp_ps(s,d,_CMP_LT_OQ);
        case 2: return _mm256_cmp_ps(s,d,_CMP_EQ_OQ);
        case 3: return _mm256_cmp_ps(s,d,_CMP_LE_OQ);
        case 4: return _mm256_cmp_ps(s,d,_CMP_GT_OQ);
        case 5: return _mm256_cmp_ps(s,d,_CMP_NEQ_UQ);
        case 6: return _mm256_cmp_ps(s,d,_CMP_GE_OQ);
        default: return floats(word(~0u));
    }
}
static inline I over8(I src,I dst) {
    // Packed 16-bit alpha interpolation, as in mix_pairs().
    I alpha=_mm256_mullo_epi32(_mm256_srli_epi32(src,24),word(0x10001));
    auto pairs=[&](I s,I d) {
        I mask=word(0xff00ff);
        I base=_mm256_mullo_epi16(d&mask,word(0xff00ff));
        I delta=_mm256_sub_epi16(s&mask,d&mask);
        I sum=_mm256_add_epi16(_mm256_add_epi16(base,_mm256_mullo_epi16(delta,alpha)),word(0x800080));
        return _mm256_srli_epi16(_mm256_add_epi16(sum,_mm256_srli_epi16(sum,8)),8);
    };
    return pairs(src,dst)|_mm256_slli_epi16(pairs(_mm256_srli_epi16(src,8),_mm256_srli_epi16(dst,8)),8);
}

static inline bool supports_blend(unsigned bm) {
    // A subtract operation ignores both factors. For additive blending
    // with both factors set to one, the GX clamp is byte saturation.
    return !(bm&1) || (bm&0x800) || (bm&0x7e0)==0x120 ||
           (bm&0x7e0)==0x420 || (bm&0x7e0)==0x4a0 || (bm&0x7e0)==0x7c0;
}
static inline I blend8(I src,I dst,unsigned bm,unsigned mask) {
    if (bm&0x800) src=_mm256_subs_epu8(dst,src);
    else if (bm&1) {
        if ((bm&0x7e0)==0x4a0) src=over8(src,dst);
        else if ((bm&0x7e0)==0x7c0) src=over8(dst,src);
        else {
            // Scale then saturate. The destination factor is exactly one.
            if ((bm&0x7e0)==0x420) src=over8(src,word(0));
            src=_mm256_adds_epu8(src,dst);
        }
    }
    return (src&word(mask))|(dst&word(~mask));
}

using Program=Tev::Program;
template<Program pass>
static void shade_triangle(const GpuVertex *const *v,const Point *u,const Sample *sampler,
                           const Tev &tev,const uint32_t *bp,Bounds box,float area) {
    const Point A=u[0],B=u[1],C=u[2];
    constexpr bool road=pass==Program::Road, sky=pass==Program::Sky;
    constexpr bool particle=pass==Program::PaletteAlpha;
    unsigned zm=road ? 0x17 : sky ? 0x16 : particle ? 0x07 : bp[0x40];
    unsigned bm=road || sky ? 0x118 : particle ? 0x4ad : bp[0x41];
    unsigned at=(bp[0xf3]>>16)&255;
    bool test_alpha=particle || (pass==Program::General && at!=0x3f && at!=0x7f);
    unsigned mask=((bm&8)?0xffffffu:0)|((bm&16)?0xff000000u:0);
    bool force=road || sky || ((bp[0x42]&0x100) && (bm&16) && (bp[0x43]&7)==1);
    bool third=tev.textures()&4;
    bool repeat=third && sampler[1].image==sampler[2].image &&
                sampler[1].mode==sampler[2].mode && sampler[1].coord==sampler[2].coord;
    // Shadow geometry often has a single colour throughout a triangle.
    // Its depth and coverage still vary, but its fragment shader does not.
    bool constant=pass==Program::General && !tev.textures() && !memcmp(v[0]->col[0],v[1]->col[0],4) &&
                  !memcmp(v[0]->col[0],v[2]->col[0],4);
    I solid=word(0);
    if (constant) {
        uint32_t rgba;
        memcpy(&rgba,v[0]->col[0],4);
        solid=tev.shade_wide(word(rgba),word(~0u),word(~0u));
    }
    F e0=real(inclusive(B,C)?0.f:1e-9f);
    F e1=real(inclusive(C,A)?0.f:1e-9f);
    F e2=real(inclusive(A,B)?0.f:1e-9f);
    for (int y=box.t;y<box.b;y++) {
        int start=box.l,end=box.r;
        if (end-start>64) {
            // Skip empty runs on long road polygons. The division estimates
            // a crossing. Only trim when the original edge equation rejects
            // the closest discarded sample, even on an inclusive edge.
            auto limit=[&](Point s,Point t) {
                float dy=t.y-s.y;
                if (fabsf(dy)<1e-6f) return;
                float yedge=(t.x-s.x)*(sample_y(y)-s.y);
                float cut=s.x+yedge/dy;
                // The crossing is in full-resolution EFB coordinates even when the
                // loop indexes a compacted set of retained samples.
                if (!(cut>=-1 && cut<=w)) return;
                if (dy>0.f) {
                    int k=min(w,int(cut)+1);
                    if (visible_only) k=columns.lower[k];
                    k=max(k,start);
                    if (k<end && yedge-dy*(sample_x(k)-s.x)<0.f) end=k;
                } else {
                    int k=max(0,int(cut));
                    if (visible_only) k=columns.lower[k];
                    k=min(k,end);
                    if (k>start && yedge-dy*(sample_x(k-1)-s.x)<0.f) start=k;
                }
            };
            limit(B,C); limit(C,A); limit(A,B);
            if (start>=end) continue;
        }
        for (int x=start&~7;x<end;x+=8) {
            F fx=visible_only ? _mm256_loadu_ps(columns.center.data()+x) :
                 real(x)+_mm256_setr_ps(.5f,1.5f,2.5f,3.5f,4.5f,5.5f,6.5f,7.5f);
            auto line=[&](Point s,Point t) {
                return real((t.x-s.x)*(sample_y(y)-s.y))-real(t.y-s.y)*(fx-real(s.x));
            };
            F a=line(B,C),b=line(C,A),c=line(A,B);
            I keep=bits(_mm256_cmp_ps(a,e0,_CMP_GE_OQ)) & bits(_mm256_cmp_ps(b,e1,_CMP_GE_OQ)) &
                   bits(_mm256_cmp_ps(c,e2,_CMP_GE_OQ));
            if (x<box.l || x+8>box.r) {
                I lane=_mm256_add_epi32(word(x),_mm256_setr_epi32(0,1,2,3,4,5,6,7));
                keep&=_mm256_cmpgt_epi32(lane,word(box.l-1)) & _mm256_cmpgt_epi32(word(box.r),lane);
            }
            if (!_mm256_movemask_ps(floats(keep))) continue;
            int pixel=y*w+x;
            F z=real(0);
            if (zm&1) {
                z=(a*real(A.z)+b*real(B.z)+c*real(C.z))/real(area);
                keep&=bits(zpass(zm,z,_mm256_loadu_ps(depth.data()+pixel)));
                if (!_mm256_movemask_ps(floats(keep))) continue;
            }
            I value=solid;
            if (!constant) {
                a*=real(A.iw); b*=real(B.iw); c*=real(C.iw);
                F inv=real(1)/(a+b+c);
                a*=inv; b*=inv; c*=inv;
                if constexpr (pass==Program::General) {
                    I col=tev.rasters()?vertex_color(v,a,b,c):word(0);
                    I t0=fetch(sampler[0],v,a,b,c),t1=fetch(sampler[1],v,a,b,c);
                    I t2=!third ? word(0) : repeat ? t1 : fetch(sampler[2],v,a,b,c);
                    value=tev.shade_wide(col,t0,t1,t2);
                } else {
                    I col=particle ? word(0) : vertex_color(v,a,b,c);
                    I t0=fetch<sky ? 1 : 0>(sampler[0],v,a,b,c);
                    I t1=road ? fetch<5>(sampler[1],v,a,b,c) : word(~0u);
                    value=tev.shade_wide<pass>(col,t0,t1);
                }
            }
            if (test_alpha) {
                if (particle || (bp[0xf3]&0xffffff)==0x640000) {
                    // Both comparisons require alpha > 0.
                    keep&=_mm256_cmpgt_epi32(_mm256_srli_epi32(value,24),word(0));
                } else if ((bp[0xf3]&0xffffff)==0x1eff80) {
                    // Alpha >= 128 is precisely the sign bit of packed RGBA.
                    keep&=_mm256_srai_epi32(value,31);
                } else {
                    alignas(32) uint32_t values[8],valid[8];
                    _mm256_store_si256((I*)values,value);
                    for(int i=0;i<8;++i) valid[i]=tev.passes_alpha(values[i])?~0u:0;
                    keep&=_mm256_load_si256((const I*)valid);
                }
                if (!_mm256_movemask_ps(floats(keep))) continue;
            }
            bool full=_mm256_movemask_ps(floats(keep))==255;
            if ((zm&17)==17) {
                if (full) _mm256_storeu_ps(depth.data()+pixel,z);
                else _mm256_maskstore_ps(depth.data()+pixel,keep,z);
            }
            auto dst=reinterpret_cast<int*>(color.data()+pixel);
            if ((bm&0x801) || mask!=0xffffffffu) {
                I old=_mm256_loadu_si256((const I*)dst);
                value=blend8(value,old,bm,mask);
            }
            if (force) value=(value&word(0xffffff))|word(bp[0x42]<<24);
            if (full) _mm256_storeu_si256((I*)dst,value);
            else _mm256_maskstore_epi32(dst,keep,value);
        }
    }
}

// Dispatch outside the pixel loop only for matching TEV, depth, blend,
// alpha-test and sampling states. The generic path accepts all other cases.
static void triangle(const GpuVertex *const *v,const Point *u,const Sample *sampler,
                     const Tev &tev,const uint32_t *bp,Bounds box,float area) {
    unsigned z=bp[0x40]&31,b=bp[0x41]&0xfff,at=bp[0xf3]&0xffffff;
    auto matches=[&](int index,unsigned wrap) {
        auto &s=sampler[index];
        if (!s.image || (s.mode&15)!=wrap) return false;
        for (int j=0;j<3;++j) if (v[j]->tex[s.coord][2]!=1.f) return false;
        return true;
    };
    if (b==0x118 && (bp[0x42]&0x100) && (bp[0x43]&7)==1 &&
        ((at>>16)==0x3f || (at>>16)==0x7f) && tev.rasters()) {
        if (z==0x17 && tev.mode()==Program::Road && matches(0,0) && matches(1,5))
            return shade_triangle<Program::Road>(v,u,sampler,tev,bp,box,area);
        if (z==0x16 && tev.mode()==Program::Sky && matches(0,1))
            return shade_triangle<Program::Sky>(v,u,sampler,tev,bp,box,area);
    }
    if (z==7 && b==0x4ad && at==0x640000 && tev.mode()==Program::PaletteAlpha && matches(0,0))
        return shade_triangle<Program::PaletteAlpha>(v,u,sampler,tev,bp,box,area);
    return shade_triangle<Program::General>(v,u,sampler,tev,bp,box,area);
}
}
#endif
