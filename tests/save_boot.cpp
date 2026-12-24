// SPDX-License-Identifier: GPL-3.0-or-later
// Host-only guest save/load probe for tests/save_boot.py.
#ifdef __PROSPERO__
#error This test must never run on the console.
#endif
#include "app.h"
#include "player_menu.h"
#include "runtime.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

// GM4E01 SystemRecord + 4 feeds tstSecretKart. Seed this field only for
// creation, before SystemFile::fetch serializes the record normally.
// On load, observe it after SystemFile::store has restored the record.
static constexpr uint32_t unlocks=0x803bc1c4;
static unsigned seed;
static std::atomic<unsigned> writes;
static std::atomic<int> restored{-1};

extern "C" void __real_fn_801D5A60(CPU *);
extern "C" void __real_fn_801D5CBC(CPU *);
extern "C" void __wrap_fn_801D5A60(CPU *cpu) {
    if (seed) mem_w16(unlocks,seed);
    __real_fn_801D5A60(cpu);
    ++writes;
}
extern "C" void __wrap_fn_801D5CBC(CPU *cpu) {
    __real_fn_801D5CBC(cpu);
    restored=mem_r16(unlocks);
}

int main(int argc,char **argv) {
    using namespace std::chrono;
    if (argc!=5) return 2;
    const int user=std::atoi(argv[1]);
    const int expected=std::atoi(argv[2]);
    if (!std::strcmp(argv[3],"create")) seed=expected;
    static uint32_t pixels[1920*1080];
    AppPad pads[4]={{0,128,128,128,128,0,0,1}};
    app_init(argv[4],"data",60);
    app_save_user(user);
    const auto start=steady_clock::now();
    bool menu=false;
    while (steady_clock::now()-start<seconds(35)) {
        const auto now=steady_clock::now();
        auto ms=duration_cast<milliseconds>(now-start).count();
        // Accept the slot A creation prompt, then advance to player select.
        pads[0].buttons=(ms>8500 && ms%1400<240) ? 0x4000 : 0;
        app_frame(pixels,1920,duration_cast<microseconds>(now.time_since_epoch()).count(),pads);
        if (ms>10000 && selected_player(pixels,1920)==1) {
            menu=true;
            break;
        }
        std::this_thread::sleep_until(now+microseconds(16667));
    }
    app_shutdown();
    const bool ok=menu && (seed ? writes>0 : restored==expected && !writes);
    std::printf("user %d %s menu=%d writes=%u loaded=%d expected=%d\n",
                user,argv[3],int(menu),writes.load(),restored.load(),expected);
    std::fflush(nullptr);
    std::_Exit(ok ? 0 : 1); // Detached guest workers live until process exit.
}
