// SPDX-License-Identifier: GPL-3.0-or-later
#include "pads.h"
#include "runtime.h"
#include "tuning_runtime.h"
#include "prompts.h"

namespace {
// GM4E01 JUTGamePad::read builds the menu's held, pressed and repeat
// directions before PadMgr packs these same samples for driving.
constexpr uint32_t status=0x803a4d6c;
struct MenuRead {
    uint16_t axes[4];
    unsigned changed;
};
MenuRead *reading;
}

extern "C" {
// Observe GM4E01 PADControlMotor before its four-port hardware filter.
// Keep the original call, including all of its SI side effects.
void __real_fn_800EDC30(CPU *);
void __wrap_fn_800EDC30(CPU *c) {
    tuning::motor(c->r[3],c->r[4]);
    __real_fn_800EDC30(c);
}

void __real_fn_8001DD10(CPU *);
void __real_fn_800EFF3C(CPU *);

void __wrap_fn_8001DD10(CPU *c) {
    // The compact split-screen pause menu has no controller diagram.
    // Read GM4E01 PauseManager::mIsPause on the guest input thread.
    const unsigned players=tuning::local_players.load(std::memory_order_relaxed);
    tuning::split_pause.store(players>=2 && players<=4 && mem_r8(0x803cb6dc)!=0,
                              std::memory_order_relaxed);
    // Only the guest thread edits guest memory while the game is running.
    static unsigned previous_style;
    const unsigned style=tuning::glyphs.load(std::memory_order_relaxed);
    if (style!=previous_style) {
        prompts::patch_messages(mem_ptr(prompts::message_base));
        previous_style=style;
    }
    MenuRead sample{};
    auto previous=reading;
    reading=&sample;
    __real_fn_8001DD10(c);
    reading=previous;
    for (unsigned i=0;i<4;i++)
        if (sample.changed&(1u<<i)) mem_w16(status+12*i+2,sample.axes[i]);
}

void __wrap_fn_800EFF3C(CPU *c) {
    // Only the SIProbe call immediately after the menu's PADClamp.
    const unsigned i=c->r[3];
    if (c->lr==0x8001dda0 && i<4 && reading && !(reading->changed&(1u<<i))) {
        const uint32_t pad=status+12*i;
        const auto keys=mem_r16(pad);
        if ((keys&15) && !mem_r8(pad+10)) {
            const auto axes=mem_r16(pad+2);
            reading->axes[i]=axes;
            reading->changed|=1u<<i;
            mem_w16(pad+2,menu_axes(axes,keys,mem_r32(c->r[13]-0x7fb4)));
        }
    }
    __real_fn_800EFF3C(c);
}
}
