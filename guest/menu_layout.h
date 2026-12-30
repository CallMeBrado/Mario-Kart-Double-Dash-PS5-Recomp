// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "gx/render.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>

namespace menus {
// Menu space is 608 x 448. Keep the original pixels-per-unit in both
// directions. A 16:9 scanout reveals 101 1/3 extra units on each side.
// The small overscan covers rounding at 448p and padded software widths.
constexpr int margin=104, width=608, height=448;
constexpr uint64_t white=0xe2174af050c83512ULL, stars=0xa0fb918274d0bf71ULL,
    checks=0xe7756c73e2763fa5ULL, title=0xc7721053fd6bd8f2ULL,
    ribbon=0x5802e9de23e387adULL, shine=0xa1480210b7c0b0a2ULL,
    ring=0xc93500b965ecb22cULL, controller=0x6933dcd797b31557ULL,
    grid=0xbc47da4e01288e19ULL, preview=0x4814a75e5600bdbcULL,
    card=0x61088ae636004e6bULL, medals=0x24beea86b5393330ULL,
    clear=0x331563c5044d67d4ULL, press_start=0x2817b7fcbac14b88ULL,
    start_game=0xe5ec255f52e85861ULL;
// The hidden header atlas is also drawn off screen. Only the texture
// immediately following the checker band identifies the active page.
constexpr uint64_t mode_page=0xc93505f7e1ad04aeULL, lineup_page=0x1791673b4c333d9eULL,
    battle_page=0xe114ecd1bc079479ULL, stage_page=0x840db432a4ee74f1ULL,
    records_page=0xd8a42b3d497623d5ULL, options_page=0xf524f581dd96f75bULL;

inline bool menu_image(uint64_t hash) {
    switch (hash) {
    case white: case stars: case checks: case title: case ribbon: case shine:
    case ring: case controller: case grid: case preview: case card: case medals:
    case clear: case press_start: case start_game: case mode_page: case lineup_page:
    case battle_page: case stage_page: case records_page: case options_page: return true;
    default: return false;
    }
}

struct Rect {
    float l,t,r,b;
    float mid() const { return (l+r)*.5f; }
    bool screen() const { return l<=0 && t<=0 && r>=width && b>=height; }
};

// All edits are made on the receiver's private batch before either renderer
// prepares its draw lists. Never edit cached textures or a guest resource.
class Layout {
    std::unordered_map<uint32_t,uint64_t> images;
    uint64_t hash(const gx::PixelState &s) const {
        if (!s.num_texgens || !(s.bp[0x28]&64)) return 0;
        auto it=images.find(s.tex_id[s.bp[0x28]&7]);
        return it==images.end() ? 0 : it->second;
    }
    static bool pane(const gx::Batch &b,const gx::Cmd &c,bool scroll=false) {
        if (c.type!=gx::CmdType::Draw || c.prim || !c.vcount || c.state>=b.states.size() ||
            size_t(c.vfirst)+c.vcount>b.verts.size()) return false;
        const auto &s=b.states[c.state];
        if (!s.proj[6] || s.tex_is_efb[s.bp[0x28]&7]) return false;
        // Only regular J2D screen coordinates. Exclude model windows,
        // partial scissors, EFB composites and alternate projection spaces.
        int ox=(s.bp[0x59]&1023)*2;
        if (ox<margin || ox+width+margin>2048 ||
            (!scroll && (int((s.bp[0x20]>>12)&2047)!=ox || int((s.bp[0x21]>>12)&2047)+1!=ox+width)) ||
            std::abs(s.proj[0]*s.viewport[0]-1)>.001f ||
            std::abs(s.viewport[3]-ox+s.viewport[0]*s.proj[1])>.01f) return false;
        const int64_t base=int64_t(c.vfirst)+c.base_vertex;
        return b.packed.empty() || (base>=0 && (base+c.vcount)*gx::packed_stride(gx::draw_ntex(s))<=int64_t(b.packed.size()));
    }
    static Rect bounds(const gx::Batch &b,const gx::Cmd &c) {
        Rect r{1e6f,1e6f,-1e6f,-1e6f};
        for (unsigned j=0;j<c.vcount;j++) {
            const auto *p=b.verts[c.vfirst+j].pos;
            r.l=std::min(r.l,p[0]); r.r=std::max(r.r,p[0]);
            r.t=std::min(r.t,p[1]); r.b=std::max(r.b,p[1]);
        }
        return r;
    }
    static void widen(gx::PixelState &s) {
        s.bp[0x20]-=margin<<12;
        s.bp[0x21]+=margin<<12;
    }
    static void move_clip(gx::PixelState &s,int dx) {
        s.bp[0x20]+=dx*4096;
        s.bp[0x21]+=dx*4096;
    }
    // One preview is a player label, a tiled fill, a border, optional
    // captions and a separate 3D camera. The stock camera allows tall
    // drivers to cover the player tab and wide karts to cross the frame.
    // Keep the aspect ratio, with space for the tabs and confirmation.
    struct Preview {
        size_t first;
        float center;
        int dx;
    };
    static void move_models(gx::Batch &b,const Preview *panels,unsigned count) {
        for (auto &s:b.states) {
            if (s.proj[6]) continue;
            int ox=(s.bp[0x59]&1023)*2;
            float center=s.viewport[3]-ox;
            for (unsigned i=0;i<count;i++) {
                if (std::abs(center-panels[i].center)>2) continue;
                const int dx=panels[i].dx;
                if (int((s.bp[0x20]>>12)&2047)+dx<0 || int((s.bp[0x21]>>12)&2047)+dx>=2048) break;
                move_clip(s,dx);
                s.viewport[3]+=dx;
                // All three multiplayer layouts use a 348-unit-high
                // viewport. Move the models down within the existing mask.
                if (std::abs(std::abs(s.viewport[1])-174.f)<.01f) {
                    constexpr float fit=.75f;
                    s.viewport[0]*=fit;
                    s.viewport[1]*=fit;
                    s.viewport[4]+=20;
                }
                break;
            }
        }
    }
    // A mesh with its own scissor: preserving the state indices of all
    // other commands matters because even hidden sprites can share one.
    static void publish(gx::Batch &b,gx::Cmd &c,gx::PixelState s,int scroll=0) {
        if (scroll) move_clip(s,scroll);
        else widen(s);
        c.state=b.states.size();
        b.states.push_back(s);
        if (b.packed.empty()) return;
        unsigned stride=gx::packed_stride(gx::draw_ntex(s));
        size_t base=int64_t(c.vfirst)+c.base_vertex;
        for (unsigned j=0;j<c.vcount;j++)
            std::memcpy(b.packed.data()+(base+j)*stride,&b.verts[c.vfirst+j],stride);
    }
    // Move a complete sprite, or extend a panel's two sides. On a
    // repeating texture carry the original UV slope into the new pixels.
    static void place(gx::Batch &b,gx::Cmd &c,float dx,float extra=0,bool repeat=false,bool scroll=false) {
        const auto &s=b.states[c.state];
        const auto r=bounds(b,c);
        float du=0,dv=0;
        if (repeat) {
            if (c.vcount!=4 || r.r-r.l<1) return;
            const auto &a=b.verts[c.vfirst],&z=b.verts[c.vfirst+1];
            float distance=z.pos[0]-a.pos[0];
            if (std::abs(distance)<1) return;
            du=(z.tex[0][0]-a.tex[0][0])/distance;
            dv=(z.tex[0][1]-a.tex[0][1])/distance;
        }
        for (unsigned j=0;j<c.vcount;j++) {
            auto &v=b.verts[c.vfirst+j];
            float side=v.pos[0]<r.mid() ? -extra : extra;
            v.pos[0]+=dx+side;
            if (repeat) {
                v.tex[0][0]+=du*side;
                v.tex[0][1]+=dv*side;
            }
        }
        publish(b,c,s,scroll ? int(dx) : 0);
    }

