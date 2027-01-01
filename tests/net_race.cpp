// SPDX-License-Identifier: GPL-3.0-or-later
// One host instance. Only the normal app controller input drives the game.
#ifdef __PROSPERO__
#error Host integration test only
#endif
#include "app.h"
#include "netplay.h"
#include "online.h"
#include "mods.h"
#include "runtime.h"
#include "../platform/orbis/Pad.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <unistd.h>

// Three weight classes, cross-pair teams and two identical teams.
static const RaceTeam picks[8]={{1,2,3},{9,14,1},{5,6,4},{11,12,2},
                                {13,16,7},{7,1,2},{3,4,5},{1,2,3}};

extern "C" int __real_net_grid(void);
extern "C" int __wrap_net_grid(void) {
    if (!mods_online_safe() || mods_used()) std::_Exit(3);
    for (unsigned i=1;i<MOD_ENTRIES;++i)
        if (mem_r32(mem_r32(0x80000038)+12*i+4)>=MOD_BASE) std::_Exit(3);
    std::printf("Verified original DVD addresses and zero mod reads at the grid\n");
    NetPlan plan;
    if (!net_plan(&plan) || mem_r32(0x803b1464)!=plan.mode ||
        mem_r16(0x803b147c)!=1 || mem_r16(0x803b1570)!=plan.seat) std::_Exit(3);
    const unsigned table=battle_mode(plan.mode) ? 0x80332aa8 : 0x803322e8;
    if (mem_r32(0x803cbd4c)!=mem_r32(table+12*(plan.track-1))) {
        std::fprintf(stderr,"Native course mismatch for mode %u choice %u\n",plan.mode,plan.track);
        std::_Exit(3);
    }
    for (unsigned i=0;i<plan.size;i++) {
        unsigned k=0x803b145c+0x30+24*i;
        RaceTeam actual={mem_r16(mem_r32(k+8)),mem_r16(mem_r32(k+16)),mem_r32(mem_r32(k))};
        if (!same_team(actual,plan.teams[i]) || mem_r32(k+4)!=mem_r32(0x80352808+4*i)) {
            std::fprintf(stderr,"Native team mismatch for kart %u\n",i);
            std::_Exit(3);
        }
    }
    std::printf("Verified %u teams in native race memory\n",plan.size);
    return __real_net_grid();
}

static unsigned move_to(unsigned pos,unsigned target,unsigned columns) {
    if (pos==target) return ORBIS_PAD_BUTTON_CROSS;
    if (pos/columns!=target/columns) {
        if (pos%columns) return ORBIS_PAD_BUTTON_LEFT;
        return ORBIS_PAD_BUTTON_DOWN;
    }
    return ORBIS_PAD_BUTTON_RIGHT;
}

