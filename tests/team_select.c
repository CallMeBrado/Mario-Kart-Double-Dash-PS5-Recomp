/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Exercise the normal menu input path with no console, disc or network. */
#include "net_client.h"
#include "netplay.h"
#include "online_unlocks.h"
#include "../platform/orbis/Pad.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

enum { UP=ORBIS_PAD_BUTTON_UP, DOWN=ORBIS_PAD_BUTTON_DOWN, LEFT=ORBIS_PAD_BUTTON_LEFT,
       RIGHT=ORBIS_PAD_BUTTON_RIGHT, OK=ORBIS_PAD_BUTTON_CROSS, BACK=ORBIS_PAD_BUTTON_CIRCLE };
static unsigned drivers=0x1fffe, karts=0xff, opens;
static int user=1;
static NetProfile submitted;
static uint64_t now;
static int foreground=1;
static const char *account="Local Player-1";
static unsigned reported,starts,roster_size=1,ballot;
static int reject_code;
static unsigned lookups,lookup_phase;
static Leaderboard requested;
static TrialView times;
static Friends contacts;
static RoomRules rules;
static unsigned managed,team_updates;
static int reading;

static int read_user(int32_t owner,char *name) {
    if (owner!=foreground) return 0;
    if (name) snprintf(name,64,"%s",account);
    return 1;
}

unsigned net_driver_mask(void) { return drivers; }
unsigned net_kart_mask(void) { return karts; }
int net_at_menu(void) { return 1; }
int net_open(const NetProfile *profile,unsigned size) {
    assert(size==(battle_mode(profile->mode) ? 4 : 8) && valid_team(profile->team));
    submitted=*profile;
    ++opens;
    return 1;
}
int net_my_stats(const NetProfile *p) {
    assert(!strcmp(p->key,submitted.key));
    lookups++;
    reading=1;
    return 1;
}
int net_board(const NetProfile *p,const Leaderboard *b) {
    assert(p->key[0]);
    requested=*b;
    reading=2;
    return 1;
}
int net_times(const NetProfile *p,const TrialView *t) {
    assert(p->key[0] && t->course==3);
    times=*t;
    reading=3;
    return 1;
}
int net_people(const NetProfile *p,unsigned tab,unsigned page,unsigned op,unsigned target) {
    assert(p->key[0] && !page);
    contacts=(Friends){.tab=tab,.ready=1,.ok=1,.count=1,.total=1,.code=98765432};
    contacts.rows[0]=(Contact){.code=11111111,.relation=tab,.phase=2,.mode=MODE_VS,.room="01234567"};
    if (op==SEND_REQUEST) assert(target==11111111);
    reading=4;
    return 1;
}
void net_here(const NetProfile *p) { (void)p; }
void net_close(void) { reading=0; }
void net_poll(OnlineView *v) {
    if (reading==4) { v->phase=NET_FRIENDS; v->friends=contacts; return; }
    if (reading==3) {
        v->phase=NET_TIMES;
        v->trial=times;
        v->trial.personal=17;
        v->trial.ready=v->trial.count=1;
        v->trial.rows[0].id=29;
        strcpy(v->trial.rows[0].name,"Ghost racer");
        return;
    }
    if (reading==2) {
        v->phase=NET_BOARD;
        v->board=requested;
        v->board.ready=1;
        v->board.total=17;
        return;
    }
    if (reading) {
        v->phase=lookup_phase;
        if (lookup_phase==NET_MY_STATS) {
            v->players[0].level=4;
            v->players[0].xp=375;
            v->careers[0].played[2]=7;
        }
        return;
    }
    assert(opens);
    if (reject_code) { v->phase=NET_ERROR; return; }
    v->phase=reported ? NET_VOTE : NET_CONNECT;
    if (reported) {
        v->seat=0; v->count=roster_size;
        if (v->room) {
            v->series.rules=(RoomRules){v->mode,1,0,0,1};
            v->series.revision=1;
        }
        v->players[0].level=1+reported/100;
        v->players[0].xp=reported;
    }
}
void net_vote(unsigned slot) { ballot=slot; }
void net_start_room(void) { starts++; }
void net_set_rules(const RoomRules *r,unsigned revision) { assert(revision==1); rules=*r; }
void net_prepare(unsigned revision,int ready) { (void)revision; (void)ready; }
void net_manage(unsigned revision,unsigned member,int kick) { assert(revision==1); managed=member+10*kick; }
void net_team(unsigned revision,RaceTeam t) { assert(revision==1 && valid_team(t)); team_updates++; }
void net_leave(void) {}
int net_population(const NetProfile *p,uint64_t t,unsigned n) {
    (void)p;(void)t;(void)n; return 17;
}
void net_population_stop(void) {}
void net_fail(const char *reason) { (void)reason; abort(); }

