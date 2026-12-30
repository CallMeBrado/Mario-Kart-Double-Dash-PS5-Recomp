// SPDX-License-Identifier: GPL-3.0-or-later
// Shared GX coordinate rules. Include in the renderer namespace after
// declaring the output dimensions w, h and the 4:3 width original_w.
#pragma once
static constexpr int W = 608, H = 448;
struct Bounds { int l, t, r, b; };

// A camera has the same focal length in pixels in either mode. Place its
// centre in the wider viewport and admit the extra geometry at both edges.
// Only screen-covering effects use the entire width as their pixel scale.
struct View {
    Bounds clip;
    int span;
    float offset;
    bool border=false;
    float vertical_scale=1,vertical_offset=0;
    float x(float gx) const { return gx*span/W+offset; }
    float y(float gy) const { return gy*h/H*vertical_scale+vertical_offset; }
};

// The race renderer probes depth after drawing the sky for each camera.
// Menu layers are positioned separately before submission. Keep their
// original projection and do not apply the race HUD rules to them.
static bool wide_scene(const Batch &batch) {
    if (w==original_w) return false;
    for (auto &c:batch.cmds) {
        if (c.type!=CmdType::EfbCopy || !c.copy.depth || c.copy.to_xfb) continue;
        auto &cc=c.copy;
        if ((cc.src_w==2 && cc.src_h==2) || (cc.src_w==W && cc.src_h==H)) return true;
    }
    return false;
}
static bool scene_wide;
static size_t panel_start;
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
    // logo nor the large START banner to change shape. The trophy scene's
    // plain tint stops at its letterbox, so it only has to reach the sides.
    auto p=st.proj;
    for (unsigned j=0;j<6;++j) {
        auto a=batch.verts[batch.indices[cmd.first+j]].pos;
        if (fabsf(fabsf(p[0]*a[0]+p[1])-1.f)>.001f ||
            (textured && fabsf(fabsf(p[2]*a[1]+p[3])-1.f)>.001f)) return false;
    }
    return true;
}

// Each item slot draws a tinted backdrop, two scrolling icons with the
// same small scissor, the gold frame and two highlights. Follow that
// scissor for all six layers, even while the drivers swap positions.
static bool item_slot(View &camera,const Batch &batch,const Cmd &cmd) {
    size_t i=&cmd-batch.cmds.data();
    for (size_t k=i>5 ? i-5 : 0;k<=i && k+5<batch.cmds.size();++k) {
        const Cmd &a=batch.cmds[k+1], &b=batch.cmds[k+2];
        if (a.type!=CmdType::Draw || b.type!=CmdType::Draw || a.count!=6 || b.count!=6 ||
            a.state>=batch.states.size() || b.state>=batch.states.size()) continue;
        const auto *p=batch.states[a.state].bp, *q=batch.states[b.state].bp;
        const int width=int((p[0x21]>>12)&2047)+1-int((p[0x20]>>12)&2047);
        if (width<=0 || width>96 || p[0x20]!=q[0x20] || p[0x21]!=q[0x21]) continue;
        const int height=int(p[0x21]&2047)+1-int(p[0x20]&2047);
        if (height<=0 || std::abs(height-width)>3 || (p[0x41]&0xfef)!=0x4ad) continue;
        const int left=int((p[0x20]>>12)&2047)-int(p[0x59]&1023)*2;
        camera.offset=left+width/2<W/2 ? 0 : w-original_w;
        if (i==k+1 || i==k+2) {
            camera.clip.l=max(0,int(camera.x(left)));
            camera.clip.r=min(w,int(camera.x(left+width)));
        }
        return true;
    }
    return false;
}

