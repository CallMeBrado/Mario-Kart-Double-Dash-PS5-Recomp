// SPDX-License-Identifier: GPL-3.0-or-later
#include "prompts.h"
#include "prompt_lines.h"
#include "tuning_runtime.h"
#include "gx/render.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <initializer_list>
#include <unordered_map>

namespace prompts {
namespace {
// Keep the message offsets, formatting codes and adjacent strings intact.
template<size_t N, size_t M, size_t K, size_t L>
void replace(uint8_t *p,int style,const char (&original)[N],const char (&ps)[M],
             const char (&xbox)[K],const char (&gc)[L]) {
    static_assert(M<=N && K<=N && L<=N);
    if (std::memcmp(p,original,N) && std::memcmp(p,ps,M) &&
        std::memcmp(p,xbox,K) && std::memcmp(p,gc,L)) return;
    std::memset(p,0,N);
    std::memcpy(p,style==STYLE_PS ? ps : style==STYLE_XBOX ? xbox : gc,
                style==STYLE_PS ? M : style==STYLE_XBOX ? K : L);
}

enum Key { Cross, Circle, Square, Triangle, R1, L2, R2, LeftStick, Title, Lan,
           L1, L3, R3, Options, Up, Right, Down, Left, RightStick };
Key mapped(Key original,uint64_t word) {
    static constexpr Key keys[]={Cross,L3,R3,Options,Up,Right,Down,Left,L2,R2,L1,R1,Triangle,Circle,Cross,Square};
    if (original==LeftStick) return word&(1ULL<<62) ? RightStick : LeftStick;
    return original<=R2 ? keys[bound_key(word,unsigned(original))] : original;
}
struct Sprite { uint64_t hash; unsigned w,h; Key key; };
// Content IDs are shared by the different character, map and course menus.
// Match the game's decoded art, never a texture slot or an arbitrary letter.
constexpr Sprite sprites[]={
    {0xd9bf097d38c295b5ULL,32,32,Cross},
    {0xaad5c47d89e3fd81ULL,32,32,Circle}, // pause and records
    {0x52e2f3afc32fb006ULL,32,32,Circle}, // LAN
    {0xd07d86fd5a2d2b09ULL,32,48,Square},
    {0xbd09c3df819e925aULL,48,32,Triangle},
    {0xa3e9ddaa009beb18ULL,32,32,L2},
    {0x69c702d3480880d3ULL,32,32,R2},
    {0x96226dd7b9b749cdULL,32,32,LeftStick}, // STEER
    {0x64561adcd05c046fULL,64,64,R1}, // SWITCH
    {0x2817b7fcbac14b88ULL,480,40,Title},
    {0x8a875cde7d925d63ULL,608,48,Lan},
};

struct Point { float x,y; };
float length(float x,float y) { return std::sqrt(x*x+y*y); }
float saturate(float v) { return std::clamp(v,0.f,1.f); }
float segment(float x,float y,Point a,Point b) {
    float dx=b.x-a.x, dy=b.y-a.y;
    x-=a.x;
    y-=a.y;
    float t=saturate((x*dx+y*dy)/(dx*dx+dy*dy));
    return length(x-dx*t,y-dy*t);
}

using Path=std::initializer_list<Point>;
float stroke(float x,float y,Path points) {
    float d=100;
    for (auto p=points.begin()+1;p!=points.end();++p)
        d=std::min(d,segment(x,y,p[-1],*p));
    return d;
}

// These are rendered once per texture variant. The game's own material
// supplies the tint and animation, so the markings use coverage alone.
float letter(char ch,float x,float y) {
    switch (ch) {
    case 'A':return std::min(stroke(x,y,{{-5,6},{0,-6},{5,6}}),segment(x,y,{-3,1},{3,1}));
    case 'B':return std::min(stroke(x,y,{{-4,6},{-4,-6},{2,-6},{4,-4},{4,-2},{2,0},{-4,0}}),
                             stroke(x,y,{{2,0},{4,2},{4,4},{2,6},{-4,6}}));
    case 'X':return segment(std::abs(x),std::abs(y),{0,0},{5,6});
    case 'Y':return std::min(segment(std::abs(x),y,{0,0},{5,-6}),segment(x,y,{0,0},{0,6}));
    case 'Z':return stroke(x,y,{{-5,-6},{5,-6},{-5,6},{5,6}});
    case 'L':return stroke(x,y,{{-4,-6},{-4,6},{4,6}});
    case 'R':return std::min(stroke(x,y,{{-4,6},{-4,-6},{2,-6},{4,-4},{4,-1},{2,1},{-4,1}}),
                             segment(x,y,{0,1},{5,6}));
    case 'T':return std::min(segment(x,y,{-5,-6},{5,-6}),segment(x,y,{0,-6},{0,6}));
    case 'S':return stroke(x,y,{{4,-6},{-2,-6},{-4,-4},{-4,-2},{-2,0},{2,0},{4,2},{4,4},{2,6},{-4,6}});
    case 'M':return stroke(x,y,{{-5,6},{-5,-6},{0,1},{5,-6},{5,6}});
    case 'E':return std::min(stroke(x,y,{{4,-6},{-4,-6},{-4,6},{4,6}}),segment(x,y,{-4,0},{3,0}));
    case 'N':return stroke(x,y,{{-4,6},{-4,-6},{4,6},{4,-6}});
    case 'U':return stroke(x,y,{{-4,-6},{-4,4},{-2,6},{2,6},{4,4},{4,-6}});
    default:return 100;
    }
}

float marking(Key key,float x,float y,int style) {
    const float u=std::abs(x),v=std::abs(y);
    if (style && key<=Triangle) return letter("ABXY"[key],x*.86f,y*.86f)-1.35f;
    if (style==STYLE_GC && (key==R1 || key==L2 || key==R2))
        return letter(key==R1 ? 'Z' : key==L2 ? 'L' : 'R',x,y)-1.35f;
    if (style==STYLE_XBOX && (key==L1 || key==R1 || key==L2 || key==R2 || key==L3 || key==R3)) {
        char a=key==L1 || key==L2 || key==L3 ? 'L' : 'R';
        char b=key==L2 || key==R2 ? 'T' : key==L3 || key==R3 ? 'S' : 'B';
        return std::min(letter(a,(x+5.5f)*1.3f,y),letter(b,(x-5.5f)*1.3f,y))-1.2f;
    }
    switch (key) {
    case Cross: return segment(u,v,{0,0},{5.7f,5.7f})-1.65f;
    case Circle: return std::abs(length(x,y)-7)-1.5f;
    case Square: return std::abs(std::max(u,v)-6.4f)-1.45f;
    case Triangle: return stroke(u,y,{{0,-8},{8,6},{0,6}})-1.45f;
    case LeftStick: return stroke(x,y,{{-3,-6},{-3,6},{4,6}})-1.65f;
    case RightStick: return stroke(x,y,{{-4,6},{-4,-6},{2,-6},{5,-3},{5,0},{2,2},{-4,2},{0,2},{5,6}})-1.5f;
    case Up: case Down: case Left: case Right: {
        if (key==Left || key==Right) std::swap(x,y);
        if (key==Down || key==Right) y=-y;
        return std::min(segment(x,y,{0,-7},{0,7}),segment(std::abs(x),y,{0,-7},{6,-1}))-1.6f;
    }
    case Options: return std::max(u-7.f,std::min(v,std::abs(v-5.f))-1.2f);
    case L1: case L3: case R3: case L2: case R2: case R1: {
        float letter=key==L2 || key==L1 || key==L3 ? stroke(x,y,{{-7,-5.5f},{-7,5.5f},{-1,5.5f}}) :
            stroke(x,y,{{-8,5.5f},{-8,-5.5f},{-3,-5.5f},{-1,-3.5f},{-1,-1},
                        {-3,1},{-8,1},{-5,1},{-1,5.5f}});
        float digit=key==R1 || key==L1 ? stroke(x,y,{{3,-3},{6,-5.5f},{6,5.5f}}) :
            key==L3 || key==R3 ? stroke(x,y,{{3,-5.5f},{8,-5.5f},{9,-3},{7,0},{4,0},{7,0},{9,3},{8,5.5f},{3,5.5f}}) :
            stroke(x,y,{{2.5f,-4},{4,-5.5f},{7,-5.5f},{9,-3.5f},{9,-2},
                        {2.5f,4},{2.5f,5.5f},{9,5.5f}});
        return std::min(letter,digit)-1.35f;
    }
    default: return 100;
    }
}

uint32_t gray(float value,float alpha) {
    return uint32_t(value+.5f)*0x010101u | (uint32_t(alpha*255+.5f)<<24);
}

uint32_t button(Key key,float x,float y,float scale,int style) {
    float d=length(x,y)-15.75f;
    if (key==L2 || key==R2 || key==R1 || key==L1) {
        float u=std::abs(x)-10.5f,v=std::abs(y)-6;
        d=length(std::max(0.f,u),std::max(0.f,v))+std::min(0.f,std::max(u,v))-5.25f;
    }
    if (d>=.5f/scale) return 0;
    float rim=saturate(.5f+(1-std::abs(d+2.1f))*scale);
    float ink=saturate(.5f-marking(key,x,y,style)*scale);
    float tint=d>-2 ? 12 : 43-y*1.45f;
    return gray(std::max(tint+(225-tint)*rim,255*ink),saturate(.5f-d*scale));
}

// Vector lettering for the pulsing title prompt. The title's own material
// turns intensity into its animated fill and outline colours.
float polygon(float x,float y,Path path) {
    Point a=*(path.end()-1);
    float d=100;
    bool inside=false;
    for (Point b:path) {
        if ((a.y>y)!=(b.y>y) && x<a.x+(y-a.y)*(b.x-a.x)/(b.y-a.y)) inside=!inside;
        d=std::min(d,segment(x,y,a,b));
        a=b;
    }
    return inside ? -d : d;
}
void title(gx::TexData &out,int scale,int style) {
    auto &pixels=out.levels[0];
    auto draw=[&](int left,Path outline,Path hole=Path{}) {
        for (int j=0;j<int(out.height);++j) for (int i=-6*scale;i<34*scale;++i) {
            float x=(i+.5f)/scale, y=(j+.5f)/scale-6;
            float d=polygon(x,y,outline);
            if (hole.size()) d=std::max(d,-polygon(x,y,hole));
            float alpha=saturate(.5f+(5-d)*scale);
            auto &dst=pixels[j*out.width+(left*scale+i)];
            dst=gray(std::max(float(dst&255),255*saturate(.5f-d*scale)),
                     std::max(float(dst>>24)/255,alpha));
        }
    };
    auto p=[&](int x) { draw(x,{{0,5},{8,0},{10,2},{18,0},{25,6},{25,14},{18,20},
                                {12,20},{12,28},{3,28},{3,13}},{{10,9},{14,7},{17,10},{14,14},{10,14}}); };
    auto s=[&](int x) { draw(x,{{0,11},{10,0},{20,0},{27,7},{21,11},{15,7},{11,10},
                                {22,13},{27,20},{20,28},{10,28},{0,22},{8,16},{14,22},
                                {17,19},{13,16}}); };
    auto o=[&](int x) { draw(x,{{0,8},{9,0},{20,0},{27,8},{26,21},{18,28},{7,27},{1,20}},
                               {{9,11},{14,7},{18,11},{18,17},{14,20},{9,17}}); };
    p(64);
    draw(93,{{0,6},{18,1},{25,7},{25,13},{18,19},{26,23},{24,28},{16,28},{10,23},
             {10,28},{1,28}},{{9,9},{15,11},{16,14},{13,17},{9,16}});
    draw(123,{{0,7},{25,3},{25,12},{11,13},{20,14},{20,18},{11,20},{24,21},{24,28},{2,28}});
    s(151);
    s(181);
    if (style) {
        const char *word=style==STYLE_XBOX ? "MENU" : "START";
        int count=int(std::strlen(word)),step=style==STYLE_XBOX ? 40 : 35;
        for (int j=0;j<int(out.height);++j) for (int i=212*scale;i<424*scale;++i) {
            float x=(i+.5f)/scale-318, y=(j+.5f)/scale-20;
            int k=std::clamp(int((x+count*step*.5f)/step),0,count-1);
            float d=letter(word[k],(x-(k-(count-1)*.5f)*step)/2.25f,y/1.8f)-1.7f;
            pixels[j*out.width+i]=gray(255*saturate(.5f-d*scale),saturate(.5f+(2.4f-d)*scale));
        }
        return;
    }
    o(224);
    p(255);
    draw(285,{{1,1},{25,1},{25,7},{17,9},{17,28},{6,28},{9,10},{0,12}});
    draw(315,{{1,2},{12,0},{11,28},{0,28}});
    o(331);
    draw(362,{{0,4},{8,0},{18,13},{18,2},{27,0},{26,26},{18,28},{9,16},{10,28},{1,28}});
    s(393);
}

void render(const gx::TexData &src,gx::TexData &out,Key original,Key key,int scale,int style) {
    // LAN has a single baked instruction. Keep its original PRESS and TO
    // ENTER lettering on either side of the new Cross icon.
    if (key==Lan) scale=1;
    out.width=src.width*scale;
    out.height=src.height*scale;
    auto &pixels=out.levels.emplace_back(out.width*out.height);
    if (key==Title) return title(out,scale,style);
    const float size=scale*(original==R1 ? 1.4f : key==Lan ? 1.45f : 1.f);
    for (unsigned y=0;y<out.height;++y) for (unsigned x=0;x<out.width;++x) {
        auto &pixel=pixels[y*out.width+x];
        if (key==Lan && (x<256 || x>=304)) {
            if (x>=142 && x<247) pixel=src.levels[0][y*608+x-89];
            if (x>=314 && x<469) pixel=src.levels[0][y*608+x+82];
            continue;
        }
        pixel=button(key==Lan ? Cross : key,(x+.5f-(key==Lan ? 280 : out.width/2))/size,
                     (y+.5f-out.height/2)/size,size,style);
    }
}
}

void patch_messages(uint8_t *base) {
    int style=tuning::glyphs.load(std::memory_order_relaxed);
    for (int offset:{0x73a,0x968}) replace(base+offset,style,"press the A Button.","press Cross.","press A.","press A.");
    // Keep the confirmation short and distinguish V from the lowercase y.
    replace(base+0xcf3,style,"Saving complete.","SAVE COMPLETE.","SAVE COMPLETE.","SAVE COMPLETE.");
    replace(base+0x1c9d,style,"Press START / PAUSE\nto begin play with this number.",
            "Press Options\nto begin play with this number.","Press Menu\nto begin play with this number.",
            "Press Start\nto begin play with this number.");
}

void label_controller(gx::TexData &out,int style) {
    if (!style) return;
    // The supplied art is cropped to 816 x 576, then scaled per texture.
    const float scale=out.width/408.f;
    for (const auto &p : {Point{323,119},Point{351,91},Point{295,91},Point{323,63}}) {
        const Key key=p.x<310 ? Square : p.x>340 ? Circle : p.y<80 ? Triangle : Cross;
        for (int y=int((p.y-16)*scale);y<(p.y+16)*scale;y++)
            for (int x=int((p.x-16)*scale);x<(p.x+16)*scale;x++) {
                auto color=button(key,(x+.5f)/scale-p.x,(y+.5f)/scale-p.y,scale,style);
                if (color>>24>=128) out.levels[0][y*out.width+x]=color|0xff000000;
            }
    }
}

bool is_diagram(const gx::TexData &t) {
    return t.width==176 && t.height==128 && t.hash==0xa3b625e5d8f95423ULL;
}

bool is_button(const gx::TexData &t) {
    for (const auto &s:sprites)
        if (t.hash==s.hash && t.width==s.w && t.height==s.h) return true;
    return false;
}

void apply(gx::Batch &batch,int height) {
    // Only the receiver (or the synchronous fallback) consumes batches.
    static Guides guides;
    const auto slot=tuning::guide_player.load(std::memory_order_relaxed);
    const auto word=tuning::bindings[slot].load(std::memory_order_relaxed);
    const int style=tuning::glyphs.load(std::memory_order_relaxed);
    const bool guide=guides.apply(batch,word);
    tuning::pause_guide.store(guide,std::memory_order_relaxed);
    const auto active=guide ? word : tuning::driving.load(std::memory_order_relaxed)
        ? tuning::bindings[0].load(std::memory_order_relaxed) : 0;
    struct Cached { const Sprite *sprite; Key face; int style; std::shared_ptr<gx::TexData> lan; };
    static std::unordered_map<uint32_t,Cached> live;
    static uint64_t previous;
    static int previous_style;
    auto redraw=[&](const gx::TexData &source,Key original,Key face) {
        auto out=std::make_shared<gx::TexData>();
        out->id=source.id;
        out->hash=source.hash;
        render(source,*out,original,face,std::clamp((height+447)/448,2,5),style);
        return out;
    };
    for (auto &tex:batch.new_textures) {
        live.erase(tex->id);
        for (const auto &s:sprites) {
            if (tex->hash!=s.hash || tex->width!=s.w || tex->height!=s.h) continue;
            if (tex->levels.empty() || tex->levels.front().size()!=s.w*s.h) break;
            const Key face=mapped(s.key,active);
            live[tex->id]={&s,face,style,s.key==Lan ? tex : nullptr};
            tex=redraw(*tex,s.key,face);
            break;
        }
    }
    // GX retains an ID across settings changes and across scenes. Replace
    // just the affected faces in the receiver's texture stream.
    if (active!=previous || style!=previous_style) for (auto &[id,entry]:live) {
        const Sprite &s=*entry.sprite;
        Key face=mapped(s.key,active);
        if (entry.face==face && entry.style==style) continue;
        gx::TexData src{};
        src.id=id; src.hash=s.hash; src.width=s.w; src.height=s.h;
        batch.new_textures.push_back(redraw(entry.lan ? *entry.lan : src,s.key,face));
        entry.face=face;
        entry.style=style;
    }
    previous=active;
    previous_style=style;
    for (auto id:batch.dead_textures) live.erase(id);
}
}
