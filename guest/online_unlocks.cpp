// SPDX-License-Identifier: GPL-3.0-or-later
#include "online_unlocks.h"
#include "runtime.h"
#include <atomic>

namespace {
// GM4E01 SystemRecord, after the game has loaded the active memory card.
// Both halfwords fit into one snapshot. Never read guest RAM from the UI.
std::atomic<unsigned> unlocks{0};
}

void net_refresh_unlocks(void) {
    unlocks.store(mem_r32(0x803bc1c4),std::memory_order_relaxed);
}

unsigned net_driver_mask(void) {
    // The last two pairs are tested in the menu at 0x80163A84.
    const unsigned flags=unlocks.load(std::memory_order_relaxed);
    unsigned mask=0x1fffe; // drivers 1..16
    if (flags&1) mask|=3u<<17; // Toad and Toadette
    if (flags&2) mask|=3u<<19; // King Boo and Petey Piranha
    return mask;
}

unsigned net_kart_mask(void) {
    // SystemRecord::tstSecretKart (0x801DBC90) maps kart IDs 8..20
    // to a non-sequential set of bits in the first halfword.
    static constexpr unsigned bits[]={6,2,8,1,7,0,9,3,4,5,11,10,12};
    const unsigned flags=unlocks.load(std::memory_order_relaxed)>>16;
    unsigned mask=0xff; // stock karts 0..7
    for (unsigned id=8;id<=20;id++)
        if (flags&(1u<<bits[id-8])) mask|=1u<<id;
    return mask;
}
