// SPDX-License-Identifier: GPL-3.0-or-later
#include "../guest/raster.cpp"
#include <array>
#include <cassert>
#include <cstdio>
#include <random>

gx::Batch::~Batch()=default;
using namespace raster;

#ifdef __AVX2__
static void test_blending() {
    std::mt19937 rng(41);
    // Test every alpha, write mask, unaligned span and scalar tail against
    // the per-pixel blend. Preserve both guard pixels around each span.
    for (unsigned mask : {0u,8u,16u,24u}) for (unsigned a=0;a<256;++a) {
        unsigned mode=0x425|mask;
        uint32_t src=(a<<24)|(rng()&0xffffff);
        uint32_t dst[34],before[34];
        for (auto &v:before) v=rng();
        for (int count=1;count<=32;++count) {
            std::copy_n(before,34,dst);
            span(dst+1,count,src,mode);
            assert(dst[0]==before[0] && dst[count+1]==before[count+1]);
            for (int j=1;j<=count;++j) assert(dst[j]==blend(src,before[j],mode));
        }
    }
    for (unsigned mode=0;mode<4096;++mode) {
        if (!wide::supports_blend(mode)) continue;
        unsigned mask=((mode&8)?0xffffffu:0)|((mode&16)?0xff000000u:0);
        for (int j=0;j<16;++j) {
            alignas(32) uint32_t src[8],dst[8],out[8];
            for (int i=0;i<8;++i) {
                src[i]=i<2 ? (i ? ~0u : 0) : rng();
                dst[i]=rng();
            }
            auto result=wide::blend8(_mm256_load_si256((const __m256i*)src),
                                   _mm256_load_si256((const __m256i*)dst),mode,mask);
            _mm256_store_si256((__m256i*)out,result);
            for (int i=0;i<8;++i) assert(out[i]==blend(src[i],dst[i],mode));
        }
    }
}
#endif

static void check_axis(int source,int target) {
    Axis axis;
    axis.configure(source,target);
    for (int i=0;i<target;++i) {
        int p=(2*i+1)*source/(2*target);
        assert(axis.center[i]==p+.5f);
        assert(axis.lower[p]==i && axis.lower[p+1]==i+1);
    }
    assert(axis.lower.front()==0 && axis.lower.back()==target);
    // A texture can read samples skipped by nearest-neighbour scanout.
    axis.include(0,source,304);
    axis.include(13,source-29,224);
    axis.finish();
    for (int i=0;i<target;++i) {
        int p=(2*i+1)*source/(2*target);
        assert(axis.center[axis.output[i]]==p+.5f);
    }
    for (int i=0;i<224;++i) {
        int p=13+i*(source-42)/224;
        assert(axis.center[axis.lower[p]]==p+.5f);
    }
    for (int i=0;i<304;++i) {
        int p=i*source/304;
        assert(axis.center[axis.lower[p]]==p+.5f);
    }
}

static void check_worker_rows() {
    // Every row has exactly one owner even with fewer workers, a partial
    // final strip or a triangle starting in the gap between owned strips.
    for (int height : {448,720,1080,1296,1440,2160}) for (int n=1;n<=10;++n) {
        for (int count : {1,449,450,4000}) for (int top : {0,17,24,105,447}) {
            std::vector<int> seen(height);
            for (int lane=0;lane<n;++lane) {
                auto bands=worker_rows(lane,n,height,count);
                int first=bands.start(top);
                assert(first+bands.height>top && first>=bands.first);
                assert(first==bands.first || first-bands.period+bands.height<=top);
                for (int y=first;y<height;y+=bands.period)
                    for (int i=max(y,top);i<min(y+bands.height,height);++i) ++seen[i];
            }
            for (int i=0;i<height;++i) assert(seen[i]==int(i>=top));
        }
    }
}

