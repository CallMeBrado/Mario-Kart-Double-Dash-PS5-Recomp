// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#ifdef __AVX2__
#include <immintrin.h>
#endif

namespace post {
struct Settings {
    int aa, sharpness;
    bool enabled() const { return aa || sharpness; }
};

// Smooth stair steps where luminance changes on both axes. Leave straight
// horizontal and vertical edges alone. Use the other pixels for a bounded
// unsharp mask so sharpening cannot undo the edge filter.
static inline uint32_t pixel(uint32_t c,uint32_t n,uint32_t s,uint32_t w,uint32_t e,Settings f) {
    auto luma=[](uint32_t p) { return int((p&255)+2*((p>>8)&255)+((p>>16)&255)); };
    auto diff=[&](uint32_t p) { return std::abs(luma(c)-luma(p)); };
    int corner=std::min(std::max(diff(w),diff(e)),std::max(diff(n),diff(s)));
    bool smooth=f.aa && corner>(f.aa==1 ? 168 : 96);
    uint32_t result=0xff000000;
    auto avg=[](int a,int b) { return (a+b+1)/2; };
    for (int j=0;j<24;j+=8) {
        auto channel=[&](uint32_t p) { return int((p>>j)&255); };
        int base=channel(c);
        int blur=avg(avg(channel(w),channel(e)),avg(channel(n),channel(s)));
        int value=base;
        if (smooth) {
            value=avg(base,blur);
            if (f.aa==1) value=avg(base,value);
        } else if (f.sharpness) {
            int amount=std::clamp(base-blur,-32,32);
            value=std::clamp(base+amount/(f.sharpness==1 ? 4 : 2),0,255);
        }
        result|=uint32_t(value)<<j;
    }
    return result;
}

// One replicated pixel of padding on either side of the current row.
static inline void row(uint32_t *dst,const uint32_t *prev,const uint32_t *src,
                       const uint32_t *next,int width,Settings settings) {
    int x=0;
#ifdef __AVX2__
    using V=__m256i;
    auto load=[](const uint32_t *p) { return _mm256_loadu_si256((const V *)p); };
    auto luma=[](V p) {
        auto pairs=_mm256_maddubs_epi16(p,_mm256_set1_epi32(0x00010201));
        return _mm256_madd_epi16(pairs,_mm256_set1_epi16(1));
    };
    for (;x+8<=width;x+=8) {
        V c=load(src+x),n=load(prev+x),s=load(next+x),w=load(src+x-1),e=load(src+x+1);
        V blur=_mm256_avg_epu8(_mm256_avg_epu8(w,e),_mm256_avg_epu8(n,s));
        V value=c;
        if (settings.sharpness) {
            auto amount=[&](V a,V b) {
                V v=_mm256_min_epu8(_mm256_subs_epu8(a,b),_mm256_set1_epi8(32));
                // Bit spill from the next byte must not affect this one.
                return settings.sharpness==1
                    ? _mm256_and_si256(_mm256_srli_epi16(v,2),_mm256_set1_epi8(63))
                    : _mm256_and_si256(_mm256_srli_epi16(v,1),_mm256_set1_epi8(127));
            };
            value=_mm256_subs_epu8(_mm256_adds_epu8(c,amount(c,blur)),amount(blur,c));
        }
        if (settings.aa) {
            V center=luma(c);
            auto delta=[&](V a) { return _mm256_abs_epi32(_mm256_sub_epi32(center,luma(a))); };
            V corner=_mm256_min_epi32(_mm256_max_epi32(delta(w),delta(e)),
                                      _mm256_max_epi32(delta(n),delta(s)));
            V blend=_mm256_avg_epu8(c,blur);
            if (settings.aa==1) blend=_mm256_avg_epu8(c,blend);
            V edge=_mm256_cmpgt_epi32(corner,_mm256_set1_epi32(settings.aa==1 ? 168 : 96));
            value=_mm256_blendv_epi8(value,blend,edge);
        }
        _mm256_storeu_si256((V *)(dst+x),value);
    }
#endif
    for (;x<width;++x)
        dst[x]=pixel(src[x],prev[x],next[x],src[x-1],src[x+1],settings);
}
}
