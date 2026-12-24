// SPDX-License-Identifier: GPL-3.0-or-later
#include "netplay.h"
#include "finish_clock.h"
#include "runtime.h"
#include <initializer_list>

// Only the GM4E01 game thread touches guest memory. The normal VS mode
// still owns the entire race, including collision, item and finish logic.
namespace {
constexpr uint32_t info=0x803b145c;
bool valid(uint32_t p) { return !(p&3) && p>=0x80000000u && p<0x817fc000u; }
struct Run {
    NetPlan plan{};
    bool course=false, seeded=false, grid=false;
    unsigned steps=0;
    FinishClock finish{};
    uint16_t frame[8]{};
} run;
bool versus() {
    return mem_r32(info+8)==3 && !mem_r32(info+0x28) &&
           mem_r16(info+0x1c)==run.plan.size && mem_r16(info+0x1e)==run.plan.size &&
           mem_r16(info+0x20)==1 && mem_r16(info+0x22)==1 &&
           mem_r16(info+0x114)==run.plan.seat;
}

// An edge on an existing virtual pad lasts one scene update. Restore the
// original bits so other parts of the game cannot see menu navigation.
void confirm(CPU *c, void (*calc)(CPU *), unsigned ports) {
    uint32_t edge[4]{},old[4]{};
    for (unsigned i=0;i<ports;i++) {
        auto pad=mem_r32(0x803527f8+4*i);
        if (!valid(pad)) continue;
        edge[i]=pad+0x1c;
        old[i]=mem_r32(edge[i]);
        mem_w32(edge[i],0x100);
    }
    calc(c);
    for (unsigned i=0;i<ports;i++) if (edge[i]) mem_w32(edge[i],old[i]);
}
}

