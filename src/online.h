/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "ui.h"
#include "team.h"

enum { RACER_NAME_MAX=16 };
enum { ROOM_PUBLIC, ROOM_CREATE, ROOM_JOIN };
enum { ROOM_DIGITS=8 };
enum { MAX_ROUNDS=16 };
enum { CUP_NONE, CUP_MUSHROOM, CUP_FLOWER, CUP_STAR, CUP_SPECIAL, CUP_ALL, CUP_CUSTOM };
typedef struct {
    unsigned mode,engine,items,cpus,rounds;
    unsigned cup,tracks[MAX_ROUNDS];
} RoomRules;
typedef struct {
    RoomRules rules;
    unsigned revision,round,practice,wins[8];
    unsigned points[8],places[8];
} RoomSeries;
enum { MODE_TRIAL=1, MODE_VS=3, MODE_BALLOON=4, MODE_SHINE=7, MODE_BOMB=6 };
static inline int battle_mode(unsigned mode) {
    return mode==MODE_BALLOON || mode==MODE_SHINE || mode==MODE_BOMB;
}
static inline unsigned online_mode_at(unsigned cursor) {
    const unsigned modes[4]={MODE_VS,MODE_BALLOON,MODE_SHINE,MODE_BOMB};
    return modes[cursor%4];
}
enum {
    NET_OFF, NET_SEARCH, NET_VOTE, NET_LOAD, NET_RACE, NET_RESULTS,
    NET_HINT, NET_SELECT, NET_CONNECT, NET_ERROR, NET_DRIVER, NET_PARTNER, NET_KART, NET_MODE, NET_CODE,
    NET_MY_STATS, NET_BOARD, NET_COURSES, NET_TIMES, NET_FRIENDS
};
enum { FRIENDS, INBOX, SENT, MET, BLOCKED, FRIEND_TABS };
enum { LIST_PEOPLE, SEND_REQUEST, ACCEPT_REQUEST, DECLINE_REQUEST, REMOVE_FRIEND,
       BLOCK_PLAYER, UNBLOCK_PLAYER, CANCEL_REQUEST, JOIN_FRIEND };
typedef struct {
    unsigned code,relation,phase,mode;
    char name[RACER_NAME_MAX+1],room[ROOM_DIGITS+1];
} Contact;
typedef struct {
    unsigned code,tab,page,total,count,inbox,ready,pending,ok;
    unsigned action,dialog,keypad,notice,join;
    Contact rows[8];
} Friends;
static inline unsigned contact_actions(const Contact *c,unsigned choices[3]) {
    unsigned n=0;
    switch (c->relation) {
    case FRIENDS:
        if (c->room[0]) choices[n++]=JOIN_FRIEND;
        choices[n++]=REMOVE_FRIEND;
        break;
    case INBOX: choices[n++]=ACCEPT_REQUEST; choices[n++]=DECLINE_REQUEST; break;
    case SENT: choices[n++]=CANCEL_REQUEST; break;
    case BLOCKED: choices[0]=UNBLOCK_PLAYER; return 1;
    default: choices[n++]=SEND_REQUEST; break;
    }
    choices[n++]=BLOCK_PLAYER;
    return n;
}
typedef struct {
    unsigned course,by_lap,page,total,rank,personal,best,lap,count,ready;
    struct { unsigned rank,id,total,lap; char name[RACER_NAME_MAX+1]; } rows[8];
    unsigned target,ghost_time,ghost_frames,downloaded,elapsed,current_lap;
    unsigned record,fastest,lap_times[7],laps,has_delta;
    int delta;
    char ghost[RACER_NAME_MAX+1];
} TrialView;
enum { BOARD_METRICS=7, BOARD_ROWS=8 };
enum { CUP_SLOTS=6 };
typedef struct { unsigned count,tracks[MAX_ROUNDS]; } SavedCup;
typedef struct {
    unsigned ready,member[8],ping[8];
} Lobby;
typedef struct {
    unsigned control,action,slot,overwrite,notice;
    SavedCup saved[CUP_SLOTS];
} RoomMenu;
typedef struct {
    unsigned metric,weekly,page,total,rank,score,count,ready;
    struct { char name[RACER_NAME_MAX+1]; unsigned rank,score,self; } rows[BOARD_ROWS];
} Leaderboard;
typedef struct {
    char name[RACER_NAME_MAX+1];
    unsigned level, xp, vote;
    RaceTeam team;
} Racer;
enum { AWARDS=10, COLORS=8 };
typedef struct { unsigned color,badge,title,prestige,earned,unlocked; } Style;
static inline uint32_t plate_color(unsigned id) {
    static const uint32_t palette[]={0xff9eeaff,0xffffcf40,0xff60efac,0xffff9090,
                                    0xffc5a7ff,0xffffacdf,0xffffad57,0xffe9f2ff};
    return palette[id%COLORS];
}
typedef struct {
    unsigned favorites[3],uses[3],count;
    struct { unsigned mode,track,won,xp,size,cup; } history[8];
    unsigned tab,row,confirm,notice;
    Style draft;
} ProfileView;
typedef struct {
    unsigned played[4],wins[4]; /* VS, Balloon, Shine, Bob-omb */
    unsigned miles100,seconds,streak,best;
    Style style;
} Career;
typedef struct {
    unsigned phase, seconds, seat, size, count, track, seed, mode;
    unsigned room;
    char code[ROOM_DIGITS+1];
    int population; /* -1 while checking, -2 if the count is unavailable. */
    Racer players[8];
    Career careers[8];
    ProfileView profile;
    Friends friends;
    unsigned focus,show_stats; /* 0 = ballot, 1..count = selected seat */
    RoomSeries series;
    RoomRules draft;
    unsigned editing,rule_cursor,rule_error;
    unsigned create_gp,course_cursor;
    Leaderboard board;
    TrialView trial;
    Lobby lobby;
    RoomMenu menu;
    unsigned retry,resuming;
    unsigned waiting_track, waiting_players, queue_position;
    unsigned cursor, winner, cpu_mask;
    unsigned choices[4]; /* One-based course IDs, in ballot order. */
    unsigned finish_seconds, match_tick;
    unsigned drivers, karts;
    unsigned last_level, last_xp, can_switch_name, use_alias;
    unsigned scores[4], target, scores_ready;
    int holder;
    char error[80];
} OnlineView;

#ifdef __cplusplus
extern "C" {
#endif
UiRect online_draw_controls(const OnlineView *view,uint32_t *pixels,int stride,const Tuning *tuning);
UiRect online_draw(const OnlineView *view, uint32_t *pixels, int stride);
const OnlineView *online_view(void);
/* Check that the signed-in owner still matches the loaded save.
 * Pass NULL for a cheap check, or a 64-byte buffer to read the local name. */
typedef int (*OnlineUserReader)(int32_t owner,char *name);
void online_user_reader(OnlineUserReader reader);
int online_update(uint32_t buttons, uint64_t now, const char *data, int32_t user, int allow);
void online_stop(void);
#ifdef __cplusplus
}
#endif
