/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "../guest/pads.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cstdio>
#include <initializer_list>

int main()
{
    assert(menu_axes(0,PAD_UP,1)==0x0036);
    assert(menu_axes(0,PAD_DOWN,1)==0x00ca);
    assert(menu_axes(0,PAD_LEFT,1)==0xca00);
    assert(menu_axes(0,PAD_RIGHT,1)==0x3600);
    assert(menu_axes(0,PAD_LEFT|PAD_DOWN,2)==0xdada);
    assert(menu_axes(0,PAD_RIGHT|PAD_UP,0)==0x4545);
    assert(menu_axes(0,PAD_LEFT|PAD_RIGHT|PAD_UP|PAD_DOWN,1)==0);
    assert(menu_axes(0x7f00,PAD_LEFT|PAD_UP,1)==0x7f36);
    assert(menu_axes(0x00fc,PAD_RIGHT|PAD_UP,1)==0x36fc);
    assert(menu_axes(0x1223,PAD_DOWN|PAD_LEFT,1)==0x1223);
    assert(menu_axes(0,PAD_A|PAD_START,1)==0);
    const AppPad idle{0, 128, 128, 128, 128, 0, 0, 1};
    const struct { uint32_t buttons; uint16_t result; } cases[] = {
        {0x4000, PAD_A}, {0x2000, PAD_B}, {0x8000, PAD_X}, {0x1000, PAD_Y},
        {2, 0}, {4, 0}, {8, PAD_START}, {0x10, PAD_UP}, {0x20, PAD_RIGHT},
        {0x40, PAD_DOWN}, {0x80, PAD_LEFT}, {0x400, 0}, {0x800, PAD_Z},
        {0x100, PAD_L}, {0x200, PAD_R}, {0x300, PAD_L | PAD_R},
        {0x100000, 0}, {0xcb10, PAD_X | PAD_A | PAD_Z | PAD_L | PAD_R | PAD_UP}
    };
    for (auto row : cases) {
        AppPad p = idle;
        p.buttons = row.buttons;
        PadState out = game_pad(p);
        assert(out.connected && out.buttons == row.result);
        assert(out.trig_l == 0 && out.trig_r == 0);
    }
    AppPad p = idle;
    p.l2 = 233;
    p.r2 = 234;
    PadState out = game_pad(p);
    assert(out.trig_l == 233 && out.trig_r == 234 && out.buttons == PAD_R);
    p.l2 = 255;
    p.r2 = 31;
    assert(game_pad(p).buttons == PAD_L);
    // R1 never forces a drift. L2/R2 register even before full travel,
    // and releasing a trigger while holding R1 releases only the drift.
    p.l2 = 98;
    p.r2 = 107;
    for (unsigned trigger : {0x100u,0x200u}) {
        p.buttons = 0x800 | trigger;
        out = game_pad(p);
        assert(out.buttons == (PAD_Z | (trigger == 0x100 ? PAD_L : PAD_R)));
        assert(out.trig_l == p.l2 && out.trig_r == p.r2);
        p.buttons = 0x800;
        assert(game_pad(p).buttons == PAD_Z);
    }
    p.l2 = p.r2 = 255;
    p.buttons = 0;
    assert(game_pad(p).buttons == (PAD_L | PAD_R));

    PadState last{};
    for (int i = 0; i < 256; ++i) {
        p.lx = p.ly = p.rx = p.ry = static_cast<uint8_t>(i);
        out = game_pad(p);
        if (i == 0) {
            assert(out.stick_x == 53 && out.stick_y == 197);
            assert(out.cstick_x == 28 && out.cstick_y == 228);
        } else {
            assert(out.stick_x >= last.stick_x && out.stick_y <= last.stick_y);
            assert(out.cstick_x >= last.cstick_x && out.cstick_y <= last.cstick_y);
        }
        if (i == 112) assert(out.stick_x == 109 && out.stick_y == 161);
        if (i >= 113 && i <= 143) {
            assert(out.stick_x == 128 && out.stick_y == 128);
            assert(out.cstick_x == 128 && out.cstick_y == 128);
        }
        if (i == 144) assert(out.stick_x == 147 && out.stick_y == 95);
        last = out;
    }
    assert(last.stick_x == 203 && last.stick_y == 59);
    assert(last.cstick_x == 228 && last.cstick_y == 28);

    AppPad slots[] = {idle, idle, idle, idle};
    uint16_t expected[] = {PAD_A, PAD_B, PAD_X, PAD_Y};
    slots[0].buttons = 0x4000;
    slots[1].buttons = 0x2000;
    slots[2].buttons = 0x8000;
    slots[3].buttons = 0x1000;
    for (int i = 0; i < 4; ++i) assert(game_pad(slots[i]).buttons == expected[i]);
    slots[1].connected = 0;
    slots[1].l2 = 255;
    slots[1].lx = 0;
    out = game_pad(slots[1]);
    assert(!out.connected && !out.buttons && !out.trig_l && out.stick_x == 128);
    assert(game_pad(slots[2]).buttons == PAD_X);
    std::puts("DualSense to GameCube mappings passed.");
}
