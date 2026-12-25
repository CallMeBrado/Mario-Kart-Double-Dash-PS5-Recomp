// SPDX-License-Identifier: GPL-3.0-or-later
#include "netplay.h"
#include "online_unlocks.h"
#include "finish_clock.h"
#include "runtime.h"
#include "battle_rules.h"
#include "nameplates.h"
#include <initializer_list>

void online_trim_sleep(unsigned us);

// Only the GM4E01 game thread touches guest memory. Native VS and battle
// logic still handle every kart, collision, item and score.
namespace {
constexpr uint32_t info=0x803b145c;
bool valid(uint32_t p) { return !(p&3) && p>=0x80000000u && p<0x817fc000u; }
struct Run {
    NetPlan plan{};
    bool course=false, seeded=false, grid=false;
    unsigned steps=0;
    FinishClock finish{};
    battle::Rules rules{};
    uint16_t frame[8]{};
} run;
// Attach only this kart's position to the half-second simulation check.
void check_race(unsigned mgr,unsigned state) {
    const auto kart=mem_r32(mgr+0x48+4*run.plan.seat);
    if (!valid(kart)) { net_fail("Kart data unavailable."); return; }
    const float x=LDF32(kart+0x5c),z=LDF32(kart+0x64);
    if (!(x>=-1000000 && x<=1000000 && z>=-1000000 && z<=1000000)) {
        net_fail("Kart position unavailable.");
        return;
    }
    unsigned rank=mem_r32(kart+0x88);
    net_race_sample(int(x),int(z),rank<=run.plan.size ? rank : 0);
    net_check(state);
}
bool arena(const NetPlan &p) {
    return p.mode==4 || p.mode==7 || p.mode==6;
}
bool matches_plan() {
    return mem_r32(info+8)==run.plan.mode && !mem_r32(info+0x28) &&
           mem_r32(info+0x10)==(arena(run.plan) ? 0 : run.plan.engine) &&
           mem_r32(info+0x14)==run.plan.items && mem_r8(info+0x2c)==(run.plan.engine==3) &&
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
void __real_fn_80174014(CPU *);
void __real_fn_801781D8(CPU *);
void __real_fn_801CEC6C(CPU *);
void __real_fn_80187980(CPU *);
void __real_fn_801CCEE0(CPU *);
void fn_8018C904(CPU *);
void fn_801A05B8(CPU *);
void __real_fn_8019F74C(CPU *);
void __real_fn_801D1410(CPU *);
void __real_fn_801CF5E4(CPU *);
void __real_fn_80207C84(CPU *);
void fn_8018C994(CPU *);

// The native VS presets have rank weights for 2, 3 and 4 karts only.
// For larger grids the game reads an eight-rank GP table instead. Map
// ranks across the disc's four-kart preset while ItemShuffleMgr copies
// the weights. Restore the in-memory resource before leaving setup.
static struct {
    unsigned address;
    uint8_t saved[27*8];
    bool active;
} weights;

void __wrap_fn_801CF5E4(CPU *c) {
    bool slots=weights.active && c->lr==0x8020c318;
    __real_fn_801CF5E4(c);
    if (!slots || weights.address) return;
    const unsigned base=c->r[3];
    if (!valid(base) || mem_r8(base)!=14) return;
    unsigned offset=1,table=0;
    for (unsigned i=0;i<=8;i++) {
        unsigned ranks=mem_r8(base+offset),items=mem_r8(base+offset+1);
        if (!ranks || ranks>8 || items!=27) return;
        if (i==2*(run.plan.engine>2 ? 2 : run.plan.engine) && ranks==8)
            table=base+offset+2;
        if (i==8) {
            if (ranks!=4 || !table) return;
            weights.address=table;
            for (unsigned j=0;j<27*8;j++) {
                weights.saved[j]=mem_r8(table+j);
                unsigned rank=(j%8)*3/(run.plan.size-1);
                mem_w8(table+j,mem_r8(base+offset+2+4*(j/8)+(rank>3 ? 3 : rank)));
            }
        }
        offset+=2+ranks*items;
    }
}

void __wrap_fn_80207C84(CPU *c) {
    weights.active=run.seeded && run.plan.private_room && run.plan.mode==3 &&
                   run.plan.size>4 && run.plan.items>=2 && matches_plan();
    __real_fn_80207C84(c);
    if (weights.active) {
        if (!weights.address) net_fail("Could not load the selected item rules.");
        else for (unsigned j=0;j<sizeof weights.saved;j++) mem_w8(weights.address+j,weights.saved[j]);
        weights={};
    }
}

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
    if (state==1) net_refresh_unlocks();
    net_menu(state==1);
    static unsigned wait;
    NetPlan plan;
    if (!net_plan(&plan)) {
        wait=0;
        return __real_fn_801598DC(c);
    }
    if (plan.mode!=3 && (!arena(plan) || plan.size<2 || plan.size>4 || plan.track<1 || plan.track>6)) {
        net_fail("Invalid battle setup.");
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
    // Enter the standard two-pad menu. RaceApp configures the complete
    // network field after the game has finalized local menu choices.
    case 1: mem_w32(scene+0x20f4,1); break;
    case 4: mem_w32(scene+0x20f8,0); break;
    case 7:
        mem_w32(scene+0x2100,arena(plan) ? 3 : 1);
        mem_w32(scene+0x2104,arena(plan) ? 0 : 1);
        break;
    case 10:
        // Balloon Battle, Shine Thief and Bob-omb Blast in menu order.
        mem_w32(scene+0x2118,plan.mode==4 ? 0 : plan.mode==7 ? 1 : 2);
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
    if (net_plan(&plan) && plan.mode==3 && run.plan.seed==plan.seed && !run.course &&
        mem_r32(c->r[3]+0x338)==1) {
        if (!wait) {
            wait=15;
            return confirm(c,__real_fn_8016A470,1);
        }
        --wait;
    } else wait=0;
    __real_fn_8016A470(c);
}

void __wrap_fn_80174014(CPU *c) {
    // Let the arena menu run its own confirmation and loading sequence.
    NetPlan plan;
    if (net_plan(&plan) && arena(plan) && run.plan.seed==plan.seed && !run.course &&
        mem_r32(c->r[3]+0x24c)==1)
        return confirm(c,__real_fn_80174014,1);
    __real_fn_80174014(c);
}

void __wrap_fn_801CEC6C(CPU *c) {
    NetPlan plan;
    if ((c->lr==0x8017470c || c->lr==0x801746ec) && net_plan(&plan) && arena(plan) &&
        run.plan.seed==plan.seed && !run.course && plan.track>=1 && plan.track<=6) {
        // GM4E01's arena menu can hide locked rows. Read the full table
        // without moving the remembered local cursor onto a hidden row.
        const unsigned row=plan.track-1;
        c->r[3]=mem_r32(0x80332aa8+12*row);
        c->r[4]=2;
        run.course=true;
    } else if (c->lr==0x8016b2f4 && net_plan(&plan) && plan.mode==3 && run.plan.seed==plan.seed &&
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
    if (net_plan(&plan) && c->lr==(arena(plan) ? 0x80174abcu : 0x8016b6ccu) &&
        plan.seed==run.plan.seed &&
        run.course && mem_r32(info+8)==plan.mode && mem_r16(info+0x1c)==2 &&
        mem_r16(info+0x22)==2 && !mem_r32(info+0x28)) {
        // Load the same confirmed, seat-ordered field on every console.
        // Unlocks gate local choices only. Never modify another profile.
        mem_w16(info+0x1c,plan.size);
        mem_w16(info+0x1e,plan.size);
        mem_w16(info+0x20,1);
        mem_w16(info+0x22,1);
        mem_w16(info+0x24,0);
        mem_w16(info+0x114,plan.seat);
        mem_w8(info+0x11c,0);
        mem_w32(info+4,plan.seed);
        // The native class setter also applies Mirror's steering/camera flag.
        CPU settings=*c;
        settings.r[3]=info;
        settings.r[4]=arena(plan) ? 0 : plan.engine;
        fn_8018C994(&settings);
        mem_w32(info+0x14,plan.items);
        mem_w16(info+0x18,0);
        for (unsigned i=0;i<plan.size;i++) {
            const auto &team=plan.teams[i];
            mem_w16(info+0xf0+2*i,i);
            mem_w16(info+0x100+2*i,0);
            CPU setup=*c;
            setup.r[3]=info;
            setup.r[4]=i;
            setup.r[5]=team.kart;
            setup.r[6]=team.front;
            setup.r[7]=mem_r32(0x80352808+4*i);
            setup.r[8]=team.rear;
            setup.r[9]=0;
            fn_8018C904(&setup);
        }
    }
    __real_fn_801CCEE0(c);
}

void __wrap_fn_80187980(CPU *c) {
    NetPlan plan;
    if (net_plan(&plan) && run.plan.seed==plan.seed && run.course && !run.seeded) {
        if (c->r[4]!=info || !matches_plan()) net_fail("Could not prepare a matching grid.");
        else {
            mem_w32(info+4,plan.seed);
            run.seeded=true;
        }
    }
    __real_fn_80187980(c);
}

void __wrap_fn_801781D8(CPU *c) {
    // BombStart has only 2P and 4P animation resources. A one-view
    // constructor otherwise reads three uninitialized animation pointers.
    if (!run.seeded || run.plan.mode!=6 || c->lr!=0x80141488 || !matches_plan())
        return __real_fn_801781D8(c);
    mem_w16(info+0x20,2);
    __real_fn_801781D8(c);
    mem_w16(info+0x20,1);
}

void __wrap_fn_8019F74C(CPU *c) {
    if (run.seeded && net_ports()) {
        const auto mgr=mem_r32(0x803cb7e8);
        const auto phase=mem_r32(c->r[3]+12);
        if (!valid(mgr) || mem_r32(mgr+0x18)!=c->r[3] || mem_r32(mgr+0x38)!=info ||
            !matches_plan()) {
            run={};
            net_fail("Race setup changed. Return to player selection.");
        } else if (phase==17) {
            if (!run.grid) run.grid=net_grid();
            if (run.grid) {
                NetTag labels[8]{};
                tags::project(c,c->r[3],run.plan.seat,run.plan.size,run.plan.mode,labels);
                net_tags(run.plan.seed,labels);
            }
            if (arena(run.plan)) {
                if (run.grid) {
                    unsigned check=0;
                    const int winner=run.rules.update(c,mgr,run.plan.mode,run.plan.size,net_cpus(),check);
                    if (winner>=-1) {
                        net_battle_scores(run.rules.scores,run.rules.target,run.rules.owner);
                        if (!(run.steps++%30)) check_race(mgr,check);
                    }
                    if (winner!=-1) {
                        if (winner<0) net_fail("Could not verify the battle score.");
                        else net_finish(unsigned(winner));
                        leave_race(c);
                        run={};
                    }
                }
                return __real_fn_8019F74C(c);
            }
            unsigned done=0,ranks=0,first=0,check=0,places[8]{};
            for (unsigned i=0;i<run.plan.size;i++) {
                const auto k=mem_r32(mgr+0x48+4*i);
                if (!valid(k)) { net_fail("Kart data unavailable."); break; }
                const unsigned rank=mem_r32(k+0x88);
                places[i]=rank;
                done+=mem_r8(k+0x29)!=0;
                if (rank && rank<=run.plan.size) ranks|=1u<<(rank-1);
                if (rank==1) first=i;
                // Compare positions, lap and race order, independent of the
                // camera, interpolation and different guest heap addresses.
                for (unsigned offset:{0x5cu,0x60u,0x64u,0x2cu,0x88u})
                    check=check*16777619u ^ mem_r32(k+offset);
            }
            const unsigned tick=run.steps++;
            if (!(tick%30)) check_race(mgr,check*16777619u ^ done);
            const bool ranked=ranks==(1u<<run.plan.size)-1;
            const unsigned seconds=run.finish.update(tick,ranked ? done : 0);
            const bool expired=run.finish.expired(tick);
            if (expired && !ranked) {
                net_fail("Could not verify the finishing order.");
            } else if (expired || (done+1>=run.plan.size && ranked)) {
                net_countdown(0);
                net_finish_race(first,places);
                // The native game would wait for all but the last kart.
                // Leave the unfinished race behind the results panel.
                if (expired || run.plan.private_room) leave_race(c);
                run={};
            } else if (seconds) net_countdown(seconds);
        }
    } else if (run.seeded) {
        // Only the machine that left the session takes this path. Use
        // the game's own quit-to-player-select fade rather than leaving
        // a one-camera VS race running without its input stream.
        if (mem_r32(c->r[3]+12)==17 && matches_plan()) leave_race(c);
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
            if (run.grid) online_trim_sleep(net_trim_us());
            const unsigned cpus=net_cpus();
            // The game creates a RivalKart for each racer. Switch the
            // body's control flags before any pad for this tick expands.
            if (run.grid && cpus && arena(run.plan))
                run.rules.drive(run.plan.size,cpus,run.frame);
            else for (unsigned j=0;run.grid && cpus && j<run.plan.size;j++) if (cpus&(1u<<j)) {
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
