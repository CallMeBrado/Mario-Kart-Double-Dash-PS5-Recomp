/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "../guest/pads.h"
#include "../guest/tuning_runtime.h"
#include "rumble.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cstdio>
#include <initializer_list>

static void test_response()
{
    AppPad pad{0x4000,128,128,128,128,81,92,1};
    for (int raw=0;raw<=255;raw++) {
        pad.lx=pad.ly=pad.rx=pad.ry=uint8_t(raw);
        auto original=[raw](int lo,int hi,bool invert) {
            const int d=raw<128 ? 128-raw : raw-128;
            if (d<=15) return 128;
            const int span=(raw<128 ? 128 : 127)-16;
            const int v=lo+((d-16)*(hi-lo)+span/2)/span;
            return 128+((raw<128)!=invert ? -v : v);
        };
        auto p=game_pad(pad);
        assert(p.stick_x==original(19,75,false) && p.stick_y==original(33,69,true));
        assert(p.cstick_x==original(1,100,false) && p.cstick_y==original(1,100,true));
    }

    for (int dead=0;dead<=32;dead++) {
        for (int sensitivity=50;sensitivity<=150;sensitivity++) {
            int previous=0;
            for (int raw=0;raw<=255;raw++) {
                pad.lx=pad.ly=uint8_t(raw);
                auto p=game_pad(pad,dead,sensitivity);
                assert(int(p.stick_x)>=previous);
                previous=p.stick_x;
                bool center=raw>=128-dead && raw<=128+dead;
                assert((p.stick_x==128)==center && (p.stick_y==128)==center);
                if (raw==0) assert(p.stick_x==53 && p.stick_y==197);
                if (raw==255) assert(p.stick_x==203 && p.stick_y==59);
                assert(p.stick_y==game_pad(pad,dead,100).stick_y);
                assert(p.buttons==PAD_A && p.trig_l==81 && p.trig_r==92);
                assert(p.cstick_x==228 && p.cstick_y==28);
            }
        }
    }

    pad.lx=200;
    assert(game_pad(pad,15,50).stick_x < game_pad(pad).stick_x);
    assert(game_pad(pad,15,150).stick_x > game_pad(pad).stick_x);
    assert(game_pad(pad,-5,-20).stick_x==game_pad(pad,0,50).stick_x);
    assert(game_pad(pad,400,500).stick_x==game_pad(pad,32,150).stick_x);
    AppPad slots[4]={pad,pad,pad,pad};
    slots[1].lx=56;
    slots[2].lx=160;
    slots[3].connected=0;
    assert(game_pad(slots[0],32,150).stick_x>128);
    assert(game_pad(slots[1],32,150).stick_x<128);
    assert(game_pad(slots[2],32,150).stick_x==128);
    assert(!game_pad(slots[3],0,150).connected && game_pad(slots[3],0,150).stick_x==128);
}