extern "C" {
void __real_fn_801598DC(CPU *);
void __real_fn_8016A470(CPU *);
void __real_fn_801CEC6C(CPU *);
void __real_fn_80187980(CPU *);
void __real_fn_801CCEE0(CPU *);
void fn_8018C904(CPU *);
void fn_801A05B8(CPU *);
void __real_fn_8019F74C(CPU *);
void __real_fn_801D1410(CPU *);

static void leave_race(CPU *c) {
    CPU saved=*c;
    c->r[4]=7; // RaceDirector::setPhaseWait, return to player selection
    c->r[5]=c->r[6]=1;
    c->r[7]=30;
    fn_801A05B8(c);
    *c=saved;
}

void __wrap_fn_801598DC(CPU *c) {
    const auto scene=c->r[3];
    const auto state=mem_r32(scene+0x20e0);
    net_menu(state==1);
    static unsigned wait;
    NetPlan plan;
    if (!net_plan(&plan)) {
        wait=0;
        return __real_fn_801598DC(c);
    }
    if (state==1 && (!run.plan.seed || run.plan.seed!=plan.seed)) {
        run=Run{plan};
        wait=18; // SI needs time to connect the other ports.
    }
    if (run.plan.seed!=plan.seed || wait) {
        if (wait) --wait;
        return __real_fn_801598DC(c);
    }
    switch (state) {
    // Enter the standard two-pad VS route. RaceApp configures the complete
    // network field after the game has finalized local menu choices.
    case 1: mem_w32(scene+0x20f4,1); break;
    case 4: mem_w32(scene+0x20f8,0); break;
    case 7:
        mem_w32(scene+0x2100,1); // VS, 100cc
        mem_w32(scene+0x2104,1);
        break;
    case 13:
        for (unsigned i=0;i<2;i++) {
            const auto entry=scene+i*0x1c;
            if (!mem_r32(entry+0x2144))
                mem_w32(entry+0x212c,2*i+(mem_r32(entry+0x2138)!=0xffffffffu));
        }
        break;
    default: return __real_fn_801598DC(c);
    }
    wait=14;
    confirm(c,__real_fn_801598DC,state==13 ? 2 : 1);
}

void __wrap_fn_8016A470(CPU *c) {
    static unsigned wait;
    NetPlan plan;
    if (net_plan(&plan) && run.plan.seed==plan.seed && !run.course &&
        mem_r32(c->r[3]+0x338)==1) {
        if (!wait) {
            wait=15;
            return confirm(c,__real_fn_8016A470,1);
        }
        --wait;
    } else wait=0;
    __real_fn_8016A470(c);
}

void __wrap_fn_801CEC6C(CPU *c) {
    NetPlan plan;
    if (c->lr==0x8016b2f4 && net_plan(&plan) && run.plan.seed==plan.seed &&
        !run.course && plan.track>=1 && plan.track<=16) {
        const unsigned row=plan.track-1;
        c->r[3]=mem_r32(0x803322e8+12*row);
        c->r[4]=2; // Single-camera course assets.
        mem_w32(c->r[13]-0x5c78,row/4);
        mem_w32(c->r[13]-0x5c74,row%4);
        run.course=true;
    }
    __real_fn_801CEC6C(c);
}

void __wrap_fn_801CCEE0(CPU *c) {
    // RaceApp::call sees the final shuffled grid and a copy of local
    // preferences. Normalize only this race, leaving both cards alone.
    NetPlan plan;
    if (c->lr==0x8016b6cc && net_plan(&plan) && plan.seed==run.plan.seed &&
        run.course && mem_r32(info+8)==3 && mem_r16(info+0x1c)==2 &&
        mem_r16(info+0x22)==2 && !mem_r32(info+0x28)) {
        // Native LAN field layout with one local camera. Each team uses
        // a stock kart, front driver and partner available on fresh cards.
        static constexpr unsigned teams[8][3]={
            {0,7,8},{4,5,6},{2,11,12},{5,1,2},
            {3,4,3},{6,9,10},{1,13,14},{7,15,16}
        };
        mem_w16(info+0x1c,plan.size);
        mem_w16(info+0x1e,plan.size);
        mem_w16(info+0x20,1);
        mem_w16(info+0x22,1);
        mem_w16(info+0x24,0);
        mem_w16(info+0x114,plan.seat);
        mem_w8(info+0x11c,0);
        mem_w32(info+4,plan.seed);
        mem_w32(info+0x10,1);
        mem_w32(info+0x14,0);
        mem_w16(info+0x18,0);
        mem_w8(info+0x2c,0);
        for (unsigned i=0;i<plan.size;i++) {
            mem_w16(info+0xf0+2*i,i);
            mem_w16(info+0x100+2*i,0);
            CPU setup=*c;
            setup.r[3]=info;
            setup.r[4]=i;
            setup.r[5]=teams[i][0];
            setup.r[6]=teams[i][1];
            setup.r[7]=mem_r32(0x80352808+4*i);
            setup.r[8]=teams[i][2];
            setup.r[9]=0;
            fn_8018C904(&setup);
        }
    }
    __real_fn_801CCEE0(c);
}

void __wrap_fn_80187980(CPU *c) {
    NetPlan plan;
    if (net_plan(&plan) && run.plan.seed==plan.seed && run.course && !run.seeded) {
        if (c->r[4]!=info || !versus()) net_fail("Could not prepare a matching VS grid.");
        else {
            mem_w32(info+4,plan.seed);
            run.seeded=true;
        }
    }
    __real_fn_80187980(c);
}

void __wrap_fn_8019F74C(CPU *c) {
    if (run.seeded && net_ports()) {
        const auto mgr=mem_r32(0x803cb7e8);
        const auto phase=mem_r32(c->r[3]+12);
        if (!valid(mgr) || mem_r32(mgr+0x18)!=c->r[3] || mem_r32(mgr+0x38)!=info ||
            !versus()) {
            run={};
            net_fail("Race setup changed. Return to player selection.");
        } else if (phase==17) {
            if (!run.grid) run.grid=net_grid();
            unsigned done=0,ranks=0,first=0,check=0;
            for (unsigned i=0;i<run.plan.size;i++) {
                const auto k=mem_r32(mgr+0x48+4*i);
                if (!valid(k)) { net_fail("Kart data unavailable."); break; }
                const unsigned rank=mem_r32(k+0x88);
                done+=mem_r8(k+0x29)!=0;
                if (rank && rank<=run.plan.size) ranks|=1u<<(rank-1);
                if (rank==1) first=i;
                // Compare positions, lap and race order, independent of the
                // camera, interpolation and different guest heap addresses.
                for (unsigned offset:{0x5cu,0x60u,0x64u,0x2cu,0x88u})
                    check=check*16777619u ^ mem_r32(k+offset);
            }
            const unsigned tick=run.steps++;
            if (!(tick%30)) net_check(check*16777619u ^ done);
            const bool ranked=ranks==(1u<<run.plan.size)-1;
            const unsigned seconds=run.finish.update(tick,ranked ? done : 0);
            const bool expired=run.finish.expired(tick);
            if (expired && !ranked) {
                net_fail("Could not verify the finishing order.");
            } else if (expired || (done+1>=run.plan.size && ranked)) {
                net_countdown(0);
                net_finish(first);
                // The native game would wait for all but the last kart.
                // Leave the unfinished race behind the results panel.
                if (expired) leave_race(c);
                run={};
            } else if (seconds) net_countdown(seconds);
        }
    } else if (run.seeded) {
        // Only the machine that left the session takes this path. Use
        // the game's own quit-to-player-select fade rather than leaving
        // a one-camera VS race running without its input stream.
        if (mem_r32(c->r[3]+12)==17 && versus()) leave_race(c);
        run={};
    }
    __real_fn_8019F74C(c);
}

void __wrap_fn_801D1410(CPU *c) {
    // PadMgr calls expand once per port in ascending order. Exchange the
    // game's own two-byte packed data instead of sampling rendered frames.
    const unsigned i=c->r[30];
    if (run.grid && i<run.plan.size && (c->lr==0x801dc23c || c->lr==0x801dc288) &&
        mem_r32(0x80352808+4*i)==c->r[3]) {
        if (!i) {
            if (!net_input(mem_r16(c->r[4]) & 0xff7f,run.frame)) run.grid=false;
            const unsigned cpus=net_cpus();
            // The game creates a RivalKart for each racer. Switch the
            // body's control flags before any pad for this tick expands.
            for (unsigned j=0;run.grid && cpus && j<run.plan.size;j++) if (cpus&(1u<<j)) {
                auto ctrl=mem_r32(0x803cc588);
                auto body=valid(ctrl) ? mem_r32(ctrl+0xa0+4*j) : 0;
                if (!valid(body)) { net_fail("CPU driver unavailable."); break; }
                mem_w32(body+0x578,mem_r32(body+0x578)|0xcu);
                run.frame[j]=0;
            }
        }
        if (run.grid) mem_w16(c->r[4],run.frame[i]);
    }
    __real_fn_801D1410(c);
}
}
