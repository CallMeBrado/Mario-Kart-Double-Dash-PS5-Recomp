// SPDX-License-Identifier: GPL-3.0-or-later
#include "player_icons.h"
#include "prompts.h"
#include "tuning.h"
#include "tuning_runtime.h"
#include "gx/render.h"
#include <cassert>
#include <cmath>
#include <cstring>

namespace gx { Batch::~Batch()=default; }

static auto sprite(uint32_t id,unsigned w,unsigned h,uint64_t hash) {
    auto t=std::make_shared<gx::TexData>();
    t->id=id;
    t->hash=hash;
    t->width=w;
    t->height=h;
    t->levels.emplace_back(w*h,0xffff00ff);
    return t;
}

static void buttons() {
    gx::Batch b;
    auto cross=sprite(1,32,32,0xd9bf097d38c295b5ULL);
    auto circle=sprite(2,32,32,0xaad5c47d89e3fd81ULL);
    auto lan=sprite(3,608,48,0x8a875cde7d925d63ULL);
    auto title=sprite(4,480,40,0x2817b7fcbac14b88ULL);
    auto other=sprite(5,32,48,cross->hash);
    b.new_textures={cross,circle,lan,title,other};
    player_icons::apply(b);
    auto &t=b.new_textures;
    for (int i=0;i<4;++i) {
        assert(t[i]->id==unsigned(i+1) && t[i]->levels.size()==1);
        assert(t[i]->levels[0].size()==t[i]->width*t[i]->height);
        assert(t[i]->levels[0][0]==0);
    }
    assert(t[4]==other && cross->levels[0][0]==0xffff00ff);
    const auto center=(t[0]->height/2)*t[0]->width+t[0]->width/2;
    assert(t[0]->levels[0][center]==0xffffffff && (t[1]->levels[0][center]&255)<80);
    assert(t[2]->levels[0][24*608+280]==0xffffffff);
    assert(t[2]->levels[0][24*608+150]==0xffff00ff);
    assert(t[2]->levels[0][24*608+350]==0xffff00ff);
    assert(t[3]->levels[0][t[3]->width/2+t[3]->width*t[3]->height/2]!=0);
}

static void rebound() {
    PadConfig t{};
    std::memcpy(t.keys,default_keys,sizeof t.keys);
    gx::Batch b;
    b.new_textures={sprite(110,32,32,0xd9bf097d38c295b5ULL),
                    sprite(111,32,32,0xaad5c47d89e3fd81ULL),
                    sprite(112,32,32,0x96226dd7b9b749cdULL)};
    tuning::driving=true;
    tuning::bindings[0]=control_word(&t);
    player_icons::apply(b);
    const auto cross=b.new_textures[0]->levels[0],circle=b.new_textures[1]->levels[0],
               stick=b.new_textures[2]->levels[0];
    b.new_textures.clear();
    std::swap(t.keys[0],t.keys[1]);
    t.swap_sticks=1;
    tuning::bindings[0]=control_word(&t);
    player_icons::apply(b);
    unsigned seen=0;
    for (const auto &tx:b.new_textures) {
        if (tx->id==110) {assert(tx->levels[0]==circle); seen|=1;}
        if (tx->id==111) {assert(tx->levels[0]==cross); seen|=2;}
        if (tx->id==112) {assert(tx->levels[0]!=stick); seen|=4;}
    }
    assert(seen==7);
    b.new_textures.clear();
    player_icons::apply(b);
    assert(b.new_textures.empty());
    b.dead_textures={110,111,112};
    player_icons::apply(b);
    tuning::driving=false;
    tuning::bindings[0]=0;
    b.dead_textures.clear();
    player_icons::apply(b);
    for (const auto &tx:b.new_textures) assert(tx->id<110 || tx->id>112);
}

static void live_styles() {
    gx::Batch b;
    b.new_textures={sprite(200,32,32,0xd9bf097d38c295b5ULL),
                    sprite(201,608,48,0x8a875cde7d925d63ULL),
                    sprite(202,480,40,0x2817b7fcbac14b88ULL),
                    sprite(203,32,32,0x69c702d3480880d3ULL)};
    player_icons::apply(b);
    const auto original=b.new_textures;
    for (int style:{STYLE_XBOX,STYLE_GC,STYLE_PS}) {
        tuning::glyphs=style;
        b.new_textures.clear();
        player_icons::apply(b);
        unsigned seen=0;
        for (const auto &t:b.new_textures) if (t->id>=200 && t->id<=203) {
            seen++;
            assert((t->levels==original[t->id-200]->levels)==(style==STYLE_PS));
            if (t->id==201) assert(t->levels.front()[150]==0xffff00ff);
        }
        assert(seen==4);
        b.new_textures.clear();
        player_icons::apply(b);
        assert(b.new_textures.empty());
    }
    b.dead_textures={200,201,202,203};
    player_icons::apply(b);
}