static void check_shadow_span() {
    uint32_t before[256],pixels[256];
    for (unsigned a=0;a<256;++a) before[a]=(a<<24)|0x99a2bb;
    for (unsigned mode : {0x7cd,0x7d5,0x7dd}) {
        for (uint32_t src : {0u,0xffffffffu,0x134029ddu}) {
            std::copy_n(before,256,pixels);
            span(pixels,256,src,mode);
            for (int i=0;i<256;++i) assert(pixels[i]==blend(src,before[i],mode));
        }
    }
}

static void check_prepared() {
    Batch mesh;
    mesh.cmds.resize(min_draws);
    for (auto &cmd:mesh.cmds) cmd.type=CmdType::Draw;
    auto &cmd=mesh.cmds[1];
    cmd.count=3;
    mesh.indices={0,1,2};
    mesh.verts.resize(3);
    mesh.states.resize(1);
    auto &st=mesh.states[0];
    st.bp[0x21]=((W-1)<<12)|(H-1);
    st.proj[0]=st.proj[2]=1.f;
    st.proj[5]=-.5f;
    st.viewport[0]=st.viewport[3]=W/2;
    st.viewport[1]=st.viewport[4]=H/2;
    // Clip the third vertex at the near plane. The two resulting
    // triangles cover multiple strips per worker.
    const float pos[][3]={{-.8f,-.8f,-1.f},{.8f,-.8f,-1.f},{0,.4f,0}};
    for (int i=0;i<3;++i) {
        auto &v=mesh.verts[i];
        std::memcpy(v.pos,pos[i],sizeof v.pos);
        std::memset(v.col,255,sizeof v.col);
        std::memset(v.tex,0,sizeof v.tex);
    }
    std::shared_ptr<Prepared> plan;
    prepare(mesh,plan);
    assert(plan && plan->triangles.size()==2 && !plan->clipped.empty());
    for (unsigned k=0;k<work.lanes;++k) {
        auto &list=plan->list[k];
        assert(list.runs.size()==1 && list.runs[0].cmd==1);
        assert(list.indices.size()==2 && list.indices[0]==0 && list.indices[1]==1);
    }
    for (auto &tri:plan->triangles)
        for (auto *v:tri.v) assert(v->pos[2]<=-.5f);
    // Rotating the same scratch slot through a short batch must disable it.
    mesh.cmds.resize(2);
    prepare(mesh,plan);
    assert(plan->begin==plan->end);
}

static void check_filters() {
    constexpr int stride=1931;
    const int pad=(screen_w-output_w)/2;
    constexpr uint32_t guard=0xbad07ead;
    std::vector<uint32_t> base(stride*output_h,guard),out(base);
    std::mt19937 random(27);
    for (auto &v:front) v=random();
    present(base.data(),stride);
    assert(front_visible);
    for (int y=0;y<output_h;++y)
        for (int x=0;x<output_w;++x)
            assert(base[y*stride+x+pad]==swap_rb(front[rows.output[y]*w+columns.output[x]]));
    for (int aa=0;aa<=2;++aa) for (int sharp=0;sharp<=2;++sharp) {
        post::Settings f{aa,sharp};
        present(out.data(),stride,f);
        for (int y=0;y<output_h;++y) {
            int row=y*stride;
            for (int x=0;x<stride;++x) {
                auto v=out[row+x];
                if (x>=1920) {assert(v==guard); continue;}
                if (x<pad || x>=screen_w-pad) {assert(v==0xff000000); continue;}
                if (!f.enabled()) {assert(v==base[row+x]); continue;}
                auto c=base[row+x];
                assert(v==post::pixel(c,y ? base[row+x-stride] : c,
                    y+1<output_h ? base[row+x+stride] : c,
                    x>pad ? base[row+x-1] : c,x<screen_w-pad-1 ? base[row+x+1] : c,f));
            }
        }
    }
    auto edge=[](int aa,int sharp) {
        return post::pixel(0xff000000,0xffffffff,0xff000000,0xffffffff,0xff000000,{aa,sharp});
    };
    assert(edge(0,0)<edge(1,0) && edge(1,0)<edge(2,0) && edge(2,0)==edge(2,2));
    assert(post::pixel(0xff111111,0xff222222,0xff222222,0xff222222,0xff222222,{0,2})<0xff111111);
    assert(post::pixel(0xffffffff,0xff000000,0xffffffff,0xffffffff,0xffffffff,{2,0})==0xffffffff);
}

