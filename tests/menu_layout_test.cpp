// SPDX-License-Identifier: GPL-3.0-or-later
#include "menu_layout.h"
#include "player_menu.h"
#include <cassert>
#include <cstdio>

gx::Batch::~Batch()=default;

static void add(gx::Batch &b,uint64_t hash,float l,float t,float r,float bottom,
                unsigned w,unsigned h,float repeats=1) {
    gx::Cmd c{};
    c.type=gx::CmdType::Draw;
    c.state=b.states.size();
    c.first=b.indices.size();
    c.vfirst=b.verts.size();
    c.vcount=4;
    c.count=6;
    auto tex=std::make_shared<gx::TexData>();
    tex->id=c.state+1;
    tex->hash=hash;
    tex->width=w;
    tex->height=h;
    b.new_textures.push_back(tex);
    gx::PixelState s{};
    s.proj[0]=1.f/304; s.proj[1]=-1; s.proj[6]=1;
    s.viewport[0]=304; s.viewport[3]=646;
    s.bp[0x59]=171;
    s.bp[0x20]=342u<<12;
    s.bp[0x21]=(949u<<12)|447;
    s.bp[0x28]=64;
    s.bp[0x88]=(w-1)|((h-1)<<10);
    s.tex_id[0]=tex->id;
    s.num_texgens=1;
    b.states.push_back(s);
    for (int i=0;i<4;i++) {
        gx::GpuVertex v;
        std::memset(&v,0,sizeof v);
        v.pos[0]=i==1 || i==2 ? r : l;
        v.pos[1]=i<2 ? t : bottom;
        v.tex[0][0]=i==1 || i==2 ? repeats : 0;
        v.tex[0][1]=i>=2;
        v.tex[0][2]=1;
        b.verts.push_back(v);
        auto p=reinterpret_cast<const uint8_t*>(&v);
        b.packed.insert(b.packed.end(),p,p+gx::packed_stride(1));
    }
    for (unsigned i:{0,1,2,0,2,3}) b.indices.push_back(c.vfirst+i);
    b.cmds.push_back(c);
}

static void check_packed(const gx::Batch &b) {
    for (auto &c:b.cmds) {
        if (c.type!=gx::CmdType::Draw) continue;
        auto stride=gx::packed_stride(gx::draw_ntex(b.states.at(c.state)));
        for (unsigned i=c.first;i<c.first+c.count;i++) {
            auto v=b.indices.at(i);
            assert(v>=c.vfirst && v<c.vfirst+c.vcount);
            auto start=(int64_t(v)+c.base_vertex)*stride;
            assert(start>=0 && size_t(start)+stride<=b.packed.size());
            assert(!std::memcmp(&b.verts.at(v),b.packed.data()+start,stride));
        }
    }
}

static void check_menu_probe() {
    // The one-shot console check must stop on the active row with either
    // the original 240-pixel side bars or the edge-to-edge ribbons.
    constexpr int stride=1920;
    for (int inset:{0,240}) {
        std::vector<uint32_t> pixels(stride*1080);
        for (int y=62;y<121;y++)
            for (int x=445;x<1490;x++) pixels[y*stride+x]=0xffffff00;
        assert(!selected_player(pixels.data(),stride));
        for (int selected=1;selected<=4;selected++) {
            for (int row=1;row<=4;row++) {
                const int y0=274+208*(row-1);
                for (int y=y0;y<y0+30;y++) for (int x=inset+20;x<inset+60;x++)
                    pixels[y*stride+x]=row==selected ? 0xffa8d6e8 : 0xff0083cf;
            }
            assert(selected_player(pixels.data(),stride)==selected);
        }
    }
}