static void input(unsigned keys) {
    now+=10000;
    online_update(keys,now,".",user,1);
    const OnlineView *v=online_view();
    if (v->phase==NET_DRIVER || v->phase==NET_PARTNER) assert(v->cursor<DRIVER_COUNT);
    if (v->phase==NET_KART) {
        unsigned ids[KART_COUNT];
        assert(v->cursor<team_karts(v->players[0].team,ids));
    }
}

static void tap(unsigned keys) { input(keys); input(0); }
static RaceTeam team(void) { return online_view()->players[0].team; }

static void start(void) {
    online_stop();
    input(0);
    assert(online_view()->phase==NET_HINT);
    tap(ORBIS_PAD_BUTTON_TRIANGLE);
    assert(online_view()->phase==NET_MODE && !online_view()->cursor);
    tap(OK);
    assert(online_view()->phase==NET_DRIVER && online_view()->drivers==drivers &&
           online_view()->karts==karts && online_view()->cursor==driver_index(team().front));
}

static void write_pref(const char *path,const char *s) {
    FILE *out=fopen(path,"w");
    assert(out && fputs(s,out)>=0 && !fclose(out));
}

int main(void) {
    char path[]="build/team-select-XXXXXX";
    const char *one="profiles/00000001/online-team.txt";
    const char *two="profiles/00000002/online-team.txt";
    assert(mkdtemp(path) && !chdir(path));
    assert(!mkdir("profiles",0700) && !mkdir("profiles/00000001",0700) &&
           !mkdir("profiles/00000002",0700));
    const RaceTeam initial={7,8,0};
    const OnlineView *v=online_view();
    start();
    tap(BACK); tap(ORBIS_PAD_BUTTON_R1);
    assert(v->phase==NET_BOARD && v->board.ready && !v->board.metric && !opens);
    tap(LEFT); tap(ORBIS_PAD_BUTTON_SQUARE); tap(DOWN);
    assert(v->board.metric==6 && v->board.weekly && v->board.page==1);
    tap(RIGHT); assert(!v->board.metric && !v->board.page);
    tap(BACK); tap(OK); assert(v->phase==NET_DRIVER && !reading);
    tap(BACK); tap(ORBIS_PAD_BUTTON_L1);
    assert(v->phase==NET_COURSES);
    tap(RIGHT); tap(RIGHT); tap(OK);
    assert(v->phase==NET_TIMES && v->trial.ready);
    tap(ORBIS_PAD_BUTTON_R1); assert(v->trial.by_lap);
    tap(OK); assert(v->trial.target==29 && v->phase==NET_DRIVER);
    tap(BACK); tap(ORBIS_PAD_BUTTON_SQUARE); assert(v->trial.target==17);
    tap(BACK); tap(ORBIS_PAD_BUTTON_TRIANGLE);
    assert(!v->trial.target && v->trial.course==3);
    tap(BACK); tap(BACK); assert(v->phase==NET_COURSES && v->cursor==2);
    tap(BACK); tap(OK); assert(v->phase==NET_DRIVER && !v->trial.course);
    tap(BACK); tap(UP); tap(LEFT); tap(OK);
    assert(v->phase==NET_FRIENDS && v->friends.code==98765432);
    tap(OK); tap(OK); assert(v->phase==NET_DRIVER && !strcmp(v->code,"01234567"));
    tap(BACK); tap(ORBIS_PAD_BUTTON_TRIANGLE);
    for (int i=0;i<9;i++) tap(OK);
    assert(v->friends.tab==SENT && !v->friends.keypad);
    tap(BACK); tap(RIGHT); tap(DOWN); tap(OK);
    assert(v->phase==NET_DRIVER && !v->friends.join);
    assert(same_team(team(),initial));
    char generated[RACER_NAME_MAX+1];
    strcpy(generated,v->players[0].name);
    assert(!strncmp(generated,"Racer",5));

    // Moving onto the old partner cannot select the same character twice.
    tap(RIGHT); tap(OK);
    assert(v->phase==NET_PARTNER && team().front==8 && team().rear!=8);
    tap(BACK); tap(BACK); tap(BACK);
    assert(v->phase==NET_HINT && !opens && access(one,F_OK));
    start();

    // Locked driver, duplicate partner, locked partner, then stock kart.
    tap(DOWN); tap(DOWN); tap(OK);
    assert(driver_at(v->cursor)==17 && v->phase==NET_DRIVER);
    tap(UP); tap(UP); tap(OK); tap(LEFT); tap(OK);
    assert(driver_at(v->cursor)==7 && v->phase==NET_PARTNER);
    tap(DOWN); tap(DOWN); tap(OK);
    assert(driver_at(v->cursor)==17 && v->phase==NET_PARTNER);
    tap(UP); tap(UP); tap(RIGHT); tap(OK);
    assert(v->phase==NET_KART && !v->cursor);
    tap(RIGHT); tap(OK); // Green Fire is locked on a fresh card.
    assert(v->phase==NET_KART && v->cursor==1);
    // The last column has no third cell for a medium team.
    tap(RIGHT); tap(DOWN); assert(v->cursor==5);
    tap(DOWN); assert(v->cursor==2);
    tap(RIGHT); tap(OK);
    assert(v->phase==NET_SELECT && same_team(team(),initial));
    assert(!opens && access(one,F_OK));

    // Returning to partner selection must refresh the compatible kart list.
    tap(BACK); assert(v->phase==NET_KART);
    tap(BACK); assert(v->phase==NET_PARTNER);
    tap(UP); tap(LEFT); tap(OK);
    assert(v->phase==NET_KART && team().rear==9 && team_weight(team())==2);
    tap(OK);
    assert(v->phase==NET_SELECT && team().kart==6);
    tap(ORBIS_PAD_BUTTON_SQUARE);
    RaceTeam swapped={9,7,6};
    assert(same_team(team(),swapped) && !opens && access(one,F_OK));
    input(OK); input(OK); input(0);
    assert(opens==1 && same_team(submitted.team,swapped) && !strcmp(submitted.name,generated));
    assert(!access(one,F_OK) && strlen(submitted.key)==32);
    char key[33];
    strcpy(key,submitted.key);
    char installation[33];
    strcpy(installation,submitted.installation);
    assert(strlen(installation)==32 && strcmp(installation,key));
    start();
    assert(same_team(team(),swapped) && !strcmp(generated,v->players[0].name));
    tap(OK); tap(BACK); assert(v->phase==NET_DRIVER && driver_at(v->cursor)==9);
    tap(BACK); assert(v->phase==NET_MODE);
    tap(BACK); assert(v->phase==NET_HINT && opens==1);

    // A second profile can pick secret drivers and the all-weight Parade Kart.
    user=2;
    write_pref("online-server.txt","wss://kart.test/race Captain\n");
    drivers|=3u<<17;
    karts|=1u<<PARADE_KART;
    start();
    assert(same_team(team(),initial) && !strcmp(v->players[0].name,"Captain"));
    tap(DOWN); tap(DOWN); tap(OK);
    assert(driver_at(v->cursor)==18 && v->phase==NET_PARTNER);
    tap(OK);
    assert(v->phase==NET_KART && team_weight(team())==0);
    tap(UP); tap(LEFT); tap(OK);
    RaceTeam secret={17,18,PARADE_KART};
    assert(v->phase==NET_SELECT && same_team(team(),secret) && opens==1);
    tap(OK);
    assert(opens==2 && !strcmp(submitted.name,"Captain") && strcmp(submitted.key,key));
    assert(!strcmp(installation,submitted.installation));
    assert(submitted.secure && !strcmp(submitted.host,"kart.test") && submitted.port==443);
    start();
    assert(same_team(team(),secret));
    karts=0xff;
    start(); assert(same_team(team(),initial));
    karts|=1u<<PARADE_KART;
    drivers=0x1fffe;
    start(); assert(same_team(team(),initial));
    user=1;
    start(); assert(same_team(team(),swapped));
    const char *invalid[]={"", "7 8", "090706", "7 8 0 extra", "1 1 5", "1 2 0", "99 1 0", "7 8 99"};
    for (unsigned i=0;i<sizeof invalid/sizeof *invalid;i++) {
        write_pref(one,invalid[i]);
        start(); assert(same_team(team(),initial));
    }
    assert(opens==2);
    // Both local users can have the same display name without sharing
    // progress, teams or alias preferences. A rename retains the key.
    assert(!unlink("online-server.txt"));
    online_user_reader(read_user);
    start();
    assert(!strcmp(v->players[0].name,account) && !v->last_level);
    tap(OK); tap(OK); tap(OK);
    assert(v->phase==NET_SELECT && v->can_switch_name && !v->use_alias);
    tap(ORBIS_PAD_BUTTON_TRIANGLE);
    assert(v->use_alias && !strcmp(v->players[0].name,generated));
    start();
    assert(v->use_alias && !strcmp(v->players[0].name,generated));
    tap(OK); tap(OK); tap(OK);
    tap(ORBIS_PAD_BUTTON_TRIANGLE);
    account="New PS5 name";
    tap(OK);
    assert(v->phase==NET_SELECT && opens==2 && !strcmp(v->players[0].name,account));
    reported=175;
    tap(OK);
    assert(opens==3 && !strcmp(submitted.name,account) && !strcmp(submitted.key,key));
    foreground=2;
    input(0);
    assert(v->phase==NET_ERROR && !v->players[0].name[0]);
    user=2;
    start();
    assert(!strcmp(v->players[0].name,account) && !v->last_level && !v->use_alias);
    tap(OK); tap(OK); tap(OK);
    foreground=1;
    tap(OK);
    assert(v->phase==NET_ERROR && opens==3);
    user=1;
    start();
    assert(v->last_level==2 && v->last_xp==175 && !strcmp(v->players[0].name,account));
    account="\xe7\x94\xa8\xe6\x88\xb7";
    start();
    assert(!v->can_switch_name && !strcmp(v->players[0].name,generated));
    account="";
    start();
    assert(!v->can_switch_name && !strcmp(v->players[0].name,generated));
    for (unsigned i=1;i<=3;i++) {
        start();
        tap(BACK);
        if (i&1) tap(RIGHT);
        if (i&2) tap(DOWN);
        tap(OK);
        assert(v->phase==NET_DRIVER && v->size==4 && v->mode==online_mode_at(i));
        tap(BACK);
        assert(v->phase==NET_MODE && v->cursor==i);
        tap(OK); tap(OK); tap(OK); tap(OK);
        assert(v->phase==NET_SELECT && opens==i+2);
        tap(OK);
        assert(submitted.mode==online_mode_at(i) && opens==i+3 && !strcmp(key,submitted.key));
    }
    start();
    tap(BACK);
    tap(DOWN);
    tap(ORBIS_PAD_BUTTON_SQUARE);
    assert(v->phase==NET_DRIVER && v->room==ROOM_CREATE && v->mode==MODE_SHINE);
    tap(OK); tap(OK); tap(OK); tap(OK);
    assert(submitted.room==ROOM_CREATE && submitted.mode==MODE_SHINE && !submitted.code[0]);
    reported=50; roster_size=3;
    input(0);
    tap(ORBIS_PAD_BUTTON_L1); tap(DOWN);
    assert(v->editing && v->rule_cursor==3);
    tap(RIGHT); tap(BACK); assert(!v->editing && !rules.mode);
    tap(ORBIS_PAD_BUTTON_L1); tap(RIGHT); tap(RIGHT);
    tap(DOWN); tap(RIGHT); tap(DOWN); tap(LEFT);
    tap(DOWN); tap(LEFT); tap(DOWN); tap(RIGHT);
    tap(ORBIS_PAD_BUTTON_TRIANGLE); assert(!starts && v->editing);
    tap(OK);
    assert(!v->editing && rules.mode==MODE_VS && rules.engine==2 && rules.items==3 &&
           rules.cpus==7 && rules.rounds==2 && !ballot);
    tap(RIGHT);tap(RIGHT);
    assert(v->focus==2 && !v->show_stats);
    tap(OK);
    assert(v->show_stats && !ballot);
    tap(DOWN);
    assert(v->focus==3 && v->show_stats);
    tap(ORBIS_PAD_BUTTON_TRIANGLE);
    assert(!starts && v->menu.control==1);
    tap(BACK);assert(!v->show_stats && v->focus==3);
    tap(LEFT);assert(!v->focus && v->cursor==1);
    tap(OK);assert(ballot==2);
    tap(ORBIS_PAD_BUTTON_SQUARE);tap(OK);
    assert(v->focus==2 && v->show_stats && ballot==2);
    tap(ORBIS_PAD_BUTTON_SQUARE);
    tap(ORBIS_PAD_BUTTON_TRIANGLE);
    assert(starts==1 && !v->focus);
    tap(ORBIS_PAD_BUTTON_SQUARE); tap(ORBIS_PAD_BUTTON_TRIANGLE);
    tap(DOWN); tap(OK); assert(v->menu.control==2 && !managed);
    tap(OK); assert(managed==10 && !v->menu.control);
    tap(ORBIS_PAD_BUTTON_L2); assert(online_view()->phase==NET_DRIVER);
    tap(OK); tap(OK); tap(OK);
    assert(online_view()->phase==NET_VOTE && team_updates==1);
    roster_size=1; reported=0;
    start();
    tap(BACK);
    tap(ORBIS_PAD_BUTTON_TRIANGLE);
    assert(v->phase==NET_CODE && !v->code[0]);
    tap(UP); tap(RIGHT); tap(OK);
    assert(!strcmp(v->code,"0"));
    tap(RIGHT); tap(OK);
    assert(v->phase==NET_CODE);
    tap(LEFT); tap(LEFT); tap(OK);
    assert(!v->code[0] && !v->cursor);
    for (unsigned i=0;i<8;i++) tap(OK);
    assert(v->cursor==11 && !strcmp(v->code,"11111111"));
    tap(ORBIS_PAD_BUTTON_SQUARE); tap(RIGHT); tap(OK);
    assert(!strcmp(v->code,"11111112"));
    tap(OK); tap(OK); tap(OK); tap(OK);
    assert(v->phase==NET_SELECT && v->room==ROOM_JOIN);
    RaceTeam saved=team();
    reject_code=1;
    tap(OK);
    assert(v->phase==NET_ERROR && submitted.room==ROOM_JOIN && !strcmp(submitted.code,"11111112"));
    reject_code=0;
    tap(BACK);
    assert(v->phase==NET_CODE && !strcmp(v->code,"11111112"));
    tap(ORBIS_PAD_BUTTON_SQUARE); tap(OK); tap(OK);
    assert(v->phase==NET_SELECT && same_team(team(),saved));
    assert(!strcmp(v->code,"11111111"));
    tap(BACK); tap(BACK); tap(BACK); tap(BACK);
    assert(v->phase==NET_CODE);
    tap(BACK); tap(OK);
    assert(v->phase==NET_DRIVER && v->room==ROOM_PUBLIC && !v->code[0]);
    unsigned before=opens;
    tap(BACK); tap(RIGHT); tap(DOWN); tap(DOWN); tap(LEFT);
    assert(v->phase==NET_MODE && v->cursor==4);
    tap(ORBIS_PAD_BUTTON_SQUARE);
    assert(v->phase==NET_MODE && !lookups);
    lookup_phase=NET_CONNECT;
    tap(OK); tap(OK);
    assert(v->phase==NET_MY_STATS && !v->players[0].level && lookups==1);
    tap(BACK); assert(!reading && v->phase==NET_MODE && v->cursor==4);
    tap(DOWN); assert(v->cursor==0);
    tap(UP); tap(OK);
    lookup_phase=NET_ERROR;
    input(0);
    assert(v->phase==NET_MY_STATS && v->error[0] && lookups==2);
    lookup_phase=NET_MY_STATS;
    tap(OK);
    assert(!v->error[0] && v->last_xp==375 && v->players[0].level==4);
    assert(v->careers[0].played[2]==7 && !v->count && v->drivers==drivers);
    tap(OK); assert(lookups==4 && v->phase==NET_MY_STATS);
    tap(BACK); tap(RIGHT); tap(UP); assert(v->phase==NET_MODE && v->cursor==3);
    tap(OK);
    assert(v->phase==NET_DRIVER && v->mode==MODE_BOMB && opens==before);
    start(); assert(v->last_xp==375 && v->last_level==4);
    tap(BACK); tap(UP); tap(RIGHT); tap(OK);
    assert(v->phase==NET_DRIVER && v->create_gp && v->room==ROOM_CREATE);
    tap(BACK); assert(v->cursor==5 && !v->create_gp);
    tap(OK); tap(OK); tap(OK); tap(OK); tap(OK);
    assert(submitted.create_gp && submitted.mode==MODE_VS && submitted.room==ROOM_CREATE);
    reported=375; input(0);
    tap(ORBIS_PAD_BUTTON_L1); tap(RIGHT);
    assert(v->draft.cup==CUP_MUSHROOM && v->draft.rounds==4);
    tap(UP); tap(LEFT); tap(OK);
    assert(v->editing==2 && v->draft.cup==CUP_CUSTOM && !v->draft.rounds);
    tap(OK); tap(ORBIS_PAD_BUTTON_TRIANGLE); assert(v->editing==2);
    tap(RIGHT); tap(OK); tap(OK); tap(DOWN); tap(OK);
    tap(LEFT); tap(OK); tap(ORBIS_PAD_BUTTON_SQUARE);
    tap(ORBIS_PAD_BUTTON_R1); tap(ORBIS_PAD_BUTTON_SQUARE);
    assert(v->editing==3 && v->menu.notice==1 && v->menu.saved[0].count==2);
    tap(ORBIS_PAD_BUTTON_SQUARE); assert(v->menu.overwrite);
    tap(BACK); tap(BACK); tap(ORBIS_PAD_BUTTON_SQUARE);
    assert(v->editing==2 && v->draft.rounds==1);
    tap(ORBIS_PAD_BUTTON_R1); tap(OK);
    assert(v->editing==2 && v->draft.rounds==2);
    assert(!unlink("profiles/00000001/online-cup-1.txt"));
    tap(ORBIS_PAD_BUTTON_TRIANGLE);
    assert(!v->editing && rules.cup==CUP_CUSTOM && rules.rounds==2 &&
           rules.tracks[0]==1 && rules.tracks[1]==6);
    start(); tap(BACK); tap(UP); tap(OK);
    foreground=2;
    input(0);
    assert(v->phase==NET_ERROR && !reading && !v->careers[0].played[2] && !v->players[0].name[0]);
    online_stop();
    assert(!unlink(one) && !unlink(two));
    assert(!unlink("online-install.key"));
    assert(!unlink("profiles/00000001/online-profile.txt"));
    assert(!unlink("profiles/00000001/online.key") && !unlink("profiles/00000002/online.key"));
    assert(!rmdir("profiles/00000001") && !rmdir("profiles/00000002") && !rmdir("profiles"));
    assert(!chdir("../..") && !rmdir(path));
    puts("Pre-lobby driver, partner, kart, unlock, offline flow and per-profile settings passed.");
}
