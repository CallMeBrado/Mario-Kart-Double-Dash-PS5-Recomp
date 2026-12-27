/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdint.h>
#include "team.h"
#ifdef __cplusplus
extern "C" {
#endif

/* Game thread. The player menu owns launch, the race owns all input ticks. */
typedef struct {
    unsigned size, track, seed, seat;
    RaceTeam teams[8];
    unsigned mode; /* Native RaceInfo mode: 3 VS, 4 Balloon, 7 Shine, 6 Bob-omb. */
    unsigned private_room;
    unsigned engine,items;
} NetPlan;
/* Local camera data only. Pair it with the displayed GX frame, never
 * with the network input or simulation checksum. */
/* HUD pixels, minimum visible GX depth and sampling radius. */
typedef struct { float x,y,limit,radius; } NetProbe;
typedef struct {
    float x,y,depth;
    NetProbe body,head;
} NetTag;
void net_tags(unsigned seed,const NetTag *tags);
const NetTag *net_display_tags(unsigned seed);
void net_menu(int here);
/* A private room dropped and will rejoin from player selection. */
int net_returning(void);
unsigned net_ports(void);
unsigned net_ticks(void);
int net_plan(NetPlan *plan);
void net_fail(const char *reason);
int net_grid(void);
int net_input(uint16_t local, uint16_t frame[8]);
unsigned net_trim_us(void);
unsigned net_cpus(void);
void net_check(unsigned state);
void net_race_sample(int x,int z,unsigned rank);
void net_countdown(unsigned seconds);
void net_battle_scores(const unsigned *scores,unsigned target,int holder);
void net_finish(unsigned winner);
void net_finish_race(unsigned winner,const unsigned places[8]);
enum { TRIAL_FRAMES=17864 };
typedef struct {
    RaceTeam team;
    unsigned frames,time_ms;
    uint8_t pads[TRIAL_FRAMES*2];
} TrialGhost;
int net_trial_ghost(TrialGhost *ghost);
void net_trial_sample(unsigned frame,unsigned ms,int progress,int x,int z,int lap,
                      unsigned split,const uint8_t *pads,unsigned count,int final);

#ifdef __cplusplus
}
#endif
