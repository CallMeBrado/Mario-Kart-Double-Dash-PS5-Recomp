// SPDX-License-Identifier: GPL-3.0-or-later
// First-load GX backend. Accepts already transformed GameCube batches from
// gcn-recomp. Keep EFB pixels in the runtime's RGBA byte order until scanout.
#include "raster.h"
#include "tev.h"
#include <algorithm>
#include <deque>
#include <cmath>
#include <cstring>
#include <condition_variable>
#include <mutex>
#include <pthread.h>
#include <unordered_map>

namespace raster {
using namespace gx;
using std::clamp;
using std::min;
using std::max;
static int w, h, original_w, output_w;
static std::vector<uint32_t> color, front;
static std::vector<float> depth;
static std::unordered_map<uint32_t, std::shared_ptr<TexData>> textures;
static std::unordered_map<uint32_t, unsigned> copies;
static unsigned frame;
static std::vector<int> xs;
static constexpr int W = 608, H = 448;
// For a self-contained frame, retain every row and column
// sampled by the display or any intermediate texture copy. The original
// projection and exact high-resolution sample centres stay unchanged.
static constexpr int screen_w=1920, standard_w=1440, output_h=1080;
static constexpr int max_width=2560, max_height=1440;
struct Axis {
    std::vector<float> center;
    std::vector<int> lower, output;
    std::vector<uint8_t> base, needed;
    void configure(int source,int dest) {
        // An AVX2 group can straddle the last retained column.
        center.resize((source+7)&~7);
        lower.resize(source+1);
        output.resize(dest);
        base.assign(source,0);
        for (int i=0;i<dest;++i)
            base[(2*i+1)*source/(2*dest)]=1;
        needed=base;
        finish();
    }
    void include(int start,int end,int count) {
        for (int i=0;i<count;++i) needed[start+i*(end-start)/count]=1;
    }
    void finish() {
        int k=0,j=0;
        for (int i=0;i<(int)needed.size();++i) {
            lower[i]=k;
            if (base[i]) output[j++]=k;
            if (needed[i]) center[k++]=i+.5f;
        }
        lower.back()=k;
    }
};
static Axis columns,rows;
static bool visible_only, front_visible, front_wide, front_panel, clean=true;
static EfbCopyCmd pending_clear{};
static inline float sample_x(int i) { return visible_only ? columns.center[i] : i+.5f; }
static inline float sample_y(int i) { return visible_only ? rows.center[i] : i+.5f; }
static void map_bounds(int& x0,int& x1,int& y0,int& y1) {
    if (!visible_only) return;
    x0=columns.lower[x0]; x1=columns.lower[x1];
    y0=rows.lower[y0]; y1=rows.lower[y1];
}
static void start_workers();

void configure(int height,bool widescreen) {
    visible_only=front_visible=front_wide=front_panel=false;
    clean=true;
    pending_clear={};
    h = height;
    original_w = h==H ? W : h*4/3;
    // Retain the native pixel aspect at 448p. Round to an AVX2 group.
    w = widescreen ? ((original_w*4/3+7)&~7) : original_w;
    output_w = widescreen ? screen_w : standard_w;
    color.assign(w*h, 0xff000000);
    front = color;
    depth.assign(w*h, 16777215.f);
    xs.resize(output_w);
    // Centre scanout at the original sample pitch. At native resolution
    // 608 * 4/3 is fractional and the padded edge columns aren't displayed.
    for (int i=0; i<output_w; ++i)
        xs[i]=((2*i+1-output_w)*original_w+standard_w*w)/(2*standard_w);
    columns.configure(w,output_w);
    rows.configure(h,output_h);
    start_workers();
}

static inline uint32_t swap_rb(uint32_t c) {
    return 0xff000000u | (c & 0xff00) | ((c >> 16) & 255) | (c << 16 & 0xff0000);
}

static inline void map_row(uint32_t *dst,int y) {
    auto src=front.data()+(front_visible ? rows.output[y] : (2*y+1)*h/2160)*w;
    if ((front_visible && columns.lower.back()==output_w) || w==output_w) {
        for (int x=0;x<output_w;++x) dst[x]=swap_rb(src[x]);
    } else {
        const auto &map=front_visible ? columns.output : xs;
        int x=0;
#ifdef __AVX2__
        // Compact scanout is contiguous except where a texture copy
        // needed an extra sample. Its indices are strictly increasing.
        if (front_visible) {
            const auto bgr=_mm256_setr_epi8(2,1,0,-1,6,5,4,-1,10,9,8,-1,14,13,12,-1,
                                             2,1,0,-1,6,5,4,-1,10,9,8,-1,14,13,12,-1);
            for (;x+8<=output_w;x+=8) {
                auto v=map[x+7]==map[x]+7
                    ? _mm256_loadu_si256((const __m256i *)(src+map[x]))
                    : _mm256_i32gather_epi32((const int *)src,
                        _mm256_loadu_si256((const __m256i *)(map.data()+x)),4);
                v=_mm256_or_si256(_mm256_shuffle_epi8(v,bgr),_mm256_set1_epi32(0xff000000));
                _mm256_storeu_si256((__m256i *)(dst+x),v);
            }
        }
#endif
        for (;x<output_w;++x) dst[x]=swap_rb(src[map[x]]);
    }
}

// Retain three unfiltered rows per worker. Reading from the front buffer
// avoids cross-worker dependencies, including at the boundaries of strips.
static void filter_rows(uint32_t *out,int stride,int first,int last,post::Settings filters) {
    const int pad=(screen_w-output_w)/2;
    uint32_t lines[3][screen_w+2];
    auto read=[](uint32_t *line,int y) {
        map_row(line,y);
        line[-1]=line[0];
        line[output_w]=line[output_w-1];
    };
    auto prev=lines[0]+1,cur=lines[1]+1,next=lines[2]+1;
    read(prev,max(0,first-1));
    read(cur,first);
    out+=first*stride;
    for (int y=first;y<last;++y,out+=stride) {
        read(next,min(y+1,output_h-1));
        std::fill_n(out,pad,0xff000000);
        post::row(out+pad,prev,cur,next,output_w,filters);
        std::fill_n(out+pad+output_w,pad,0xff000000);
        std::swap(prev,cur);
        std::swap(cur,next);
    }
}

static void present_rows(uint32_t *out, int stride, int first, int last) {
    const int pad=(screen_w-output_w)/2;
    out += first*stride;
    for (int y=first; y<last; ++y, out += stride) {
        std::fill_n(out,pad,0xff000000);
        map_row(out+pad,y);
        std::fill_n(out+pad+output_w,pad,0xff000000);
    }
}

struct Point { float x, y, z, iw; };
struct Sample { const TexData *image; unsigned coord, mode; };
struct Bounds { int l, t, r, b; };

// A camera has the same focal length in pixels in either mode. Place its
// centre in the wider viewport and admit the extra geometry at both edges.
// Only screen-covering effects use the entire width as their pixel scale.
struct View {
    Bounds clip;
    int span;
    float offset;
    bool border=false;
    float x(float gx) const { return gx*span/W+offset; }
};

// The race renderer probes depth after drawing the sky for each camera.
// Title art, movies and the 3D models in menu windows stay in a 4:3 frame.
static bool wide_scene(const Batch &batch) {
    if (w==original_w) return false;
    for (auto &c:batch.cmds) {
        if (c.type!=CmdType::EfbCopy || !c.copy.depth || c.copy.to_xfb) continue;
        auto &cc=c.copy;
        if ((cc.src_w==2 && cc.src_h==2) || (cc.src_w==W && cc.src_h==H)) return true;
    }
    return false;
}
static bool scene_wide; // Only submit and its workers. The feed computes its own.
static size_t panel_start;
bool results_visible() { return front_panel; }
bool compact_visible() { return front_visible; }

// The results table starts with a shade extending ten GX pixels beyond
// every edge. Its digits, portraits and headings form a single 4:3 layout,
// even though they use the same blending state as the movable race HUD.
static size_t results_start(const Batch& batch) {
    size_t first=batch.cmds.size();
    for (size_t i=first;i>0;--i) {
        const auto &cmd=batch.cmds[i-1];
        if (cmd.type!=CmdType::Draw || cmd.prim || cmd.state>=batch.states.size()) continue;
        const auto &st=batch.states[cmd.state];
        if (!st.proj[6]) break;
        if (cmd.count!=6 || (st.bp[0x40]&31)!=6 || (st.bp[0x41]&0xfef)!=0x4ad) continue;
        auto p=st.proj;
        unsigned corners=0;
        for (int j=0;j<6;++j) {
            auto a=batch.verts[batch.indices[cmd.first+j]].pos;
            float x=p[0]*a[0]+p[1], y=p[2]*a[1]+p[3];
            if (fabsf(fabsf(x)-(1+20.f/W))>.001f || fabsf(fabsf(y)-(1+20.f/H))>.001f)
                break;
            corners|=1u<<((x>0)+2*(y>0));
        }
        if (corners==15) first=i-1;
    }
    return first;
}

static View view(const PixelState& st,bool expanded) {
    auto bp=st.bp;
    int ox=(bp[0x59]&1023)*2, oy=((bp[0x59]>>10)&1023)*2;
    int l=int((bp[0x20]>>12)&2047)-ox, r=int((bp[0x21]>>12)&2047)+1-ox;
    int span=expanded ? w : original_w;
    int pad=(w-span)/2;
    auto sy=[&](int n) {return (n-oy)*h/H;};
    Bounds clip{max(0,l*span/W+pad),max(0,sy(bp[0x20]&2047)),
                min(w,r*span/W+pad),min(h,sy((bp[0x21]&2047)+1))};
    // Split-screen name tags use a full-screen orthographic viewport
    // and the scissor of the player whose camera projected the tag.
    float centre=st.proj[6] ? (l+r)*.5f : st.viewport[3]-ox;
    float offset=(w-original_w)*.5f;
    if (expanded) offset+=(centre-W*.5f)*original_w/(3*W);
    return {clip,original_w,offset};
}

static bool screen_effect(const Batch& batch,const Cmd& cmd,const PixelState& st,
                          bool textured) {
    if (textured && std::none_of(st.tex_is_efb,st.tex_is_efb+8,[](uint8_t v){return v;}))
        return false;
    // Only full-screen clears, tints and EFB composites. Allow neither a
    // logo nor the large START banner to change shape.
    auto p=st.proj;
    for (unsigned j=0;j<6;++j) {
        auto a=batch.verts[batch.indices[cmd.first+j]].pos;
        if (fabsf(fabsf(p[0]*a[0]+p[1])-1.f)>.001f ||
            fabsf(fabsf(p[2]*a[1]+p[3])-1.f)>.001f) return false;
    }
    return true;
}

// The race HUD uses dithered, alpha-blended sprites. Keep the lap counter,
// position, speedometer and timer at their original distance from the outer
// edges. Leave the shared map, banners and per-camera tags on their anchors.
static void place_overlay(View& camera,const Batch& batch,const Cmd& cmd,
                          const PixelState& st,bool textured,const TexData *image,bool panel) {
    if (cmd.count!=6) {
        // The checkered wipe is a single untextured grid of black tiles.
        // Its first column starts at the left edge of the original picture.
        if (!textured && cmd.count>6 && cmd.count%6==0 &&
            (st.bp[0x41]&0xfff)==0x4a9 && (st.bp[0x40]&31)==6 &&
            !camera.clip.l && camera.clip.r==w && !camera.clip.t && camera.clip.b==h) {
            auto col=batch.verts[batch.indices[cmd.first]].col[0];
            if (!(col[0]|col[1]|col[2])) {
                camera.span=w;
                camera.offset=0;
            }
        }
        return;
    }
    if (screen_effect(batch,cmd,st,textured)) {
        camera.span=w;
        camera.offset=0;
        return;
    }
    auto bp=st.bp;
    if (!textured || (bp[0x40]&31)!=6 ||
        camera.clip.l || camera.clip.r!=w || camera.clip.t || camera.clip.b!=h) return;
    // The two layers of a split-screen player badge at the starting grid
    // use the banner blend mode but belong at the outer corners.
    bool badge=(bp[0x41]&0xfff)==0x4b9 && image &&
        ((image->width==88 && image->height==48) || (image->width==64 && image->height==32));
    if ((bp[0x41]&0xfef)!=0x4ad && !badge) {
        // Intro text can be parked just outside the authored picture.
        // Keep it hidden while leaving the centred START banner intact.
        if ((bp[0x41]&0xfff)==0x4a9 && image && image->width<W/2) camera=view(st,false);
        return;
    }
    auto p=st.proj;
    float left=p[0]*batch.verts[batch.indices[cmd.first]].pos[0]+p[1],right=left;
    for (unsigned i=1;i<6;++i) {
        float x=p[0]*batch.verts[batch.indices[cmd.first+i]].pos[0]+p[1];
        left=min(left,x);
        right=max(right,x);
    }
    float centre=(left+right)*.5f;
    if (panel) {
        // Only the solid shade and row highlight fill the wider canvas.
        if (image && image->width==8 && image->height==8 && left<=-1 && right>=1) {
            camera.span=w;
            camera.offset=0;
        } else camera=view(st,false);
        return;
    }
    // The fourth view in a three-player race has a transparent frame
    // covering the lower-right quadrant. Its course logo is a separate draw.
    if (image && image->width==W/2 && image->height==H/2 &&
        fabsf(left)<.01f && fabsf(right-1.f)<.01f) {
        camera.span=w;
        camera.offset=0;
        camera.border=true;
        return;
    }
    if (fabsf(centre)>(badge ? .75f : .25f))
        camera.offset+=copysignf(original_w/6.f,centre);
}

// The assignment stays fixed through a run of draws, including the clear.
struct RowBands {
    int first, height, period;
    // First band intersecting [y, h), or a band past the end.
    int start(int y) const {
        int top=first;
        if (y>=top+height) top+=((y-top-height)/period+1)*period;
        return top;
    }
};

constexpr int strip_height=24;
constexpr unsigned min_draws=450, max_lanes=10;
static RowBands worker_rows(int lane,int lanes,int height,size_t draws) {
    // Race geometry clusters at the horizon. Interleave 24-row strips so
    // several workers share it. For simple frames and small framebuffers,
    // a single band per worker avoids repeating sprite setup.
    if (height>=1080 && draws>=min_draws) return {lane*strip_height,strip_height,lanes*strip_height};
    int top=height*lane/lanes;
    return {top,height*(lane+1)/lanes-top,height};
}

static int wrap(float u, int dim, unsigned mode) {
    if (!std::isfinite(u)) return 0;
    if (mode == 1) u -= floorf(u);
    if (mode == 2) u = 1.f - fabsf(u - 2.f*floorf(u*.5f) - 1.f);
    return min(int(clamp(u,0.f,1.f)*dim), dim-1);
}
static uint32_t sample(Sample s, const GpuVertex *const *v, float a, float b, float c) {
    if (!s.image) return 0xffffffff;
    const auto &t = *s.image;
    const float *u = v[0]->tex[s.coord], *r = v[1]->tex[s.coord], *q = v[2]->tex[s.coord];
    float div = u[2]*a + r[2]*b + q[2]*c;
    if (div == 0.f) div = 1.f;
    int x = wrap((u[0]*a+r[0]*b+q[0]*c)/div, t.width, s.mode&3);
    int y = wrap((u[1]*a+r[1]*b+q[1]*c)/div, t.height, (s.mode>>2)&3);
    return t.levels[0][y*t.width+x];
}
static uint32_t interpolate(const uint8_t *s, const uint8_t *t, const uint8_t *u,
                            float a, float b, float c) {
    uint32_t out=0;
    for (int i=0;i<4;++i)
        out |= uint32_t(clamp(s[i]*a + t[i]*b + u[i]*c + .5f,0.f,255.f)) << (8*i);
    return out;
}
static bool ztest(unsigned mode, float src, float dst) {
    if (!(mode&1)) return true;
    switch ((mode>>1)&7) {
        case 0: return false;
        case 1: return src<dst;
        case 2: return src==dst;
        case 3: return src<=dst;
        case 4: return src>dst;
        case 5: return src!=dst;
        case 6: return src>=dst;
        default: return true;
    }
}
static int factor(unsigned mode, int other, int sa, int da) {
    switch(mode&7) {
        case 0: return 0;
        case 1: return 255;
        case 2: return other;
        case 3: return 255-other;
        case 4: return sa;
        case 5: return 255-sa;
        case 6: return da;
        default: return 255-da;
    }
}
// Two independent 16-bit sums. Folding the high byte back in gives
// round(x / 255) exactly for every component in the range 0..65025.
static inline uint32_t mix_pairs(uint32_t src, uint32_t dst, unsigned alpha) {
    constexpr uint32_t m=0x00ff00ff;
    uint32_t v=(src&m)*alpha+(dst&m)*(255-alpha)+0x00800080;
    return ((v+((v>>8)&m))>>8)&m;
}
static inline uint32_t over(uint32_t s, uint32_t d, unsigned sa) {
    return mix_pairs(s,d,sa) | (mix_pairs(s>>8,d>>8,sa)<<8);
}
static inline uint32_t blend(uint32_t s, uint32_t d, unsigned mode) {
    unsigned mask = ((mode&8)?0xffffffu:0) | ((mode&16)?0xff000000u:0);
    if (!(mode&0x801)) return (s&mask)|(d&~mask);
    int sa=s>>24, da=d>>24;
    if ((mode&0xfe1)==0x4a1) {
        if (!sa) return d;
        uint32_t value=sa==255 ? s : over(s,d,sa);
        return (value&mask)|(d&~mask);
    }
    uint32_t out=0;
    for (int i=0;i<32;i+=8) {
        int a=(s>>i)&255, b=(d>>i)&255;
        int u=(mode&0x800) ? max(0,b-a) :
            min(255,(a*factor(mode>>8,b,sa,da)+b*factor(mode>>5,a,sa,da)+127)/255);
        out|=uint32_t(u)<<i;
    }
    return (out&mask)|(d&~mask);
}
static float edge(Point a, Point b, float x, float y) {
    return (b.x-a.x)*(y-a.y)-(b.y-a.y)*(x-a.x);
}
static bool inclusive(Point a, Point b) {
    return a.y>b.y || (a.y==b.y && a.x<b.x);
}
// JSystem clears depth with GXSetZTexture on an otherwise black quad. The
// texel controls depth independently of the TEV inputs used for colour.
static float z_texture(const uint32_t *bp, uint32_t t, float z) {
    unsigned value = t>>24;
    if ((bp[0xf5]&3)==1) value=value*256+(t&255);
    if ((bp[0xf5]&3)>=2) value=__builtin_bswap32(t)>>8;
    if (((bp[0xf5]>>2)&3)==1) value+=unsigned(clamp(z,0.f,16777215.f));
    return float((value+bp[0xf4])&0xffffff);
}
static void span(uint32_t *dst, int count, uint32_t src, unsigned bm) {
    unsigned mask=((bm&8)?0xffffffu:0) | ((bm&16)?0xff000000u:0);
    if (!mask) return;
    if (bm&0x801) {
#ifdef __AVX2__
        // Sun glare adds the same alpha-scaled colour to every pixel of
        // a full-screen quad. Scale once and saturate each byte separately.
        if (count>=8 && (bm&0xfe1)==0x421) {
            const auto tint=over(src,0,src>>24)&mask;
            if (!tint) return;
            auto add=_mm256_set1_epi32(tint);
            for (;count>=8;count-=8,dst+=8) {
                auto p=reinterpret_cast<__m256i*>(dst);
                _mm256_storeu_si256(p,_mm256_adds_epu8(_mm256_loadu_si256(p),add));
            }
        }
#endif
        // The split-screen shadow pass uses destination alpha. Exchanging
        // the inputs to over() gives the same factors and rounding.
        if ((bm&0xfe1)==0x7c1) {
            for (int i=0;i<count;i++) {
                uint32_t d=dst[i];
                dst[i]=(d&~mask)|(over(d,src,d>>24)&mask);
            }
            return;
        }
        if ((bm&0xfe1)!=0x4a1) {
            for (int i=0;i<count;i++) dst[i]=blend(src,dst[i],bm);
            return;
        }
        unsigned alpha=src>>24;
        if (!alpha) return;
        if (alpha<255) {
            for (int i=0;i<count;i++)
                dst[i]=(dst[i]&~mask)|(over(src,dst[i],alpha)&mask);
            return;
        }
    }
    if (mask==0xffffffffu) std::fill_n(dst,count,src);
    else for (int i=0;i<count;i++) dst[i]=(src&mask)|(dst[i]&~mask);
}

// Group identical nearest-neighbour samples in both directions. The movie
// uses three video planes and the race uses repeated full-screen depth
// masks. At 1440p one source texel can cover 40 destination pixels.
static bool sprite(const Batch& batch,const Cmd& cmd,const PixelState& st,Bounds box,View view,
                   const Sample *sampler,int stages,const Tev &tev,bool flat,uint32_t solid) {
    const auto *bp=st.bp;
    if (!st.proj[6] || cmd.count!=6 ||
        ((bp[0x40]&1) && (bp[0x40]&14)!=14)) return false;
    const auto &a=batch.verts[batch.indices[cmd.first]];
    auto p=st.proj, vp=st.viewport;
    int ox=(bp[0x59]&1023)*2, oy=((bp[0x59]>>10)&1023)*2;
    float x[6],y[6];
    const GpuVertex *vertices[6];
    for (int i=0;i<6;++i) {
        auto &b=batch.verts[batch.indices[cmd.first+i]];
        vertices[i]=&b;
        if (memcmp(b.col,a.col,sizeof b.col) || b.pos[2]!=a.pos[2]) return false;
        x[i]=view.x(vp[3]-ox+vp[0]*(p[0]*b.pos[0]+p[1]));
        y[i]=(vp[4]-oy+vp[1]*(p[2]*b.pos[1]+p[3]))*h/H;
        if (!(fabsf(x[i])<1e6f && fabsf(y[i])<1e6f)) return false;
    }
    auto left=std::min_element(x,x+6)-x, right=std::max_element(x,x+6)-x;
    auto top=std::min_element(y,y+6)-y, bottom=std::max_element(y,y+6)-y;
    unsigned masks[2]{};
    for (int i=0;i<6;++i) {
        if ((x[i]!=x[left] && x[i]!=x[right]) || (y[i]!=y[top] && y[i]!=y[bottom])) return false;
        masks[i/3]|=1u<<((x[i]==x[right])+2*(y[i]==y[bottom]));
    }
    unsigned common=masks[0]&masks[1];
    if ((masks[0]|masks[1])!=15 || (common!=6 && common!=9)) return false;
    unsigned cull=(bp[0]>>14)&3;
    if (cull) for (int i : {0,3}) {
        float area=(x[i+1]-x[i])*(y[i+2]-y[i])-(y[i+1]-y[i])*(x[i+2]-x[i]);
        if (cull & (area<0 ? 1u : 2u)) return false;
    }
    int x0=max(box.l,int(ceilf(x[left]-.5f))), x1=min(box.r,int(ceilf(x[right]-.5f)));
    int y0=max(box.t,int(ceilf(y[top]-.5f))), y1=min(box.b,int(ceilf(y[bottom]-.5f)));
    if (x0>=x1 || y0>=y1) return true;
    map_bounds(x0,x1,y0,y1);
    if (x0>=x1 || y0>=y1) return true;
    uint32_t tex[16],col0,col1;
    memcpy(&col0,a.col[0],4); memcpy(&col1,a.col[1],4);
    std::fill_n(tex,16,0xffffffff);
    uint32_t bm=bp[0x41];
    bool force_alpha=(bp[0x42]&0x100) && (bm&16) && (bp[0x43]&7)==1;
    auto write_span=[&](uint32_t *dst,int count,uint32_t value) {
        if (force_alpha && !(bm&0x801)) value=(value&0xffffff)|(bp[0x42]<<24);
        span(dst,count,value,bm);
        if (force_alpha && (bm&0x801))
            for (int k=0;k<count;k++) dst[k]=(dst[k]&0xffffff)|(bp[0x42]<<24);
    };
    float z=min(16777215.f,vp[5])+vp[2]*(p[4]*a.pos[2]+p[5]);
    if (bp[0xf5]&12) {
        const auto *img=sampler[stages-1].image;
        uint32_t texel=0xffffffff;
        if (img) {
            const auto &pixels=img->levels[0];
            if (pixels.size()>256 || !std::all_of(pixels.begin(),pixels.end(),
                        [&](uint32_t t){return t==pixels[0];})) return false;
            texel=pixels[0];
        }
        z=z_texture(bp,texel,z);
    }
    // A race often begins with a solid rectangle that repeats the pending
    // clear, including its depth. Either result of the alpha test is a no-op.
    if (visible_only && pending_clear.clear && &cmd==batch.cmds.data() &&
        flat && !(bm&0x801) && !force_alpha &&
        solid==__builtin_bswap32(pending_clear.clear_rgba) &&
        z==float(pending_clear.clear_z_value)) return true;
    // An alpha test can discard depth as well as colour.
    bool write_z=(bp[0x40]&17)==17;
    struct Plane {
        int slot;
        const uint32_t *pixels;
        int columns[max_width], rows[max_height];
    } planes[3];
    int active=0;
    // The race's three-stage screen effects sample the same grid. Validate
    // the coordinates and wrap modes before sharing one set of offsets.
    bool common_grid=stages==3 && sampler[0].image;
    for (int k=1;common_grid && k<3;++k) {
        const auto &s=sampler[k], &first=sampler[0];
        common_grid=s.image && s.coord==first.coord && !((s.mode^first.mode)&15) &&
                    s.image->width==first.image->width && s.image->height==first.image->height;
    }
    for (int k=0; !flat && k<stages; k++) {
        auto s=sampler[k];
        if (!s.image) continue;
        if (active==3) return false;
        auto &plane=planes[active++];
        plane.slot=k;
        plane.pixels=s.image->levels[0].data();
        if (common_grid && k) continue;
        const auto coord=s.coord;
        auto uv=[&](int j){return vertices[j]->tex[coord];};
        float u0=uv(left)[0],u1=uv(right)[0],v0=uv(top)[1],v1=uv(bottom)[1];
        for (int i=0;i<6;++i)
            if (uv(i)[2]!=1.f || uv(i)[0]!=(x[i]==x[left]?u0:u1) ||
                uv(i)[1]!=(y[i]==y[top]?v0:v1)) return false;
        float du=(u1-u0)/(x[right]-x[left]), dv=(v1-v0)/(y[bottom]-y[top]);
        for (int j=x0;j<x1;++j) {
            float u=u0+(sample_x(j)-x[left])*du;
            if (view.border) {
                // Keep rounded corners at their original size, extending
                // only the constant middle column of the spectator mask.
                float edge=u<.5f ? 0.f : 1.f;
                u=edge+(u-edge)*(4.f/3.f);
                u=edge==0.f ? min(u,.5f) : max(u,.5f);
            }
            plane.columns[j]=wrap(u,s.image->width,s.mode&3);
        }
        for (int i=y0;i<y1;++i)
            plane.rows[i]=wrap(v0+(sample_y(i)-y[top])*dv,s.image->height,(s.mode>>2)&3)*s.image->width;
    }
    if (!active) {
        if (!flat && !tev.shade(col0,col1,tex,solid)) return true;
        for (int y=y0;y<y1;y++) {
            if (write_z) std::fill_n(depth.data()+y*w+x0,x1-x0,z);
            write_span(color.data()+y*w+x0,x1-x0,solid);
        }
        return true;
    }
#ifdef __SSE2__
    // Shadow RGB comes from a constant register. Only sampled alpha can
    // change the result, even where the road texture varies every texel.
    const bool alpha_only=active==1 && tev.mode()==Tev::Program::Shadow;
#else
    const bool alpha_only=false;
#endif
    // A shared grid leaves the second plane's column scratch free for
    // the end of each horizontal run. Reuse the runs across rows.
    auto next=planes[1].columns;
    if (common_grid) for (int j=x0;j<x1;) {
        int end=j+1;
        while (end<x1 && planes[0].columns[end]==planes[0].columns[j]) ++end;
        next[j]=end;
        j=end;
    }
    int grids=common_grid ? 1 : active;
    for (int i=y0;i<y1;) {
        int bottom=i+1;
        for (;bottom<y1;bottom++) {
            int k=0;
            while (k<grids && planes[k].rows[bottom]==planes[k].rows[i]) ++k;
            if (k<grids) break;
        }
        for (int j=x0;j<x1;) {
            int end=x1;
            if (common_grid) {
                int at=planes[0].rows[i]+planes[0].columns[j];
                for (int k=0;k<3;++k) tex[k]=planes[k].pixels[at];
                end=next[j];
            } else for (int k=0;k<active;k++) {
                const auto &plane=planes[k];
                auto src=plane.pixels+plane.rows[i];
                uint32_t t=src[plane.columns[j]];
                tex[plane.slot]=t;
                int x=j+1;
                if (alpha_only) {
                    while (x<end && (src[plane.columns[x]]>>24)==(t>>24)) ++x;
                } else while (x<end && src[plane.columns[x]]==t) ++x;
                end=x;
            }
            if (tev.shade(col0,col1,tex,solid)) {
                for (int y=i;y<bottom;y++) {
                    if (write_z) std::fill_n(depth.data()+y*w+j,end-j,z);
                    write_span(color.data()+y*w+j,end-j,solid);
                }
            }
            j=end;
        }
        i=bottom;
    }
    return true;
}
// Clip before perspective division. Large road polygons frequently extend
// behind the camera, especially in the four views at the start of a race.
static int clip_near(const GpuVertex **v, GpuVertex *crossing, float plane) {
    const GpuVertex *in[]={v[0],v[1],v[2]};
    int size=0;
    for (int i=0;i<3;++i) {
        const auto &a=*in[i], &b=*in[(i+1)%3];
        bool inside=a.pos[2]<=plane;
        if (inside) v[size++]=&a;
        if (inside==(b.pos[2]<=plane)) continue;
        float t=(plane-a.pos[2])/(b.pos[2]-a.pos[2]);
        if (!std::isfinite(t)) return 0;
        auto lerp=[t](float x,float y){return x+(y-x)*t;};
        auto &p=*crossing++;
        for (int k=0;k<2;++k) {
            p.pos[k]=lerp(a.pos[k],b.pos[k]);
            for (int c=0;c<4;++c)
                p.col[k][c]=uint8_t(clamp(lerp(a.col[k][c],b.col[k][c])+.5f,0.f,255.f));
        }
        p.pos[2]=plane;
        for (int k=0;k<8;++k) for (int c=0;c<3;++c)
            p.tex[k][c]=lerp(a.tex[k][c],b.tex[k][c]);
        v[size++]=&p;
    }
    return size;
}
#include "wide.h"
struct Triangle {
    Point u[3];
    const GpuVertex *v[3];
    float area;
    Bounds box;
};

template<class Emit>
static void project(const Batch &batch, const Cmd &cmd, View view, Emit emit) {
    auto box=view.clip;
    const auto &st=batch.states[cmd.state];
    const auto *bp=st.bp;
    const float *p=st.proj, *vp=st.viewport;
    bool persp=p[6]==0;
    unsigned cull=(bp[0]>>14)&3;
    int ox=(bp[0x59]&1023)*2, oy=((bp[0x59]>>10)&1023)*2;
    float plane=-.01f;
    if (persp && !st.clip_disable && p[4]<1.f) plane=min(plane,p[5]/(1.f-p[4]));
    for (unsigned i=0; i+2<cmd.count; i+=3) {
        const GpuVertex *poly[4];
        for (unsigned j=0;j<3;++j) poly[j]=&batch.verts[batch.indices[cmd.first+i+j]];
        GpuVertex crossing[2];
        int count=3;
        if (persp && (poly[0]->pos[2]>plane || poly[1]->pos[2]>plane || poly[2]->pos[2]>plane))
            count=clip_near(poly,crossing,plane);
        for (int tri=2;tri<count;++tri) {
            Point u[3];
            const GpuVertex *v[3]={poly[0],poly[tri-1],poly[tri]};
            bool clipped=false;
            for (int j=0;j<3;++j) {
                const float *a=v[j]->pos;
                float z=persp ? a[2] : 1.f;
                if (persp && z>=-0.0001f) { clipped=true; break; }
                float iw=persp ? -1.f/z : 1.f;
                float x=view.x(vp[3]-ox+vp[0]*(p[0]*a[0]+p[1]*z)*iw);
                float y=(vp[4]-oy+vp[1]*(p[2]*a[1]+p[3]*z)*iw)*h/H;
                if (!(fabsf(x)<1e7f && fabsf(y)<1e7f)) {clipped=true; break;}
                u[j]={x,y,min(vp[5],16777215.f)+vp[2]*(p[4]*a[2]+p[5])*iw,iw};
            }
            if (clipped) continue;
            float area=edge(u[0],u[1],u[2].x,u[2].y);
            // EFB rows run downward. The OpenGL backend flips Y at presentation,
            // while this backend writes top-down rows directly.
            if (fabsf(area)<0.0001f || (cull & (area<0 ? 1u : 2u))) continue;
            if (area<0) { std::swap(u[1],u[2]); std::swap(v[1],v[2]); area=-area; }
            const auto [A,B,C]=u;
            int left=max(box.l,int(floorf(min({A.x,B.x,C.x}))));
            int right=min(box.r,int(ceilf(max({A.x,B.x,C.x}))));
            int top=max(box.t,int(floorf(min({A.y,B.y,C.y}))));
            int bottom=min(box.b,int(ceilf(max({A.y,B.y,C.y}))));
            if (right<=left || bottom<=top) continue;
            emit(u,v,area,Bounds{left,top,right,bottom},crossing);
        }
    }
}

// The feed thread projects the largest run of race geometry while the
// workers draw the preceding frame. Do not read texture or EFB state here.
// Each list preserves command and triangle order for one worker.
struct Prepared {
    size_t begin=0,end=0;
    struct List {
        struct Run { unsigned cmd, first, count; };
        std::vector<Run> runs;
        std::vector<unsigned> indices;
    };
    List list[max_lanes];
    std::vector<Triangle> triangles;
    std::deque<GpuVertex> clipped;