static void check_fullscreen_sprite() {
    // Hit both ends of the scratch maps before compact scanout can
    // reduce the working set. Color all four corners independently.
    Batch b;
    b.indices={0,1,2,2,1,3};
    b.verts.resize(4);
    for (int i=0;i<4;++i) {
        auto &v=b.verts[i];
        v.pos[0]=(i&1) ? 1.f : -1.f;
        v.pos[1]=(i&2) ? 1.f : -1.f;
        v.tex[0][0]=i&1;
        v.tex[0][1]=i>>1;
        v.tex[0][2]=1.f;
    }
    PixelState st{};
    st.proj[0]=st.proj[2]=st.proj[6]=1.f;
    st.viewport[0]=st.viewport[3]=W/2;
    st.viewport[1]=st.viewport[4]=H/2;
    st.bp[0x41]=0x18;
    st.bp[0x28]=0x40;
    st.bp[0xc0]=0x08fff8;
    st.bp[0xc1]=0x08ffc0;
    st.bp[0xf3]=0x3f0000;
    st.bp[0xf6]=4;
    st.bp[0xf7]=14;
    TexData image{};
    image.width=image.height=2;
    image.levels={{0xff010101,0xff020202,0xff030303,0xff040404}};
    Sample sample{&image,0,0};
    Cmd cmd{};
    cmd.count=6;
    View full{{0,0,w,h},w,0};
    assert(sprite(work.planes[0],b,cmd,st,full.clip,full,&sample,1,Tev(st),false,0));
    assert(color.front()==0xff010101 && color[w-1]==0xff020202);
    assert(color[w*(h-1)]==0xff030303 && color.back()==0xff040404);
}