static void diagram(unsigned lines) {
    gx::Batch b;
    auto pad=sprite(7,176,128,0xa3b625e5d8f95423ULL);
    b.new_textures={pad,sprite(8,8,8,0x7f4deb11bc1383ceULL)};
    b.states.resize(2);
    for (unsigned i=0;i<2;++i) {
        b.states[i].proj[6]=1;
        b.states[i].tex_id[0]=7+i;
        b.states[i].num_texgens=1;
    }
    unsigned stride=gx::packed_stride(1);
    b.verts.resize((lines+1)*4);
    for (auto &v:b.verts) v.pos[0]=v.pos[1]=0; // GpuVertex leaves storage uninitialized
    b.packed.resize((b.verts.size()+2)*stride);
    for (unsigned i=0;i<=lines;++i) {
        gx::Cmd c{};
        c.type=gx::CmdType::Draw;
        c.state=i!=0;
        c.count=6;
        c.first=b.indices.size();
        c.vcount=4;
        c.vfirst=i*4;
        c.base_vertex=2;
        b.cmds.push_back(c);
        for (unsigned j:{0,1,2,0,2,3}) b.indices.push_back(c.vfirst+j);
    }
    b.verts[1].pos[0]=167;
    b.verts[3].pos[1]=122;
    player_icons::apply(b);
    assert(b.new_textures.front()!=pad);
    const bool valid=lines==15 || lines==16;
    assert(tuning::pause_guide.load()==valid);
    auto *p=b.verts[4].pos;
    auto *gpu=b.packed.data()+6*stride;
    assert((p[0]<0)==valid && std::memcmp(p,gpu,8)==0);
    // Cached textures, moving layout, then a retired ID.
    b.new_textures.clear();
    b.verts[1].pos[0]=334;
    float x=p[0];
    player_icons::apply(b);
    assert(p[0]==2*x && std::memcmp(p,gpu,8)==0);
    if (valid) {
        float old=b.verts[5].pos[0];
        PadConfig t{};
        std::memcpy(t.keys,default_keys,sizeof t.keys);
        std::swap(t.keys[5],t.keys[6]);
        t.swap_sticks=1;
        tuning::bindings[0]=control_word(&t);
        player_icons::apply(b);
        assert(b.verts[5].pos[0]>old && tuning::current_bindings()==control_word(&t));
        for (unsigned i=4;i<b.verts.size();i++) {
            auto *pos=b.verts[i].pos;
            assert(std::isfinite(pos[0]) && std::isfinite(pos[1]));
            assert(!std::memcmp(pos,b.packed.data()+(i+2)*stride,8));
        }
    }
    b.dead_textures={7,8};
    player_icons::apply(b);
    p[0]=0;
    player_icons::apply(b);
    assert(!p[0] && !tuning::pause_guide.load() && !tuning::current_bindings());
    tuning::bindings[0]=0;
}

static void dialogs() {
    char table[0x2000]{};
    std::strcpy(table+0x73a,"press the A Button.");
    std::strcpy(table+0x968,"press the A Button!"); // mismatch
    std::strcpy(table+0xcf3,"Saving complete.");
    table[0xd04]='T'; // next message
    std::strcpy(table+0x1c9d,"Press START / PAUSE\nto begin play with this number.");
    table[0x74e]='F';
    prompts::patch_messages(reinterpret_cast<uint8_t*>(table));
    assert(!std::strcmp(table+0x73a,"press Cross.") && table[0x74e]=='F');
    assert(!std::strcmp(table+0x968,"press the A Button!"));
    assert(!std::strcmp(table+0xcf3,"SAVE COMPLETE.") && table[0xd04]=='T');
    assert(!std::strcmp(table+0x1c9d,"Press Options\nto begin play with this number."));
    for (int style:{STYLE_XBOX,STYLE_GC,STYLE_PS}) {
        tuning::glyphs=style;
        prompts::patch_messages(reinterpret_cast<uint8_t*>(table));
        assert(!std::strcmp(table+0x73a,style ? "press A." : "press Cross."));
        assert(std::strstr(table+0x1c9d,pad_label(style,3)));
        assert(!std::strcmp(table+0x968,"press the A Button!") && table[0x74e]=='F');
    }
}

int main() {
    buttons();
    rebound();
    live_styles();
    dialogs();
    for (unsigned n:{14,15,16,17}) diagram(n);
    gx::Batch batch;
    auto original=std::make_shared<gx::TexData>();
    original->id=559;
    original->width=80;
    original->height=56;
    original->hash=0x6933dcd797b31557ULL;
    original->levels.emplace_back(80*56,0xffff00ff);
    auto other=std::make_shared<gx::TexData>(*original);
    other->hash++;
    other->id++;
    batch.new_textures={other,original};
    gx::PixelState s{};
    s.tex_id[0]=original->id;
    batch.states.push_back(s);
    gx::Cmd quad{};
    quad.type=gx::CmdType::Draw;
    quad.count=6;
    batch.cmds.assign(10,quad);
    player_icons::apply(batch,1440);
    assert(batch.new_textures[1]==original); // perspective
    batch.states[0].proj[6]=1;
    batch.cmds.back().count=3;
    player_icons::apply(batch,1440);
    assert(batch.new_textures[1]==original); // not all ten slots
    batch.cmds.back().count=6;
    for (int h:{448,720,900,1080,1296,1440,2160}) {
        batch.new_textures[1]=original;
        player_icons::apply(batch,h);
        const auto icon=batch.new_textures[1];
        assert(icon!=original && icon->id==original->id && icon->levels.size()==1);
        assert(icon->width*12==icon->height*17 && icon->width>=102);
        const auto &pixels=icon->levels[0];
        assert(pixels.size()==icon->width*icon->height);
        auto sample=[&](unsigned x,unsigned y) {
            return pixels[(y*icon->height/100)*icon->width+x*icon->width/100];
        };
        // Clear corners and space between handles, light touchpad, dark grip.
        assert(!sample(1,1) && !sample(98,98) && !sample(50,82));
        assert((sample(50,20)>>24)==255 && (sample(50,20)&255)>190);
        assert((sample(50,46)>>24)==255 && (sample(50,46)&255)<100);
        assert(original->levels[0][0]==0xffff00ff && batch.new_textures[0]==other);
        player_icons::apply(batch,h);
        assert(batch.new_textures[1]==icon);
    }
}
