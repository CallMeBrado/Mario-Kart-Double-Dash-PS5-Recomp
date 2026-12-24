// SPDX-License-Identifier: GPL-3.0-or-later
#include "player_icons.h"
#include "gx/render.h"
#include <cassert>

namespace gx { Batch::~Batch()=default; }

int main() {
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