static void check_projection(bool widescreen);
static void test_readback(int height,bool widescreen) {
    configure(height,widescreen);
    assert(w==(widescreen ? height*16/9 : height*4/3) && output_w==(widescreen ? 1920 : 1440));
    assert(h==height && h<=max_height && w<=max_width);
    check_fullscreen_sprite();
    check_prepared();
    check_projection(widescreen);
    Batch screen;
    screen.cmds.resize(3);
    screen.cmds[0].type=CmdType::Draw; // Empty draw, no pixel state.
    screen.cmds[1].type=CmdType::Present;
    screen.cmds[2].type=CmdType::EfbCopy;
    auto &cc=screen.cmds[2].copy;
    cc.to_xfb=cc.clear=cc.clear_color=cc.clear_z=true;
    cc.src_w=W; cc.src_h=H;
    cc.clear_rgba=0x11223344;
    cc.clear_z_value=65537;
    screen.cmds[1].copy=cc;
    assert(compact_frame(screen));
    cc.clear_z=false;
    assert(!compact_frame(screen));
    cc.clear_z=true;
    assert(submit(screen,true) && front_visible);
    assert(submit(screen,true) && front_visible);
    std::vector<uint32_t> out(1920*1080);
    present(out.data(),1920);
    // Scanout forces opaque alpha, while EFB readback retains all channels.
    assert(out[240]==0xff112233 && out[1079*1920+1679]==0xff112233);

    Batch race;
    race.cmds=screen.cmds;
    race.cmds.insert(race.cmds.begin()+1,Cmd{});
    auto &efb=race.cmds[1];
    efb.type=CmdType::EfbCopy;
    efb.copy.src_w=W; efb.copy.src_h=H;
    efb.copy.depth=true;
    efb.copy.dst_w=304; efb.copy.dst_h=224; efb.copy.tex_id=23;
    assert(compact_frame(race));
    efb.copy.clear=true;
    assert(!compact_frame(race));
    efb.copy.clear=false;
    // Use an interleaved first batch to exercise the deferred clear.
    auto copy_params=efb.copy;
    Cmd adjacent=efb;
    adjacent.copy.depth=false;
    adjacent.copy.tex_id=24;
    race.cmds.insert(race.cmds.begin()+2,adjacent);
    race.cmds.insert(race.cmds.begin(),500,screen.cmds.front());
    assert(submit(race,true) && front_visible);
    assert(present(out.data(),1920)==widescreen);
    if (widescreen) assert(out.front()==0xff112233 && out.back()==0xff112233);
    assert(columns.lower.back()>output_w && rows.lower.back()>output_h);
    // A wall in the upper left. Address the original depth samples even
    // when texture copies add extra compact rows and columns. Check the
    // centered play area separately from the widescreen extension.
    for (int y=0;y<rows.lower[h/2];++y)
        std::fill_n(depth.data()+y*w,columns.lower[w/2],8388608.f);
    NetProbe tag{600,320,.75f,5};
    assert(!driver_visible(tag));
    tag.limit=.25f;
    assert(driver_visible(tag));
    tag.x=120;
    assert(driver_visible(tag)==widescreen);
    tag.x=600;
    tag.y=860;
    tag.limit=.002f;
    assert(driver_visible(tag));
    tag.limit=.75f;
    assert(!driver_visible(tag));
    for (uint32_t p:textures.at(23)->levels[0]) assert(p==0x44332211);
    assert(textures.at(24)->id==24 && textures.at(23)->id==23);
    assert(textures.at(24)->levels==textures.at(23)->levels);
    check_filters(); // extra samples interleaved with scanout
    // Label each sample with its original high-resolution position.
    for (int y=0;y<rows.lower.back();++y)
        for (int x=0;x<columns.lower.back();++x)
            color[y*w+x]=int(rows.center[y])*w+int(columns.center[x]);
    raster::copy(copy_params);
    auto &image=textures.at(23)->levels[0];
    for (int y=0;y<224;++y) for (int x=0;x<304;++x)
        assert(image[y*304+x]==uint32_t((y*h/224)*w+x*w/304));

    // A texture copy must see the full EFB, including its bottom right
    // sample, even after compact rendering, empty and skipped batches.
    cc.clear_rgba=0x010203ff;
    assert(!submit(screen,false));
    Batch empty;
    assert(!submit(empty,true));
    Batch read;
    read.cmds.resize(1);
    read.cmds[0].type=CmdType::EfbCopy;
    auto &copy=read.cmds[0].copy;
    copy.src_x=W-1; copy.src_y=H-1;
    copy.src_w=copy.src_h=copy.dst_w=copy.dst_h=1;
    copy.tex_id=12;
    assert(!submit(read,true));
    assert(textures.at(12)->levels[0][0]==0x44332211);
    assert(depth.back()==65537);
    assert(!compact_frame(screen));
    assert(submit(screen,true) && !front_visible);
    assert(submit(screen,true) && front_visible);
    check_filters();
    shutdown();
}