static void test_layouts()
{
    Tuning t{};
    for (int i=0;i<4;i++) {
        auto &pad=t.pad[i];
        pad_defaults(&pad);
        if (i&1) pad_layout(&pad,LAYOUT_MODERN);
        tuning::bindings[i]=control_word(&pad);
    }
    tuning::driving=true;
    for (unsigned i=0;i<4;i++) {
        auto map=tuning::current_bindings(i);
        AppPad p{0,128,128,128,128,0,0,1};
        for (int n=0;n<256;n++) {
            p.r2=n;
            auto result=game_pad(p,15,100,map);
            if (i&1) {
                assert(bool(result.buttons&PAD_A)==(n>=MODERN_TRIGGER));
                assert(!result.trig_r && !(result.buttons&PAD_R));
            } else assert(bool(result.buttons&PAD_R)==(n>=CLASSIC_TRIGGER));
        }
        p.r2=0;
        for (unsigned j=0;j<BIND_COUNT;j++) {
            p.buttons=1u<<t.pad[i].keys[j];
            AppPad classic=p;
            classic.buttons=1u<<default_keys[j];
            assert(game_pad(p,15,100,map).buttons==game_pad(classic).buttons);
        }
    }
    tuning::driving=false;
    for (int i=0;i<4;i++) assert(!tuning::current_bindings(i));
    // RaceDirector may still report racing during pause, or stop before
    // the diagram fades. In both cases menus use the normal face buttons.
    pad_rebind(&t.pad[2],0,15);
    tuning::bindings[2]=control_word(&t.pad[2]);
    for (int phase=0;phase<8;phase++) {
        tuning::driving=phase&1;
        tuning::native_pause=phase&2;
        tuning::pause_guide=phase&4;
        for (int i=0;i<4;i++) {
            const auto map=tuning::current_bindings(i);
            assert(map==(phase==1 ? control_word(&t.pad[i]) : 0));
            if (phase==1) continue;
            AppPad p{0x4000,128,128,128,128,0,0,1};
            assert(game_pad(p,15,100,map).buttons==PAD_A);
            p.buttons=0x2000;
            assert(game_pad(p,15,100,map).buttons==PAD_B);
            p.buttons=0x200;
            p.r2=255;
            assert(!(game_pad(p,15,100,map).buttons&PAD_A));
        }
    }
    tuning::native_pause=tuning::pause_guide=false;
    assert(tuning::current_bindings(1)==control_word(&t.pad[1]));
    tuning::driving=false;
    PadState slots[4];
    for (auto &p:slots) p.connected=true;
    slots[1].buttons=PAD_START|PAD_R;
    assert(shared_pause(slots,1,0,false)==0 && !slots[0].buttons);
    assert(shared_pause(slots,2,0,false)==1 && slots[0].buttons==PAD_START);
    slots[0].buttons=0;
    slots[1].buttons=PAD_A|PAD_DOWN|PAD_R;
    assert(shared_pause(slots,2,1,true)==1 && slots[0].buttons==(PAD_A|PAD_DOWN));
    slots[1].connected=false;
    assert(shared_pause(slots,2,1,true)==0);
    uint8_t levels[4]={};
    t.pad[0].rumble=100; t.pad[2].rumble=0;
    tuning::motor(0,1); tuning::motor(2,1); tuning::motor(0,2);
    assert(tuning::read_motors()==5 && tuning::read_motors()==4);
    tuning::motor(2,0);
    assert(!tuning::read_motors());
    rumble_levels(&t,15,7,0,0,levels);
    assert(levels[0]==255 && levels[1]==179 && !levels[2] && !levels[3]);
    for (unsigned seat=0;seat<8;seat++) {
        rumble_levels(&t,255^(1u<<seat),15,1,seat,levels);
        for (auto v:levels) assert(!v);
        rumble_levels(&t,1u<<seat,15,1,seat,levels);
        assert(levels[0]==255 && !levels[1] && !levels[2] && !levels[3]);
    }
}

int main()
{
    test_layouts();
    test_response();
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
    PadConfig config{};
    std::copy(default_keys,default_keys+BIND_COUNT,config.keys);
    config.trigger=130; config.right_dead=30;
    std::swap(config.keys[0],config.keys[6]);
    AppPad custom{0,128,128,150,128,0,140,1};
    auto mapped=game_pad(custom,15,100,control_word(&config));
    assert(mapped.buttons==PAD_A && !mapped.trig_r && mapped.cstick_x==128);
    custom.buttons=0x4000; custom.r2=65;
    config.swap_sticks=1;
    mapped=game_pad(custom,15,100,control_word(&config));
    assert(mapped.buttons==PAD_R && mapped.trig_r==255 && mapped.stick_x>128);
    int16_t signal[]={1000,-1000};
    tuning::sound=0x643200;
    tuning::mix(signal,2,8,0x4b9840,true);
    assert(signal[0]==500 && signal[1]==-500);
    tuning::mix(signal,2,9,0x450ae0,false);
    assert(signal[0]==500);
    tuning::mix(signal,2,16,0x4000,true);
    assert(!signal[0] && !signal[1]);
    std::puts("DualSense mapping, trigger, stick and channel gains passed.");
}
