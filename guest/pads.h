/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "app.h"
#include "hw/pad.h"
#include <algorithm>

// JUT reads a big-endian pair of signed, already clamped axes. Give
// the real stick priority on each axis and cancel opposite directions.
inline uint16_t menu_axes(uint16_t axes,uint16_t keys,unsigned mode)
{
    const int max=mode==1 ? 54 : mode==2 ? 38 : 69;
    const int x=!!(keys&PAD_RIGHT)-!!(keys&PAD_LEFT);
    const int y=!!(keys&PAD_UP)-!!(keys&PAD_DOWN);
    if (!(axes&0xff00)) axes|=uint16_t(uint8_t(x*max))<<8;
    if (!(axes&0x00ff)) axes|=uint8_t(y*max);
    return axes;
}

// Pure conversion for each SI channel. Never carry buttons across a disconnect.
inline PadState game_pad(AppPad p, int dead_zone=15, int sensitivity=100)
{
    PadState out{};
    if (!p.connected) return out;
    out.connected = true;
    // Raw ScePad button bits as used by Pokopia's ps5/compat/include/orbis/Pad.h.
    constexpr struct { uint32_t dualsense; uint16_t gamecube; } map[] = {
        {0x0008, PAD_START},
        {0x0010, PAD_UP},    {0x0020, PAD_RIGHT},
        {0x0040, PAD_DOWN},  {0x0080, PAD_LEFT},
        {0x0100, PAD_L},     {0x0200, PAD_R}, // L2/R2 drift
        {0x0800, PAD_Z}, // R1 switches drivers
        {0x1000, PAD_Y},     {0x2000, PAD_B},
        {0x4000, PAD_A},     {0x8000, PAD_X},
    };
    for (auto binding : map)
        if (p.buttons & binding.dualsense) out.buttons |= binding.gamecube;

    // The game reads digital clicks for drift. Honor short taps latched by
    // the poller above, pass travel through and also support analog-only pads.
    out.trig_l = p.l2;
    out.trig_r = p.r2;
    if (out.trig_l >= 234) out.buttons |= PAD_L;
    if (out.trig_r >= 234) out.buttons |= PAD_R;

    // The game already clamps and quantizes its main stick. Map travel past
    // the dead zone onto the useful offsets measured by the upstream project
    // (mariokartdd-recomp/src/controls.cpp and docs/dev/controls.md).
    auto axis = [](uint8_t raw, bool invert, int first, int last, int dead=15,
                   int response=100) -> uint8_t {
        int delta = int(raw) - 128;
        int distance = delta < 0 ? -delta : delta;
        if (distance <= dead) return 128;
        int span = (delta < 0 ? 128 : 127) - dead - 1;
        // For normalized travel x, use x + (response/100 - 1)*x*(1-x).
        // This changes the initial steering slope while keeping the first
        // steering step and full lock available at every sensitivity.
        int travel = distance - dead - 1;
        int scaled = travel * (100*span + (response-100)*(span-travel));
        int range = 100*span*span;
        int offset = first + (scaled * (last-first) + range/2) / range;
        return static_cast<uint8_t>(128 + ((delta < 0) != invert ? -offset : offset));
    };
    dead_zone = std::clamp(dead_zone,0,32);
    out.stick_x  = axis(p.lx, false, 19, 75, dead_zone, std::clamp(sensitivity,50,150));
    out.stick_y  = axis(p.ly, true,  33, 69, dead_zone);
    out.cstick_x = axis(p.rx, false,  1, 100);
    out.cstick_y = axis(p.ry, true,   1, 100);
    return out;
}