    // Append vertices to both GX representations. The GPU's packed
    // buffer groups draws by stride, so its base need not equal vfirst.
    static void start_mesh(gx::Batch &b,gx::Cmd &c) {
        c.first=b.indices.size();
        c.vfirst=b.verts.size();
        c.vcount=c.count=0;
    }
    static void quad(gx::Batch &b,gx::Cmd &c,const gx::GpuVertex *v) {
        unsigned i=b.verts.size();
        b.verts.insert(b.verts.end(),v,v+4);
        for (unsigned n:{0,1,2,0,2,3}) b.indices.push_back(i+n);
        c.vcount+=4;
        c.count+=6;
    }
    static void finish_mesh(gx::Batch &b,gx::Cmd &c,const gx::PixelState &s) {
        unsigned stride=gx::packed_stride(gx::draw_ntex(s));
        size_t base=(b.packed.size()+stride-1)/stride;
        c.base_vertex=int32_t(base)-int32_t(c.vfirst);
        if (!b.packed.empty()) b.packed.resize((base+c.vcount)*stride);
        publish(b,c,s);
    }
    // The blue ribbons have a lightning bolt at the left and a bevel at
    // the right. Keep both caps intact, continuing the plain middle strip.
    static void extend_ribbon(gx::Batch &b,gx::Cmd &c,bool gloss=false) {
        if (c.vcount!=4) return;
        gx::GpuVertex src[4];
        std::memcpy(src,&b.verts[c.vfirst],sizeof src);
        const float length=src[1].pos[0]-src[0].pos[0];
        if (length<=0) return;
        // A selection starts as a narrow glint on the lightning bolt.
        // Anchor its left edge to the bolt and extend the solid part as
        // the sweep advances, leaving the leading gradient at native size.
        const float extra=gloss ? std::min(length*.34f,200.f) : 200.f;
        const float split=gloss ? .02f : .5f;
        auto &s=b.states[c.state];
        start_mesh(b,c);
        for (int part=0;part<3;part++) {
            gx::GpuVertex v[4];
            std::memcpy(v,src,sizeof v);
            for (int j=0;j<4;j++) {
                bool right=j==1 || j==2;
                int edge=part+right;
                float shift=edge<2 ? -100 : extra-100;
                if (edge==1 || edge==2) {
                    const auto &a=src[j<2 ? 0 : 3], &z=src[j<2 ? 1 : 2];
                    v[j].pos[0]=a.pos[0]+(z.pos[0]-a.pos[0])*split;
                    for (unsigned t=0;t<gx::draw_ntex(s);t++)
                        for (int k=0;k<3;k++)
                            v[j].tex[t][k]=a.tex[t][k]+(z.tex[t][k]-a.tex[t][k])*split;
                }
                v[j].pos[0]+=shift;
            }
            quad(b,c,v);
        }
        finish_mesh(b,c,s);
    }