static void check_projection(bool widescreen) {
    // Two triangles completely outside the original left and right planes,
    // and a central triangle whose width and height must stay identical.
    Batch scene;
    scene.cmds.resize(min_draws+1);
    auto &probe=scene.cmds.back();
    probe.type=CmdType::EfbCopy;
    probe.copy.depth=true;
    probe.copy.src_w=probe.copy.src_h=2;
    assert(wide_scene(scene)==widescreen);
    auto &cmd=scene.cmds[0];
    cmd.type=CmdType::Draw;
    cmd.count=9;
    scene.states.resize(1);
    auto &st=scene.states[0];
    st.bp[0x21]=((W-1)<<12)|(H-1);
    st.proj[0]=st.proj[2]=1.f;
    st.viewport[0]=st.viewport[3]=W/2;
    st.viewport[1]=st.viewport[4]=H/2;
    for (float centre : {0.f,-1.125f,1.125f}) for (unsigned j=0;j<3;++j) {
        scene.indices.push_back(scene.verts.size());
        auto &v=scene.verts.emplace_back();
        v.pos[0]=centre+(j==1 ? .0625f : -.0625f);
        v.pos[1]=j==2 ? .25f : -.25f;
        v.pos[2]=-1.f;
    }
    std::shared_ptr<Prepared> plan;
    prepare(scene,plan);
    assert(plan && plan->triangles.size()==(widescreen ? 3 : 1));
    const auto &t=plan->triangles[0];
    assert(t.u[0].x==w/2-original_w/32 && t.u[1].x==w/2+original_w/32);
    assert(t.u[0].y==h*3/8 && t.u[2].y==h*5/8);
    int pad=(w-original_w)/2;
    if (widescreen) {
        assert(plan->triangles[1].box.r<pad && plan->triangles[2].box.l>w-pad);
        // A split-screen tag uses a full viewport but its player's scissor.
        for (int start : {0,305}) {
            st.bp[0x20]=start<<12;
            st.bp[0x21]=((start+302)<<12)|222;
            st.viewport[0]=151.5f;
            st.viewport[3]=start+151.5f;
            st.proj[6]=0;
            auto player=view(st,true);
            st.proj[6]=1;
            st.viewport[0]=st.viewport[3]=W/2;
            auto tag=view(st,true);
            assert(player.offset==tag.offset && player.clip.r==tag.clip.r);
            assert(fabsf(player.x(start+151.5f)-(player.clip.l+player.clip.r)*.5f)<1.f);
            assert(start ? player.clip.l>w/2 : player.clip.r<w/2);
        }
    }
    probe.copy.depth=false;
    assert(!wide_scene(scene));
    auto menu=view(st,false);
    assert(menu.x(0)==(w-original_w)/2 && menu.x(W)-menu.x(0)==original_w);
    if (!widescreen) return;

    // Orthographic art, the race HUD and full-frame copies must follow
    // different rules even though they all come through the quad path.
    st.bp[0x20]=0;
    st.bp[0x21]=((W-1)<<12)|(H-1);
    st.bp[0x40]=6;
    st.bp[0x41]=0x4bd;
    st.proj[6]=1;
    cmd.count=6;
    TexData tex{};
    auto overlay=[&](float l,float r,float t,float b,bool results=false) {
        unsigned corners[]={0,1,2,2,1,3};
        for (int i=0;i<6;++i) {
            scene.verts[i].pos[0]=(corners[i]&1) ? r : l;
            scene.verts[i].pos[1]=(corners[i]&2) ? b : t;
        }
        auto panel=view(st,true);
        place_overlay(panel,scene,cmd,st,true,&tex,results);
        return panel;
    };
    assert(overlay(-1,1,-1,1).span==original_w); // 2D title art
    st.tex_is_efb[0]=1;
    auto composite=overlay(-1,1,-1,1);
    assert(composite.span==w && composite.offset==0);
    st.tex_is_efb[0]=0;
    assert(overlay(-.9f,-.7f,0,.1f).offset==0);
    assert(overlay(.7f,.9f,0,.1f).offset==2*pad);
    assert(overlay(-.2f,.2f,0,.1f).offset==pad);
    // The 1P clock, including a digit still entering during countdown,
    // clears the P1 marker at the very top of the course.
    auto hud=[&](float x,float y,float dx,float dy) {
        return overlay(2*x/W-1,2*(x+dx)/W-1,1-2*y/H,1-2*(y+dy)/H);
    };
    auto clock=hud(370,23,51,26), digit0=hud(558,25,24,24);
    assert(clock.offset==0 && digit0.offset==clock.offset && clock.clip.r==original_w);
    assert(hud(798,25,24,24).clip.r==original_w);
    auto marker=hud(455,24,32,32);
    assert(marker.offset==2*pad && marker.x(455)>digit0.x(582));

    // Backdrop, two roulette icons, frame and highlights move as a unit.
    // GX clips only the icons. Test both slots and a right-side split HUD.
    for (auto [left,width,offset] : {std::array{134,60,0}, std::array{208,39,0},
                                     std::array{488,40,2*pad}}) {
        Batch slots;
        slots.verts=scene.verts;
        slots.indices=scene.indices;
        slots.states={st,st};
        auto &crop=slots.states.back();
        crop.bp[0x20]=(left<<12)|24;
        crop.bp[0x21]=((left+width-1)<<12)|(24+width-2);
        slots.cmds.assign(6,cmd);
        slots.cmds[1].state=slots.cmds[2].state=1;
        for (auto &c:slots.cmds) {
            auto &s=slots.states[c.state];
            auto space=view(s,true);
            place_overlay(space,slots,c,s,true,&tex,false);
            assert(space.offset==offset);
            if (c.state) {
                assert(space.clip.l==int(space.x(left)) && space.clip.r==int(space.x(left+width)));
            } else assert(!space.clip.l && space.clip.r==w);
        }
    }
    st.bp[0x28]=64;
    // Either badge layer can finish uploading first. Both player numbers
    // and frames stay anchored to the same edge throughout the countdown.
    st.bp[0]=0x11;
    for (int scale:{1,4}) {
        st.bp[0x41]=0x4b9;
        st.bp[0x88]=0x207c1f; // battle intro's parked 8 and 9
        tex.width=tex.height=32*scale;
        for (int x : {-111,-63}) {
            auto hidden=hud(x,34,32,32);
            assert(hidden.clip.l==pad && hidden.x(x+32)<pad);
        }
        st.bp[0x88]=0x519ccf; // arena title passing through the right edge
        tex.width=208*scale;
        tex.height=104*scale;
        auto title=hud(550,332,205,102);
        assert(title.offset==pad && title.clip.r==w-pad);
        assert(title.x(550)<title.clip.r && title.x(755)>title.clip.r);
        st.bp[0x88]=0x20bc57; // 88x48 player box
        tex.width=88*scale;
        tex.height=48*scale;
        assert(hud(13.5f,15,49,25).offset==0);
        assert(hud(544.5f,240,49,25).offset==2*pad);
        st.bp[0x88]=0x207c3f; // 64x32 player number
        tex.width=64*scale;
        tex.height=32*scale;
        assert(hud(20,16,38,20).offset==0);
        assert(hud(551,241,38,20).offset==2*pad);
        assert(hud(260,16,38,20).offset==pad);
        st.bp[0x41]=0x4bd;
        st.bp[0x88]=303|(223<<10);
        tex.width=304*scale;
        tex.height=224*scale;
        auto border=hud(305,225,304,224);
        assert(border.border && border.span==w && border.offset==0);
        assert(!hud(0,0,304,224).border);
    }
    st.bp[0]=0;
    assert(results_start(scene)==scene.cmds.size());
    st.bp[0x88]=7|(7<<10);
    tex.width=tex.height=8;
    auto dim=overlay(-1-20.f/W,1+20.f/W,-1-20.f/H,1+20.f/H,true);
    assert(results_start(scene)==0 && dim.span==w && dim.offset==0);
    tex.width=tex.height=32; // HD replacement for the same 8x8 texture
    auto highlight=overlay(-1.1f,1.1f,.2f,.3f,true);
    assert(highlight.span==w && highlight.offset==0);
    st.bp[0x88]=31|(31<<10);
    assert(overlay(-1.1f,1.1f,.2f,.3f,true).span==original_w);
    auto digit=overlay(-.9f,-.7f,0,.1f,true);
    assert(digit.offset==pad && digit.clip.l==pad && digit.clip.r==w-pad);
    assert(results_start(scene)==scene.cmds.size());
    st.bp[0x41]=0x4a9;
    assert(overlay(-1.2f,-1.1f,0,.1f).clip.l==pad);
    // The name reels can be fully shown, scrolling or completely clipped.
    // Their position stays aligned with the boxes when a slot rises.
    tex.width=tex.height=160;
    for (int x : {333,393,453}) for (int y : {362,375}) {
        for (int height : {0,13,32}) {
            st.bp[0x20]=((x-16)<<12)|(y-16);
            st.bp[0x21]=((x+15)<<12)|(y-16+height-1);
            auto reel=hud(x-16,y-16,32,32);
            assert(reel.offset==pad && reel.span==original_w);
            assert(reel.clip.l==pad+(x-16)*original_w/W);
            assert(reel.clip.r==pad+(x+16)*original_w/W);
            assert(reel.clip.t==(y-16)*h/H && reel.clip.b==(y-16+height)*h/H);
        }
    }
    st.bp[0x20]=0;
    st.bp[0x21]=((W-1)<<12)|(H-1);
    st.bp[0x88]=559|(63<<10);
    tex.width=2800;
    tex.height=320;
    auto unused=hud(-623,-25,560,64);
    assert(unused.clip.l==pad && unused.x(-63)<unused.clip.l);
    for (int scale:{1,4}) {
        // A course logo waits past the right edge until its turn.
        st.bp[0x88]=207|(103<<10);
        tex.width=208*scale;
        tex.height=104*scale;
        auto logo=hud(560,150,205,102);
        assert(logo.offset==pad && logo.clip.l==pad && logo.clip.r==w-pad);
        // The pause menu dims the whole picture, in one view or several.
        st.bp[0x88]=7|(7<<10);
        tex.width=tex.height=8*scale;
        for (unsigned blend:{0x4a9u,0x4b9u}) {
            st.bp[0x41]=blend;
            auto shade=hud(-18,-13,640,476);
            assert(shade.span==w && !shade.offset && !shade.clip.l && shade.clip.r==w);
            assert(hud(20,16,8,8).span==original_w);
        }
        st.bp[0x41]=0x4a9;
    }
    st.bp[0x88]=559|(63<<10);
    tex.width=2800;
    tex.height=320;
    // The trophy scene's tint stops at its letterbox, but not at the sides.
    auto plain=[&](float x,float y,float dx,float dy) {
        hud(x,y,dx,dy);
        auto tint=view(st,true);
        place_overlay(tint,scene,cmd,st,false,nullptr,false);
        return tint;
    };
    auto tint=plain(0,34,W,380);
    assert(tint.span==w && !tint.offset);
    assert(plain(0,34,W-8,380).span==original_w);
    auto headline=hud(25,40,560,64);
    assert(headline.offset==pad && headline.span==original_w);
    auto wipe=view(st,true);
    cmd.count=12;
    scene.indices.insert(scene.indices.end(),{0,1,2});
    memset(scene.verts[0].col[0],0,3);
    place_overlay(wipe,scene,cmd,st,false,nullptr,false);
    assert(wipe.span==w && wipe.offset==0);

    // HUD adjustments move the item slot, but not a name tag on its kart.
    cmd.count=6;
    st.bp[0x41]=0x4bd;
    tuning::hud=0x323246;
    tuning::driving=true;
    auto tuned=[&](int l,int t,int width,int height) {
        st.bp[0x20]=(l<<12)|t;
        st.bp[0x21]=((l+width-1)<<12)|(t+height-1);
        hud(l+20,t+20,20,20);
        auto now=view(st,true);
        const float x=now.x(l);
        tune_hud(now,scene,cmd,st);
        return now.vertical_scale!=1 && now.x(l)!=x;
    };
    assert(tuned(0,0,W,H) && tuned(208,24,39,37));
    for (auto [l,t,width,height] : {std::array{0,0,W,H/2}, std::array{0,H/2,W,H/2},
                                    std::array{W/2,0,W/2,H/2}, std::array{0,H/2,W/2,H/2}})
        assert(!tuned(l,t,width,height));
    tuning::hud=0x323264;
    tuning::driving=false;
}

int main(int argc,char **argv) {
    bool widescreen=argc>=2 && !std::strcmp(argv[1],"wide");
    int height=argc>=2 && !std::strcmp(argv[argc-1],"2160") ? 2160 : 1440;
    for (int h : {1080,1296,1440,2160}) {
        check_axis(h,1080);
        check_axis(h*4/3,1440);
        check_axis(h*16/9,1920);
    }
#ifdef __AVX2__
    test_blending();
#endif
    check_worker_rows();
    check_shadow_span();
    test_readback(height,widescreen);
    printf("%dp %s projection, filters and full readback passed\n",height,widescreen ? "16:9" : "4:3");
}