int main(int argc,char **argv) {
    using namespace std::chrono;
    if (argc<7 || argc>9) return 2;
    const unsigned mode_cursor=argc>=8 ? std::atoi(argv[7]) : 0;
    bool host=argc==9 && !std::strcmp(argv[8],"host");
    bool join=argc==9 && !std::strcmp(argv[8],"join");
    char invite[ROOM_DIGITS+1]={};
    if (mode_cursor>3) return 2;
    const unsigned mode=online_mode_at(mode_cursor);
    const char *name=argv[2];
    unsigned index;
    if (std::sscanf(name,"Racer%u",&index)!=1 || index<1 || index>8) return 2;
    RaceTeam pick=picks[index-1];
    const bool peer=std::atoi(argv[3])!=0;
    const unsigned size=std::atoi(argv[4]), target=std::atoi(argv[5]);
    const bool drop=std::atoi(argv[6])!=0;
    if (size<2 || size>8 || !target) return 2;
    static uint32_t pixels[1920*1080];
    std::setbuf(stdout,nullptr);
    const bool mod=!access("local-mod.zip",F_OK);
    if (mod) {
        char image[600],msg[128];
        std::snprintf(image,sizeof image,"%s/game.iso",argv[1]);
        if (!mods_install(".",image,"local-mod.zip","Local test",nullptr,msg)) {
            std::fprintf(stderr,"%s\n",msg);
            return 3;
        }
    }
    app_init(argv[1],".",60);
    const auto start=steady_clock::now();
    auto next=start;
    unsigned previous=NET_OFF, progress=0;
    bool voted=false, ready=false, ok=false, leaving=false;
    bool square=false,triangle=false;
    for (;;) {
        const auto now=steady_clock::now();
        const auto ms=duration_cast<milliseconds>(now-start).count();
        const auto &v=*online_view();
        const unsigned tick=net_ticks();
        if (leaving && v.phase==NET_HINT) {
            std::printf("Returned to player selection after leaving\n");
            ok=true;
            break;
        }
        if (ready && !access("../stop",F_OK)) {ok=true; break;}
        if (ms>180000+25LL*target || (!leaving && (v.phase==NET_ERROR ||
            (previous==NET_RACE && v.phase!=NET_RACE)))) {
            std::fprintf(stderr,"%s stopped at phase %u tick %u: %s\n",name,v.phase,tick,v.error);
            break;
        }
        if (v.phase!=previous) {
            if (mod && v.phase==NET_HINT && !triangle && mods_online_safe()) return 3;
            std::printf("%s %lldms phase=%u seat=%u track=%u\n",name,(long long)ms,
                        v.phase,v.seat,v.track);
            previous=v.phase;
            next=now+milliseconds(150); // Release the previous button before the next screen.
        }
        AppPad pads[4]={{0,128,128,128,128,0,0,1}};
        auto &pad=pads[0];
        if (!leaving && v.phase==NET_OFF && ms>8500 && ms%1400<240) pad.buttons=0x4000;
        if (now>=next) {
            if (v.phase==NET_HINT) {
                if (!square) {
                    pad.buttons=ORBIS_PAD_BUTTON_SQUARE;
                    square=true;
                } else {
                    pad.buttons=ORBIS_PAD_BUTTON_TRIANGLE;
                    triangle=true;
                }
            }
            if (v.phase==NET_MODE) {
                if (join) pad.buttons=ORBIS_PAD_BUTTON_TRIANGLE;
                else if (host && v.cursor==mode_cursor) pad.buttons=ORBIS_PAD_BUTTON_SQUARE;
                else pad.buttons=move_to(v.cursor,mode_cursor,2);
            }
            if (v.phase==NET_CODE && join) {
                if (!invite[0]) {
                    if (FILE *f=std::fopen("../invite","rb")) {
                        if (std::fread(invite,1,ROOM_DIGITS,f)!=ROOM_DIGITS) invite[0]=0;
                        std::fclose(f);
                    }
                }
                if (invite[0]) {
                    size_t len=std::strlen(v.code);
                    if (len>ROOM_DIGITS || std::strncmp(v.code,invite,len)) break;
                    unsigned key=len==ROOM_DIGITS ? 11 : invite[len]=='0' ? 10 : invite[len]-'1';
                    pad.buttons=move_to(v.cursor,key,3);
                }
            }
            if (v.phase==NET_DRIVER || v.phase==NET_PARTNER) {
                if (!triangle) {
                    std::fprintf(stderr,"%s opened Online Play with Square\n",name);
                    break;
                }
                pad.buttons=move_to(v.cursor,driver_index(v.phase==NET_DRIVER ? pick.front : pick.rear),4);
            }
            if (v.phase==NET_KART) {
                unsigned list[KART_COUNT],k=0,n=team_karts(pick,list);
                while (k<n && list[k]!=pick.kart) ++k;
                if (k==n) break;
                pad.buttons=move_to(v.cursor,k,3);
            }
            if (v.phase==NET_SELECT) {
                if (!same_team(v.players[0].team,pick)) break;
                pad.buttons=ORBIS_PAD_BUTTON_CROSS;
            }
            if (v.phase==NET_VOTE && host && !invite[0]) {
                if (v.seat || v.room!=ROOM_CREATE || std::strlen(v.code)!=ROOM_DIGITS) break;
                std::strcpy(invite,v.code);
                FILE *f=std::fopen("../invite.tmp","wb");
                if (!f || std::fwrite(invite,1,ROOM_DIGITS,f)!=ROOM_DIGITS ||
                    std::fclose(f) || std::rename("../invite.tmp","../invite")) break;
            }
            if (v.phase==NET_VOTE && (host || join) &&
                (std::strcmp(v.code,invite) || v.mode!=mode || v.seconds)) break;
            if (v.phase==NET_VOTE && join && !(v.lobby.ready&(1u<<v.seat))) {
                pad.buttons=ORBIS_PAD_BUTTON_R1;
            } else if (v.phase==NET_VOTE && !voted) {
                pad.buttons=v.cursor==2 ? 0x4000 : 0x40;
                voted|=v.cursor==2;
            } else if (v.phase==NET_VOTE && host && v.count==size) {
                bool complete=true;
                for (unsigned i=0;i<v.count;i++) complete&=v.players[i].vote!=0;
                if (complete) pad.buttons=ORBIS_PAD_BUTTON_TRIANGLE;
            }
            if (pad.buttons) next=now+milliseconds(220);
        }
        if (v.phase==NET_RACE) {
            if (!mods_online_safe() || mods_used()) return 3;
            bool valid=voted && v.mode==mode && v.count==size && v.seat<size && v.seed &&
                       !std::strcmp(v.players[v.seat].name,name) && same_team(v.players[v.seat].team,pick)
                       && (peer || v.track==v.choices[2]);
            for (unsigned i=0;i<size;i++)
                valid=valid && v.players[i].level && (peer || v.players[i].vote==3 || (v.cpu_mask&(1u<<i)));
            if (drop && !std::strcmp(name,"Racer1") && tick>=540) leaving=true;
            if (drop && !leaving && tick>690 && !net_cpus()) valid=false;
            if (!valid) {
                std::fprintf(stderr,"%s unexpected roster or vote\n",name);
                break;
            }
            if (tick>=progress) {
                std::printf("%s tick=%u seed=%u seat=%u/%u Lv%u\n",name,tick,v.seed,
                            v.seat+1,size,v.players[v.seat].level);
                progress+=300;
            }
            // Stagger acceleration, steering and item use by seat.
            unsigned delay=(battle_mode(mode) ? 190 : 410)+18*v.seat;
            if (tick>=delay) {
                unsigned elapsed=tick-delay;
                pad.buttons=0x4000;
                if (battle_mode(mode) && elapsed%90<12) pad.buttons|=0x8000;
                if (elapsed>80 && elapsed%160<45) pad.lx=(v.seat%2 ? 64 : 168)+3*v.seat;
                if (elapsed>150 && elapsed%240<12) pad.buttons|=v.seat%2 ? 0x800 : 0x8000;
            }
            if (!ready && tick>=target) {
                // Keep submitting frames until both clients reach the same checkpoint.
                FILE *f=std::fopen("ready","w");
                if (!f || std::fclose(f)) break;
                ready=true;
                std::printf("%s reached tick %u\n",name,tick);
            }
        }
        if (leaving) pad.buttons=v.phase==NET_RACE ? 0x100000 :
            v.phase==NET_ERROR && now>=next ? 0x2000 : 0;
        app_frame(pixels,1920,duration_cast<microseconds>(now.time_since_epoch()).count(),pads);
        // The guest simulates at its own rate. Sample the display less often
        // when five or more software renderers share the same test machine.
        std::this_thread::sleep_until(now+microseconds(size>4 ? 100000 : 16667));
    }
    app_shutdown();
    std::_Exit(ok ? 0 : 1); // Guest workers live until process exit.
}
