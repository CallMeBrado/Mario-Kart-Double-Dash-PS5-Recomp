/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "tuning.h"

/* Online sessions have one local pad, even if the player is not seat 0.
 * Never combine the remote seats' motor events with the local signal. */
static inline void rumble_levels(const Tuning *t,unsigned motors,unsigned connected,
                                 int online,unsigned seat,uint8_t levels[4])
{
    if (online) motors=seat<8 ? (motors>>seat)&1u : 0;
    for (unsigned i=0;i<4;i++)
        levels[i]=(connected&motors&(1u<<i)) ? (uint8_t)((t->pad[i].rumble*255+50)/100) : 0;
}
