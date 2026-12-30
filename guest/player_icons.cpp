// SPDX-License-Identifier: GPL-3.0-or-later
#include "player_icons.h"
#include "prompts.h"
#include "tuning_runtime.h"
#include "gx/render.h"
#include <algorithm>
#include <unordered_map>
#include <utility>

namespace player_icons {
namespace {
#include "dualsense_rgb.h"
static_assert(sizeof rgb==1200*800*3+1);

// GM4E01 uses the same full-UV sprite ten times. Match its content hash
// rather than its resource ID, which depends on the order of decoding.
constexpr uint64_t controller=0x6933dcd797b31557ULL;
bool player_menu(const gx::Batch &batch, uint32_t id) {
    unsigned pads=0;
    for (const auto &cmd:batch.cmds) {
        if (cmd.type!=gx::CmdType::Draw || cmd.count!=6 || cmd.prim ||
            cmd.state>=batch.states.size()) continue;
        const auto &s=batch.states[cmd.state];
        if (s.proj[6] && s.tex_id[s.bp[0x28]&7]==id) ++pads;
    }
    return pads==10;
}

// Map the supplied art into the existing icon cell with a small gutter
// around the handles. Integrate coverage before straight-alpha sampling
// so that the white background stays clear at each render resolution.
void fill(gx::TexData &texture,int height,bool diagram) {
    const unsigned step=diagram ? (height>=1296 ? 1 : height>=720 ? 2 : 3) :
                        height>=2160 ? 2 : height>=1296 ? 3 :
                        height>=900 ? 4 : height>=720 ? 6 : 8;
    texture.width=816/step;
    texture.height=576/step;
    auto &pixels=texture.levels.emplace_back(texture.width*texture.height);
    if (step==1) {
        // The large pause diagram can use one source pixel per texel.
        for (unsigned y=0;y<texture.height;++y) for (unsigned x=0;x<texture.width;++x) {
            const auto *p=rgb+3*((108+y)*1200+225+x);
            unsigned a=std::clamp(251-std::min({p[0],p[1],p[2]}),0,12);
            if (a) pixels[y*texture.width+x]=p[0] | p[1]<<8 | p[2]<<16 | ((255*a+6)/12)<<24;
        }
        return;
    }
    for (unsigned y=0;y<texture.height;++y) for (unsigned x=0;x<texture.width;++x) {
        unsigned r=0,g=0,b=0,a=0;
        for (unsigned j=0;j<step;++j) for (unsigned i=0;i<step;++i) {
            const auto *p=rgb+3*((108+y*step+j)*1200+225+x*step+i);
            const unsigned coverage=std::clamp(251-std::min({p[0],p[1],p[2]}),0,12);
            r+=p[0]*coverage;
            g+=p[1]*coverage;
            b+=p[2]*coverage;
            a+=coverage;
        }
        if (a) {
            unsigned samples=12*step*step;
            unsigned alpha=(255*a+samples/2)/samples;
            pixels[y*texture.width+x]=r/a | (g/a)<<8 | (b/a)<<16 | alpha<<24;
        }
    }
}
}

bool reserved(const gx::TexData &t) {
    return t.hash==controller || prompts::is_diagram(t) || prompts::is_button(t) ||
           t.hash==0x7f4deb11bc1383ceULL; // pause guide line texture
}

extern "C" const unsigned char *guest_controller_art() { return rgb; }

void apply(gx::Batch &batch, int height) {
    prompts::apply(batch,height);
    static std::unordered_map<uint32_t,bool> icons;
    static int previous;
    int style=tuning::glyphs.load(std::memory_order_relaxed);
    auto draw=[&](uint32_t id,bool diagram) {
        auto icon=std::make_shared<gx::TexData>();
        icon->id=id;
        icon->hash=diagram ? 0xa3b625e5d8f95423ULL : controller;
        fill(*icon,height,diagram);
        prompts::label_controller(*icon,style);
        return icon;
    };
    std::unordered_map<uint32_t,bool> pending;
    if (style!=previous) pending=icons;
    for (auto &tex:batch.new_textures) {
        pending.erase(tex->id);
        icons.erase(tex->id);
        const bool diagram=prompts::is_diagram(*tex);
        if (!diagram && (tex->width!=80 || tex->height!=56 || tex->hash!=controller ||
                         !player_menu(batch,tex->id))) continue;
        // The guest's cached TexData is immutable. Retain the binding
        // and lifetime, including across frames coalesced by the receiver.
        icons[tex->id]=diagram;
        tex=draw(tex->id,diagram);
    }
    for (auto id:batch.dead_textures) { icons.erase(id); pending.erase(id); }
    for (auto &[id,diagram]:pending) batch.new_textures.push_back(draw(id,diagram));
    previous=style;
}
}