    void build(const Batch &batch,size_t first,size_t last,unsigned lanes) {
        const bool expanded=wide_scene(batch);
        begin=first;
        end=last;
        for (unsigned i=0;i<lanes;++i) {
            list[i].runs.clear();
            list[i].indices.clear();
        }
        triangles.clear();
        size_t used=0;
        for (unsigned i=first;i<last;++i) {
            auto &cmd=batch.cmds[i];
            if (cmd.prim || cmd.state>=batch.states.size()) continue;
            auto &st=batch.states[cmd.state];
            if (st.proj[6]) {
                for (unsigned k=0;k<lanes;++k) list[k].runs.push_back({i,0,0});
                continue;
            }
            auto camera=view(st,expanded);
            auto box=camera.clip;
            if (box.r<=box.l || box.b<=box.t) continue;
            project(batch,cmd,camera,[&](Point *u,const GpuVertex **v,float area,Bounds rect,GpuVertex *temp) {
                unsigned id=triangles.size();
                // Original vertices live in the batch. Intersections are
                // local to project(), so retain them at stable addresses.
                for (int j=0;j<3;++j) {
                    if (v[j]!=temp && v[j]!=temp+1) continue;
                    if (used==clipped.size()) clipped.emplace_back();
                    std::memcpy(&clipped[used],v[j],sizeof(GpuVertex));
                    v[j]=&clipped[used++];
                }
                triangles.push_back({{u[0],u[1],u[2]},{v[0],v[1],v[2]},area,rect});
                // A tall triangle goes to each worker at most once.
                unsigned start=rect.t/strip_height;
                unsigned limit=min(unsigned((rect.b+strip_height-1)/strip_height),start+lanes);
                for (unsigned row=start;row<limit;++row) {
                    auto &l=list[row%lanes];
                    if (l.runs.empty() || l.runs.back().cmd!=i)
                        l.runs.push_back({i,unsigned(l.indices.size()),0});
                    l.indices.push_back(id);
                    ++l.runs.back().count;
                }
            });
        }
    }
};

static void draw(const Batch& batch, const Cmd& cmd, RowBands bands,
                 const Prepared *plan=nullptr, const unsigned *ids=nullptr, unsigned count=0) {
    if (cmd.prim || cmd.state >= batch.states.size()) return;
    const auto &st=batch.states[cmd.state];
    const auto *bp=st.bp;
    bool persp=st.proj[6]==0;
    auto camera=view(st,scene_wide);
    auto &box=camera.clip;
    int begin=bands.start(box.t);
    if (box.r<=box.l || box.b<=box.t || begin>=box.b) return;
    unsigned zm=bp[0x40], bm=bp[0x41];
    const int n=1+((bp[0]>>10)&15);
    Tev tev(st);
    unsigned raster_mask=tev.rasters(), tex_mask=tev.textures();
    bool ztex=bp[0xf5]&12;
    if (ztex) tex_mask|=1u<<(n-1);
    Sample sampler[16]{};
    for (int k=0;k<n;++k) {
        if (!(tex_mask&(1u<<k))) continue;
        unsigned order=bp[0x28+k/2]>>(12*(k&1)), map=order&7;
        if (!(order&64)) continue;
        auto found=textures.find(st.tex_id[map]);
        if (found==textures.end()) continue;
        auto image=found->second.get();
        if (!image || !image->width || !image->height || image->levels.empty() ||
            image->levels[0].size()<size_t(image->width)*image->height) continue;
        unsigned coord=(order>>3)&7;
        sampler[k]={image,coord<st.num_texgens ? coord : 0,
                    bp[(map<4 ? 0x80 : 0x9c)+map]};
    }
    uint32_t tex[16]{}, solid=0;
    bool flat=tev.constant(solid);
    if (!persp && scene_wide)
        place_overlay(camera,batch,cmd,st,tex_mask && !flat,sampler[0].image,
                      size_t(&cmd-batch.cmds.data())>=panel_start);
    if (!persp && cmd.count==6) {
        bool handled=true;
        for (int y=begin;y<box.b;y+=bands.period) {
            Bounds clip{box.l,max(y,box.t),box.r,min(y+bands.height,box.b)};
            if (!sprite(batch,cmd,st,clip,camera,sampler,n,tev,flat,solid)) {
                handled=false;
                break;
            }
        }
        if (handled) return;
    }
#ifdef __AVX2__
    bool wide_ok=!(w&7) && !ztex && tev.has_wide() && !(raster_mask&~1u) &&
                 !(tex_mask&~7u) && wide::supports_blend(bm);
#endif
    auto shade=[&](const Point *u,const GpuVertex *const *v,float area,Bounds rect) {
        auto [left,top,right,bottom]=rect;
        const Point &A=u[0],&B=u[1],&C=u[2];
        for (int row=bands.start(top);row<bottom;row+=bands.period) {
            int x0=left,x1=right,y0=max(row,top),y1=min(row+bands.height,bottom);
            map_bounds(x0,x1,y0,y1);
            if (x1<=x0 || y1<=y0) continue;
#ifdef __AVX2__
            if (wide_ok && x1-x0>=6) {
                wide::triangle(v,u,sampler,tev,bp,{x0,y0,x1,y1},area);
                continue;
            }
#endif
            const float e0=inclusive(B,C)?0.f:1e-9f, e1=inclusive(C,A)?0.f:1e-9f,
                        e2=inclusive(A,B)?0.f:1e-9f;
            for (int y=y0;y<y1;++y) for (int x=x0;x<x1;++x) {
                float fx=sample_x(x), fy=sample_y(y);
                float a=edge(B,C,fx,fy), b=edge(C,A,fx,fy), c=edge(A,B,fx,fy);
                if (a<e0 || b<e1 || c<e2) continue;
                int at=y*w+x;
                float z=(a*A.z+b*B.z+c*C.z)/area;
                if (!ztex && !ztest(zm,z,depth[at])) continue;
                uint32_t result=solid;
                if (!flat || ztex) {
                    a*=A.iw; b*=B.iw; c*=C.iw;
                    float inv=1.f/(a+b+c);
                    a*=inv; b*=inv; c*=inv;
                    auto col=[&](int j) {return (raster_mask&(1u<<j)) ?
                        interpolate(v[0]->col[j],v[1]->col[j],v[2]->col[j],a,b,c) : 0;};
                    for (unsigned mask=tex_mask;mask;mask&=mask-1) {
                        unsigned k=__builtin_ctz(mask);
                        tex[k]=sample(sampler[k],v,a,b,c);
                    }
                    if (ztex) {
                        z=z_texture(bp,tex[n-1],z);
                        if (!ztest(zm,z,depth[at])) continue;
                    }
                    if (!flat && !tev.shade(col(0),col(1),tex,result)) continue;
                }
                if ((zm&17)==17) depth[at]=z;
                color[at]=blend(result,color[at],bm);
                if ((bp[0x42]&0x100) && (bm&16) && (bp[0x43]&7)==1)
                    color[at]=(color[at]&0xffffff)|(bp[0x42]<<24);
            }
        }
    };
    if (plan) {
        for (unsigned j=0;j<count;++j) {
            auto &t=plan->triangles[ids[j]];
            shade(t.u,t.v,t.area,t.box);
        }
    } else {
        project(batch,cmd,camera,[&](Point *u,const GpuVertex **v,float area,Bounds rect,GpuVertex *) {
            shade(u,v,area,rect);
        });
    }
}

// Split on horizontal bands so depth, blending and draw order remain exact
// within each pixel. Synchronize before any copy or texture lifetime change.
static struct Work {
    std::mutex mutex;
    std::condition_variable wake, done;
    const Batch *batch;
    const Prepared *plan;
    size_t first,last;
    uint32_t *output;
    int stride;
    post::Settings filters;
    unsigned generation, pending, lanes=1;
    bool stop;
    // Include the caller. Limit parallelism at smaller render sizes.
    pthread_t thread[max_lanes-1];
    void render(unsigned lane) const {
        if (output) {
            int y0=output_h*lane/lanes,y1=output_h*(lane+1)/lanes;
            if (filters.enabled()) filter_rows(output,stride,y0,y1,filters);
            else present_rows(output,stride,y0,y1);
            return;
        }
        // Texture copies split the geometry into runs. The short sky and
        // particle runs still need the same load distribution as the road.
        const auto bands=worker_rows(lane,lanes,h,batch->cmds.size());
        // Clear once per batch, never between draws that feed a texture copy.
        if (visible_only && pending_clear.clear && first==0) {
            auto rgba=__builtin_bswap32(pending_clear.clear_rgba);
            float z=float(pending_clear.clear_z_value);
            for (int row=bands.first;row<h;row+=bands.period) {
                int end=rows.lower[min(row+bands.height,h)];
                for (int y=rows.lower[row];y<end;++y) {
                    std::fill_n(color.data()+y*w,columns.lower.back(),rgba);
                    std::fill_n(depth.data()+y*w,columns.lower.back(),z);
                }
            }
        }
        if (plan && first==plan->begin && last==plan->end) {
            const auto &l=plan->list[lane];
            for (auto r:l.runs) {
                if (r.count) draw(*batch,batch->cmds[r.cmd],bands,plan,l.indices.data()+r.first,r.count);
                else draw(*batch,batch->cmds[r.cmd],bands);
            }
        } else for (size_t i=first;i<last;++i)
            draw(*batch,batch->cmds[i],bands);
    }
} work;
static void *worker(void *arg) {
    unsigned generation=0;
    std::unique_lock lk(work.mutex);
    while (true) {
        work.wake.wait(lk,[&]{return work.stop || generation!=work.generation;});
        if (work.stop) return nullptr;
        generation=work.generation;
        lk.unlock();
        work.render((uintptr_t)arg);
        lk.lock();
        if (--work.pending==0) work.done.notify_one();
    }
}
static void start_workers() {
    const unsigned limit=h<1080 ? 5 : h==1080 ? 7 : max_lanes;
    for (auto &tid:work.thread) {
        if (work.lanes>=limit) break;
        if (pthread_create(&tid,nullptr,worker,(void*)(uintptr_t)work.lanes)) break;
        ++work.lanes;
    }
}
void shutdown() {
    {
        std::lock_guard lk(work.mutex);
        work.stop=true;
        work.wake.notify_all();
    }
    for (unsigned i=1;i<work.lanes;++i) pthread_join(work.thread[i-1],nullptr);
}
void prepare(const Batch &batch, std::shared_ptr<Prepared> &slot) {
    // The renderer configuration stays fixed until the feed thread exits.
    // Smaller workloads use immediate projection. Keep scratch memory
    // bounded even for an exceptionally large command stream.
    size_t begin=0,count=0;
    if (h>=1080 && batch.cmds.size()>=min_draws && batch.indices.size()<=3*160000) {
        for (size_t i=0;i<batch.cmds.size();) {
            size_t first=i;
            while (i<batch.cmds.size() && batch.cmds[i].type==CmdType::Draw) ++i;
            if (i-first>count) { begin=first; count=i-first; }
            ++i;
        }
    }
    if (count<min_draws) {
        if (slot) slot->begin=slot->end=0;
        return;
    }
    if (!slot) slot=std::make_shared<Prepared>();
    slot->build(batch,begin,begin+count,work.lanes);
}

static void dispatch(const Batch *batch,size_t first,size_t last,uint32_t *output,int stride,
                     const Prepared *plan=nullptr,post::Settings filters={}) {
    std::unique_lock lk(work.mutex);
    work.batch=batch; work.first=first; work.last=last;
    work.output=output; work.stride=stride; work.plan=plan;
    work.filters=filters;
    work.pending=work.lanes-1;
    ++work.generation;
    work.wake.notify_all();
    lk.unlock();
    work.render(0);
    lk.lock();
    work.done.wait(lk,[]{return !work.pending;});
}
bool present(uint32_t *out,int stride,post::Settings filters) {
    // The compiler already vectorizes a contiguous row. Avoid the worker
    // handoff there and split only the costlier indexed conversions.
    if (!filters.enabled() && (w==output_w || (front_visible && columns.lower.back()==output_w))) {
        present_rows(out,stride,0,output_h);
        return front_wide;
    }
    // Convert independent rows in parallel, including the side bars.
    // Returning only after the barrier lets the UI draw over any row.
    dispatch(nullptr,0,0,out,stride,nullptr,filters);
    return front_wide;
}
static Bounds copy_bounds(const EfbCopyCmd& cc) {
    int span=(cc.to_xfb || scene_wide) ? w : original_w;
    int pad=(w-span)/2;
    auto sx=[&](unsigned x) {return pad+min(span,int(x)*span/W);};
    return {sx(cc.src_x),min(h,int(cc.src_y)*h/H),
            sx(cc.src_x+cc.src_w),min(h,int(cc.src_y+cc.src_h)*h/H)};
}
static bool texture_copy(const EfbCopyCmd& cc) {
    return !cc.to_xfb && cc.dst_w && cc.dst_h && cc.dst_w<=1024 && cc.dst_h<=1024;
}
static void copy(const EfbCopyCmd& cc,const EfbCopyCmd *previous=nullptr) {
    auto [x0,y0,x1,y1]=copy_bounds(cc);
    if (x1<=x0 || y1<=y0) return;
    if (texture_copy(cc)) {
        // This backend currently samples RGBA for both colour and depth
        // requests. An adjacent matching read without a clear therefore
        // has the same immutable pixels. Keep the texture IDs independent.
        if (previous && !previous->clear && !cc.clear && !previous->to_xfb &&
            previous->src_x==cc.src_x && previous->src_y==cc.src_y &&
            previous->src_w==cc.src_w && previous->src_h==cc.src_h &&
            previous->dst_w==cc.dst_w && previous->dst_h==cc.dst_h) {
            auto found=textures.find(previous->tex_id);
            if (found!=textures.end()) {
                auto image=std::make_shared<TexData>(*found->second);
                image->id=cc.tex_id;
                textures[cc.tex_id]=image;
                copies[cc.tex_id]=frame;
                return;
            }
        }
        auto image=std::make_shared<TexData>();
        image->id=cc.tex_id; image->width=cc.dst_w; image->height=cc.dst_h;
        auto &pixels=image->levels.emplace_back(cc.dst_w*cc.dst_h);
        int offsets[1024];
        for (unsigned x=0;x<cc.dst_w;++x) {
            int original=x0+x*(x1-x0)/cc.dst_w;
            offsets[x]=visible_only ? columns.lower[original] : original;
        }
        for (unsigned y=0;y<cc.dst_h;++y) {
            int original=y0+y*(y1-y0)/cc.dst_h;
            auto src=color.data()+(visible_only ? rows.lower[original] : original)*w;
            for (unsigned x=0;x<cc.dst_w;++x) pixels[y*cc.dst_w+x]=src[offsets[x]];
        }
        textures[cc.tex_id]=image;
        copies[cc.tex_id]=frame;
    }
    if (!cc.clear) return;
    unsigned rgba=__builtin_bswap32(cc.clear_rgba);
    for (int y=y0;y<y1;++y) {
        if (cc.clear_color) std::fill(color.begin()+w*y+x0,color.begin()+w*y+x1,rgba);
        if (cc.clear_z) std::fill(depth.begin()+w*y+x0,depth.begin()+w*y+x1,float(cc.clear_z_value));
    }
}

static bool clears_buffer(const Cmd &cmd) {
    const auto &cc=cmd.copy;
    return cmd.type==CmdType::EfbCopy && cc.to_xfb && cc.clear &&
           cc.clear_color && cc.clear_z && !cc.src_x && !cc.src_y &&
           cc.src_w==W && cc.src_h==H;
}
static bool compact_frame(const Batch &b) {
    size_t count=b.cmds.size();
    if (h<=output_h || !clean || count<3 || !clears_buffer(b.cmds.back()) ||
        b.cmds[count-2].type!=CmdType::Present || b.cmds.front().type!=CmdType::Draw) return false;
    for (size_t i=0;i<count-2;i++) {
        const auto &c=b.cmds[i];
        if (c.type==CmdType::Draw) continue;
        if (c.type!=CmdType::EfbCopy || c.copy.clear || !texture_copy(c.copy)) return false;
    }
    return true;
}
static void plan_samples(const Batch &b) {
    columns.needed=columns.base;
    rows.needed=rows.base;
    for (size_t i=0;i+2<b.cmds.size();++i) {
        const auto &cmd=b.cmds[i];
        if (cmd.type!=CmdType::EfbCopy) continue;
        const auto &cc=cmd.copy;
        auto [l,t,r,bottom]=copy_bounds(cc);
        if (r<=l || bottom<=t) continue;
        columns.include(l,r,cc.dst_w);
        rows.include(t,bottom,cc.dst_h);
    }
    columns.finish();
    rows.finish();
}
bool submit(const Batch& b, bool render, const Prepared *plan) {
    for (auto &texture:b.new_textures) textures[texture->id]=texture;
    bool shown=false;
    scene_wide=wide_scene(b);
    panel_start=render && scene_wide ? results_start(b) : b.cmds.size();
    visible_only=render && compact_frame(b);
    if (visible_only) plan_samples(b);
    if (render && !b.cmds.empty()) {
        // A readback, partial update or other non-compact frame must
        // start with every sample of the original high-resolution EFB.
        if (pending_clear.clear && !visible_only) {
            copy(pending_clear);
            pending_clear={};
        }
        clean=clears_buffer(b.cmds.back());
    }
    if (render) for (size_t i=0;i<b.cmds.size();) {
        auto &cmd=b.cmds[i++];
        switch(cmd.type) {
            case CmdType::Draw: {
                size_t first=i-1;
                while (i<b.cmds.size() && b.cmds[i].type==CmdType::Draw) ++i;
                dispatch(&b,first,i,nullptr,0,plan);
                break;
            }
            case CmdType::Present:
                front_visible=visible_only;
                front_wide=scene_wide;
                front_panel=panel_start<i;
                if (cmd.copy.clear && cmd.copy.clear_color && !cmd.copy.src_x && !cmd.copy.src_y &&
                    cmd.copy.src_w==W && cmd.copy.src_h==H) front.swap(color);
                else front=color;
                shown=true;
                break;
            case CmdType::EfbCopy:
                // Only the final, whole-screen clear after presentation
                // can be deferred. The next batch determines its extent.
                if (visible_only && i==b.cmds.size()) pending_clear=cmd.copy;
                else copy(cmd.copy,i>1 && b.cmds[i-2].type==CmdType::EfbCopy
                                   ? &b.cmds[i-2].copy : nullptr);
                break;
        }
    }
    for (auto id:b.dead_textures) textures.erase(id);
    ++frame;
    for (auto it=copies.begin();it!=copies.end();) {
        if (frame-it->second>120) { textures.erase(it->first); it=copies.erase(it); }
        else ++it;
    }
    return shown;
}
}
