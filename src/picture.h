/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdint.h>

/* Percentages in [50,150]. 100 is neutral for all three controls. */
typedef struct { int brightness,contrast,saturation; } Picture;
typedef struct { float brightness,contrast,saturation; } PictureFactors;

static inline int picture_delta(int percent)
{
    return percent<50 ? -50 : percent>150 ? 50 : percent-100;
}

static inline PictureFactors picture_factors(Picture p)
{
    PictureFactors f={picture_delta(p.brightness)*.015f,
                      picture_delta(p.contrast)*.02f,
                      picture_delta(p.saturation)*.01f};
    return f;
}

/* Apply the same curves as the final GL pass. Contrast pivots at middle
 * gray, and brightness moves midtones while preserving black and white. */
static inline uint32_t picture_channel(float x,float luma,PictureFactors f)
{
    x+=(x-luma)*f.saturation;
    x=x<0.f ? 0.f : x>1.f ? 1.f : x;
    x+=f.contrast*(2.f*x-1.f)*x*(1.f-x);
    x+=f.brightness*x*(1.f-x);
    return (uint32_t)(x*255.f+.5f);
}

/* Software fallback, called once on a fresh BGRA image before port UI. */
static inline void picture_apply(Picture p,uint32_t *pixels,int stride,int wide)
{
    PictureFactors f=picture_factors(p);
    if (!f.brightness && !f.contrast && !f.saturation) return;
    int left=wide ? 0 : 240;
    for (int y=0;y<1080;y++) {
        uint32_t *row=pixels+y*stride;
        for (int x=left;x<1920-left;x++) {
            uint32_t c=row[x];
            float r=((c>>16)&255)*(1.f/255.f);
            float g=((c>>8)&255)*(1.f/255.f);
            float b=(c&255)*(1.f/255.f);
            float luma=.2126f*r+.7152f*g+.0722f*b;
            row[x]=(c&0xff000000) | (picture_channel(r,luma,f)<<16) |
                   (picture_channel(g,luma,f)<<8) | picture_channel(b,luma,f);
        }
    }
}