    // The title is one flattened illustration with lettering right at
    // its top and bottom. Draw side trim behind it in a single extra draw.
    static void title_trim(gx::Batch &b,size_t index) {
        gx::Cmd c=b.cmds[index];
        auto s=b.states[c.state];
        gx::GpuVertex base=b.verts[c.vfirst];
        s.bp[0]=0x10;
        s.bp[0x28]=0;
        s.bp[0xc0]=0x8fffa;
        s.bp[0xc1]=0x8ffd0;
        s.num_texgens=0;
        s.tex_id[0]=0;
        start_mesh(b,c);
        auto block=[&](float x,float y,float w,float h,float lean,uint32_t rgb) {
            gx::GpuVertex v[4]={base,base,base,base};
            for (int i=0;i<4;i++) {
                bool bottom=i>=2;
                v[i].pos[0]=x+(i==1 || i==2 ? w : 0)+(bottom ? lean : 0);
                v[i].pos[1]=y+(bottom ? h : 0);
                for (int k=0;k<3;k++) v[i].col[0][k]=uint8_t(rgb>>(16-8*k));
                v[i].col[0][3]=255;
            }
            quad(b,c,v);
        };
        for (float edge:{-float(margin),float(width)}) {
            block(edge,0,margin,height,0,0x031338);
            for (int j=0;j<21;j++) for (int i=-1;i<6;i++)
                block(edge+22*i-(5*j)%22,22*j,22,22,-5,
                      ((i+j+5*j/22)&1) ? 0x0e387e : 0x092a61);
            for (int j:{76,352}) {
                block(edge-6,j,121,7,-2,0xffbf21);
                block(edge-6,j+11,121,3,-1,0xffed90);
            }
        }
        for (float x:{-7.f,float(width)}) {
            block(x,0,7,height,0,0x061736);
            block(x+2,0,3,height,0,0x60c8ff);
        }
        finish_mesh(b,c,s);
        b.cmds.insert(b.cmds.begin()+index,c);
    }

public:
    bool apply(gx::Batch &b,bool enabled);
};

inline bool Layout::apply(gx::Batch &b,bool enabled) {
    // Inspect the original texture identities before HD replacement. Track
    // them even when disabled, so enabling mid-menu needs no disc reload.
    for (auto &t:b.new_textures) {
        if (menu_image(t->hash)) images[t->id]=t->hash;
        else images.erase(t->id);
    }
    for (auto id:b.dead_textures) images.erase(id);
    if (!enabled || b.cmds.size()<2) return false;
    bool patterned=false, splash=false, rows=false, pads=false, characters=false;
    uint64_t heading=0;
    size_t backdrop=b.cmds.size(),picture=b.cmds.size(),row_first=b.cmds.size(),row_last=0,header=b.cmds.size();
    size_t badge=b.cmds.size(),first_ring=b.cmds.size();
    size_t preview_panel=b.cmds.size(),cup_frame=b.cmds.size();
    unsigned cells=0,panels=0;
    Preview windows[4]{};
    for (size_t i=0;i<b.cmds.size();++i) {
        const auto &c=b.cmds[i];
        if (c.type==gx::CmdType::EfbCopy && c.copy.depth) return false;
        if (i>=8 && backdrop==b.cmds.size() && picture==b.cmds.size() && !patterned) return false;
        if (!pane(b,c)) continue;
        auto key=hash(b.states[c.state]);
        const auto r=bounds(b,c);
        if (i<8 && c.vcount==4 && r.screen()) {
            if (key==stars || key==medals) patterned=true;
            const auto &s=b.states[c.state];
            if ((s.bp[0x28]&64) && (s.bp[0x88]&0xfffff)==((width-1)|((height-1)<<10))) picture=i;
            if (key==title || key==white) {
                backdrop=i;
                splash=key==title;
            }
        }
        // An unlocked title illustration may have a different hash.
        if ((key==press_start || key==start_game) && picture<i) {
            backdrop=picture;
            splash=true;
        }
        if (key==checks) header=std::min(i,header);
        if (i==header+1) heading=key;
        if (key==ribbon) { rows=true; row_first=std::min(row_first,i); row_last=i; }
        if (key==controller) pads=true;
        if (key==grid) characters=true;
        if (key==white && r.r-r.l>120 && r.b-r.t<=6) badge=std::min(i,badge);
        if (key==ring) first_ring=std::min(i,first_ring);
        if (key==card && c.count==48 && r.r-r.l>500) cup_frame=i;
        if (key==preview && i>0 && r.r-r.l>90) {
            preview_panel=std::min(i-1,preview_panel);
            if (panels<4) windows[panels++]={i-1,r.mid(),0};
        }
        if (key==white && i<preview_panel && r.r-r.l<60 && r.b-r.t<60) ++cells;
    }
    if (!patterned && !splash && backdrop==b.cmds.size()) return false;
    const bool mode=heading==mode_page, lineup=heading==lineup_page;
    const bool battle=heading==battle_page, stage=heading==stage_page;
    const bool records=heading==records_page, options=heading==options_page;
    const unsigned columns=cells/2;
    unsigned cell=0,slot=0;
    const int extra=panels==4 ? 17 : panels==3 ? 22 : panels==2 ? 32 : 70;
    if (characters && panels>1) {
        const int delta=panels==4 ? 84 : panels==3 ? 72 : 53;
        for (unsigned k=0;k<panels;k++)
            windows[k].dx=2*delta*int(k)/int(panels-1)-delta;
        move_models(b,windows,panels);
    }
    float card_x=0;
    if (cup_frame<b.cmds.size()) card_x=bounds(b,b.cmds[cup_frame]).l;
    for (size_t i=0;i<b.cmds.size();++i) {
        auto &c=b.cmds[i];
        if (!pane(b,c)) {
            // The three scrolling initials are separate draws with a
            // narrow scissor. Move each mask together with its glyphs.
            if (mode && pane(b,c,true)) {
                auto bp=b.states[c.state].bp;
                int l=int((bp[0x20]>>12)&2047)-int(bp[0x59]&1023)*2;
                int span=int((bp[0x21]>>12)&2047)-int((bp[0x20]>>12)&2047)+1;
                if (l>=300 && l<width && (span==32 || span==33)) place(b,c,55,0,false,true);
            }
            continue;
        }
        const auto &s=b.states[c.state];
        auto key=hash(s);
        Rect r=bounds(b,c);
        const float span=r.r-r.l;
        const auto map=s.bp[0x28]&7;
        const unsigned size=s.bp[(map<4 ? 0x88 : 0xa4)+map];
        unsigned tw=1+(size&1023),th=1+((size>>10)&1023);
        if (r.screen() && c.vcount==4 && (key==white || !s.num_texgens || key==clear)) {
            place(b,c,0,margin);
        } else if (key==stars || (key==checks && span>550)) {
            place(b,c,0,margin,true);
        } else if (key==medals && r.screen()) {
            // The records backdrop already has sufficient overscan.
            place(b,c,0);
        } else if (!patterned) continue;
        else if (key==ribbon) {
            if (r.r>0) extend_ribbon(b,c);
        } else if (options && i<header) {
            // Let the large animated shine emblems continue behind the
            // two columns. Keep the confirm button on the centerline.
            if (span>=300 || r.b<=0 || r.t>=height) place(b,c,0);
            else if (r.mid()<270 && r.r>0 && r.t>40) place(b,c,-52);
            else if (r.mid()>330 && r.l<width) place(b,c,52);
        } else if (stage && i>header && r.t>50 && r.mid()>0 && r.mid()<width) {
            if (r.mid()<300) place(b,c,-58);
            else if (r.mid()>310) place(b,c,58);
        } else if (rows && i<row_first && key==shine) {
            if (r.r>0) extend_ribbon(b,c,true);
        } else if (rows && i>row_last && i<header) {
            if (r.r<=0 || r.l>=width) continue;
            if (battle) {
                if (r.t>=250) place(b,c,r.mid()<304 ? -36 : 36);
            } else if (records && i>=badge) {
                if (i<=badge+1 || r.mid()<175) place(b,c,-54);
                else if (r.mid()>440) place(b,c,54);
            } else if (i>=badge) place(b,c,-64);
            else if (lineup) place(b,c,i<first_ring ? 54 : -45);
            else if (key==controller) place(b,c,50);
            else if (key==ring || (tw==256 && th==32)) place(b,c,-64);
            // Engine classes and inactive battle icons share a layer.
            // Keep parked choices beyond the original right edge hidden.
            else if (!pads && r.mid()>350) place(b,c,55);
        } else if (characters && i<preview_panel && i<header && span<76 &&
                   cells>=8 && cells<=20 && !(cells%2)) {
            // The backdrop, portrait, border, cursor and player badge for
            // each column must move by exactly the same number of pixels.
            if (key==white && span<60 && r.b-r.t<60) ++cell;
            if (cell) place(b,c,std::round(140.f*((cell-1)/2)/(columns-1))-70);
        } else if (characters && i>=preview_panel && i<header) {
            while (slot+1<panels && i>=windows[slot+1].first) ++slot;
            const auto &window=windows[slot];
            if (i==window.first) place(b,c,window.dx-extra);
            else if (key==preview) place(b,c,window.dx,extra,true);
            else if (i==window.first+2 && c.count==48) place(b,c,window.dx,extra);
            else if (panels>1) place(b,c,window.dx);
        } else if (cup_frame<b.cmds.size() && i+2>=cup_frame && i<=cup_frame+24) {
            // Relative coordinates keep the list, highlight, sparkles and
            // preview frame together as the entire card slides off screen.
            if (i<=cup_frame && span>500) place(b,c,0,56,tw==128 && th==64);
            else if (i>cup_frame && i<=cup_frame+3) place(b,c,40);
            else if (r.t>=200 && r.b<=440 && r.mid()>=card_x && r.mid()<card_x+300)
                place(b,c,-40);
        }
    }
    if (splash && !patterned) title_trim(b,backdrop);
    return true;
}
}