// The race HUD uses dithered, alpha-blended sprites. Group the time label,
// digits and punctuation by their authored positions, independent of texture
// resolution. Moving the entire strip clears the highest point of the map
// without changing the map scale or separating markers from the course.
static bool race_clock(const Batch &batch,const Cmd &cmd,const PixelState &st,
                       float left,float right) {
    const float x=(left+1.f)*W/2, width=(right-left)*W/2;
    if (x<350.f) return false;
    const bool label=fabsf(width-51.f)<.5f;
    if (!label && fabsf(width-24.f)>.5f) return false;
    float top=H,bottom=0;
    for (unsigned i=0;i<6;++i) {
        float y=batch.verts[batch.indices[cmd.first+i]].pos[1];
        y=(1.f-(st.proj[2]*y+st.proj[3]))*H/2;
        top=min(top,y);
        bottom=max(bottom,y);
    }
    return fabsf(top-(label ? 23.f : 25.f))<.5f && fabsf(bottom-49.f)<.5f;
}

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
    // Stage 0's GX dimensions describe the authored sprite. The bound image
    // may switch to a larger HD replacement midway through the countdown.
    const unsigned map=bp[0x28]&7;
    const unsigned size=bp[(map<4 ? 0x88 : 0xa4)+map]&0xfffff;
    auto native_size=[&](unsigned width,unsigned height) {
        return (bp[0x28]&64) && size==((width-1) | ((height-1)<<10));
    };
    if (textured && (bp[0x40]&31)==6 && (bp[0x41]&0xfff)==0x4a9) {
        // Each name reel clips its two scrolling glyphs to a 32px slot.
        // Keep both the mask and glyph in the boxes' original coordinates
        // instead of treating each scissor as a separate player viewport.
        const int width=int((bp[0x21]>>12)&2047)+1-int((bp[0x20]>>12)&2047);
        const int height=int(bp[0x21]&2047)+1-int(bp[0x20]&2047);
        // The unused 560x64 award banner extends into the widescreen
        // margin. Use its native size even with replacement artwork.
        if ((width==32 && height>=0 && height<=32) || native_size(560,64)) {
            camera=view(st,false);
            return;
        }
    }
    if (!panel && (bp[0x40]&31)==6 && (bp[0x41]&0xfef)==0x4ad &&
        item_slot(camera,batch,cmd)) return;
    if (!textured || (bp[0x40]&31)!=6 ||
        camera.clip.l || camera.clip.r!=w || camera.clip.t || camera.clip.b!=h) return;
    // The two layers of a split-screen player badge at the starting grid
    // use the banner blend mode but belong at the outer corners.
    bool badge=(bp[0x41]&0xfff)==0x4b9 && image &&
        (native_size(88,48) || native_size(64,32));
    auto p=st.proj;
    float left=p[0]*batch.verts[batch.indices[cmd.first]].pos[0]+p[1],right=left;
    for (unsigned i=1;i<6;++i) {
        float x=p[0]*batch.verts[batch.indices[cmd.first+i]].pos[0]+p[1];
        left=min(left,x);
        right=max(right,x);
    }
    if ((bp[0x41]&0xfef)!=0x4ad && !badge) {
        // The pause menu's shade extends past both edges of the picture.
        if (native_size(8,8) && left<=-1 && right>=1) {
            camera.span=w;
            camera.offset=0;
            return;
        }
        // The battle intro parks a digit sheet beyond the left edge and
        // slides the arena title off the right. Keep the full-viewport
        // title layer clipped to its original canvas throughout the wipe.
        const bool title=(bp[0x41]&0xfff)==0x4b9 && bp[0]==0x11;
        if (title || ((bp[0x41]&0xfff)==0x4a9 && image && int(size&1023)+1<W/2))
            camera=view(st,false);
        return;
    }
    float centre=(left+right)*.5f;
    if (panel) {
        // Identify the shade and row highlight by their original GX size.
        // An HD replacement may no longer be 8x8 when it reaches the GPU.
        if (native_size(8,8) && left<=-1 && right>=1) {
            camera.span=w;
            camera.offset=0;
        } else camera=view(st,false);
        return;
    }
    // The fourth view in a three-player race has a transparent frame
    // covering the lower-right quadrant. Its course logo is a separate draw.
    if (image && native_size(W/2,H/2) &&
        fabsf(left)<.01f && fabsf(right-1.f)<.01f) {
        camera.span=w;
        camera.offset=0;
        camera.border=true;
        return;
    }
    if (!badge && race_clock(batch,cmd,st,left,right)) {
        camera.offset=0;
        // During the countdown the digits scroll in from beyond x=608.
        camera.clip.r=original_w;
        return;
    }
    if (fabsf(centre)>(badge ? .75f : .25f))
        camera.offset+=copysignf((w-original_w)*.5f,centre);
}

static void tune_hud(View &camera,const Batch &batch,const Cmd &cmd,const PixelState &st) {
    const unsigned settings=tuning::hud.load(std::memory_order_relaxed);
    if (settings==0x323264 || !tuning::driving.load(std::memory_order_relaxed) ||
        !st.proj[6] || cmd.count!=6 || camera.border || (st.bp[0x40]&31)!=6 ||
        (st.bp[0x41]&0xfef)!=0x4ad || screen_effect(batch,cmd,st,true)) return;
    // Name tags follow a kart. Only they carry their player's own scissor,
    // apart from the item slots, which are never wider than 96 pixels.
    const int width=int((st.bp[0x21]>>12)&2047)+1-int((st.bp[0x20]>>12)&2047);
    const int height=int(st.bp[0x21]&2047)+1-int(st.bp[0x20]&2047);
    if (width>96 && (width<W || height<H)) return;
    const float scale=(settings&255)/100.f;
    const float dx=w*((1-scale)*.5f+(int((settings>>8)&255)-50)/1000.f);
    const float dy=h*((1-scale)*.5f+(int((settings>>16)&255)-50)/1000.f);
    camera.offset=camera.offset*scale+dx;
    camera.span=int(camera.span*scale+.5f);
    camera.vertical_scale=scale;
    camera.vertical_offset=dy;
    auto &clip=camera.clip;
    if (clip.l || clip.r!=w) {
        clip.l=max(0,int(clip.l*scale+dx));
        clip.r=min(w,int(clip.r*scale+dx+.5f));
    }
    if (clip.t || clip.b!=h) {
        clip.t=max(0,int(clip.t*scale+dy));
        clip.b=min(h,int(clip.b*scale+dy+.5f));
    }
}

static Bounds copy_bounds(const EfbCopyCmd& cc) {
    int span=(cc.to_xfb || scene_wide) ? w : original_w;
    int pad=(w-span)/2;
    auto sx=[&](unsigned x) {return pad+min(span,int(x)*span/W);};
    return {sx(cc.src_x),min(h,int(cc.src_y)*h/H),
            sx(cc.src_x+cc.src_w),min(h,int(cc.src_y+cc.src_h)*h/H)};
}
