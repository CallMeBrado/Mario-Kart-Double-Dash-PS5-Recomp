/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "online.h"
typedef struct {
    char key[33], name[RACER_NAME_MAX+1], host[128];
    char installation[33];
    unsigned port, secure;
    RaceTeam team;
    unsigned mode;
    unsigned room,create_gp,resume;
    unsigned course,ghost;
    unsigned change;
    Style style;
    unsigned friend_code,people,tab,page,op,target;
    char code[ROOM_DIGITS+1];
} NetProfile;
void net_disc(const char *path);
int net_open(const NetProfile *profile, unsigned size);
int net_my_stats(const NetProfile *profile);
int net_board(const NetProfile *profile,const Leaderboard *request);
int net_times(const NetProfile *profile,const TrialView *request);
int net_people(const NetProfile *profile,unsigned tab,unsigned page,unsigned op,unsigned target);
void net_here(const NetProfile *profile);
void net_close(void);
void net_poll(OnlineView *view);
void net_vote(unsigned track);
void net_start_room(void);
void net_set_rules(const RoomRules *rules,unsigned revision);
void net_prepare(unsigned revision,int ready);
void net_manage(unsigned revision,unsigned member,int kick);
void net_team(unsigned revision,RaceTeam team);
void net_leave(void);
int net_population(const NetProfile *profile,uint64_t now,unsigned lobby_size);
void net_population_stop(void);
int net_at_menu(void);
static inline int net_valid_name(const char *s) {
    if (!s || s[0]==' ') return 0;
    int meaningful=0;
    for (unsigned i=0;i<=RACER_NAME_MAX;i++) {
        unsigned char ch=s[i];
        if (!ch) return i && meaningful && s[i-1]!=' ';
        if (ch<32 || ch>126) return 0;
        if ((ch>='a' && ch<='z') || (ch>='A' && ch<='Z') ||
            (ch>='0' && ch<='9') || ch=='_') meaningful=1;
    }
    return 0;
}