int main() {
    check_menu_probe();
    menus::Layout menu;
    gx::Batch b;
    add(b,menus::white,0,0,608,448,8,8);
    add(b,menus::stars,0,0,608,448,128,64,8);
    add(b,menus::ribbon,-10,100,584,164,512,64);
    add(b,menus::controller,265,93,341,146,80,56);
    add(b,menus::checks,-22,16,632,64,64,64,60);
    add(b,999,-22,21,632,59,512,32);
    add(b,777,0,0,608,448,320,240);
    b.states.back().proj[6]=0;
    auto before=b.packed;
    assert(!menu.apply(b,false) && b.packed==before);
    b.new_textures.clear(); // switch on with all the menu textures resident
    assert(menu.apply(b,true));
    check_packed(b);
    assert(b.verts[4].pos[0]<=-102 && b.verts[5].pos[0]>=710);
    auto density=[&](int n) { return (b.verts[n+1].tex[0][0]-b.verts[n].tex[0][0])/
        (b.verts[n+1].pos[0]-b.verts[n].pos[0]); };
    assert(std::abs(density(4)-8.f/608)<.00001f && std::abs(density(16)-60.f/654)<.00001f);
    assert(b.verts[12].pos[0]>265 && b.verts[13].pos[0]-b.verts[12].pos[0]==76);
    assert(b.verts[14].pos[1]-b.verts[12].pos[1]==53);
    assert(!std::memcmp(before.data()+20*32,b.packed.data()+20*32,8*32)); // heading and model
    auto &row=b.cmds[2];
    assert(row.vcount==12 && row.count==18);
    assert(b.verts[row.vfirst+1].pos[0]-b.verts[row.vfirst].pos[0]==297);
    assert(b.verts[row.vfirst+9].pos[0]-b.verts[row.vfirst+8].pos[0]==297);

    gx::Batch title;
    add(title,menus::clear,0,0,608,448,4,4);
    add(title,menus::title,0,0,608,448,608,448);
    auto art=title.packed;
    assert(menu.apply(title,true) && title.cmds.size()==3);
    check_packed(title);
    assert(!std::memcmp(art.data()+128,title.packed.data()+128,128));

    // Multiplayer cameras track their panels and scale uniformly. Extreme
    // model extents should clear the player tab and the bottom frame.
    gx::Batch split;
    add(split,menus::stars,0,0,608,448,128,64,8);
    add(split,menus::grid,30,100,80,150,8,8);
    for (int x:{164,444}) {
        add(split,999,x-122,205,x-76,217,64,16);
        add(split,menus::preview,x-122,225,x+122,389,16,16,16);
        add(split,998,x-130,217,x+130,397,8,8);
    }
    add(split,menus::checks,-22,16,632,64,64,64,60);
    for (int x:{164,444}) {
        add(split,123,0,0,128,70,128,70);
        auto &s=split.states.back();
        s.proj[6]=0;
        s.viewport[3]=342+x;
        s.viewport[0]=240;
        s.viewport[1]=-174;
        s.viewport[4]=274;
        s.bp[0x20]=(342+x-240)<<12;
        s.bp[0x21]=(342+x+239)<<12;
    }
    const auto cameras=split.states;
    assert(menu.apply(split,true));
    check_packed(split);
    for (int i=0;i<2;i++) {
        const auto &s=split.states[9+i], &old=cameras[9+i];
        float dx=s.viewport[3]-old.viewport[3];
        assert(i==0 ? dx<0 : dx>0);
        assert(!std::memcmp(s.proj,old.proj,sizeof s.proj));
        float fit=s.viewport[0]/old.viewport[0];
        assert(fit>0 && fit<=1 && fit==s.viewport[1]/old.viewport[1]);
        assert(s.viewport[4]-80*fit>225 && s.viewport[4]+122*fit<389);
        for (int reg:{0x20,0x21}) assert(int(s.bp[reg]>>12)-int(old.bp[reg]>>12)==dx);
        const auto *v=split.verts.data()+split.cmds[3+3*i].vfirst;
        assert((v[0].pos[0]+v[1].pos[0])*.5f==s.viewport[3]-342);
    }
    gx::Batch movie;
    add(movie,menus::clear,0,0,608,448,4,4);
    add(movie,123,0,0,608,448,608,448);
    before=movie.packed;
    assert(!menu.apply(movie,true) && movie.packed==before);
    gx::Batch race;
    add(race,menus::stars,0,0,608,448,128,64,8);
    gx::Cmd depth{};
    depth.type=gx::CmdType::EfbCopy;
    depth.copy.depth=true;
    race.cmds.push_back(depth);
    before=race.packed;
    assert(!menu.apply(race,true) && race.packed==before);
    puts("Menu aspect, UV density, scissor, GPU data, title art and race/movie isolation passed");
}
