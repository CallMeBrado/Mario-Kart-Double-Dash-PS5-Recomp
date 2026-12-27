/* SPDX-License-Identifier: GPL-3.0-or-later */
/* One native client per process. No game image or profile data required. */
#include "net_client.h"
#include "netplay.h"
#include "race_endpoint.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static OnlineView view;
static const RaceTeam picks[8]={{7,8,0},{1,2,3},{13,14,1},{7,8,0},
                                 {5,7,8},{17,18,16},{19,20,20},{11,15,7}};
static unsigned ballot[4];

static void wait_for(unsigned phase, unsigned count)
{
    for (unsigned i = 0; i < 10000; ++i) {
        net_poll(&view);
        if (view.phase == phase && view.count == count) {
            if (view.series.rules.cup) {
                unsigned id=view.series.rules.tracks[view.series.round-1];
                if (phase!=NET_VOTE) assert(view.track==id);
                for (unsigned j=0;j<4;j++) assert(view.choices[j]==id);
                return;
            }
            if (phase == NET_VOTE) {
                for (unsigned j = 0; j < 4; ++j) {
                    ballot[j] = view.choices[j];
                    assert(ballot[j] >= 1 && ballot[j] <= (battle_mode(view.mode) ? 6 : 16));
                    for (unsigned k = 0; k < j; ++k) assert(ballot[k] != ballot[j]);
                }
            } else if (phase == NET_LOAD || phase == NET_RESULTS) {
                assert(!memcmp(ballot, view.choices, sizeof ballot));
                assert(view.track == ballot[3]);
            }
            return;
        }
        if (view.phase == NET_ERROR) break;
        usleep(1000);
    }
    fprintf(stderr, "Wanted phase %u, got %u (%s)\n", phase, view.phase, view.error);
    exit(1);
}

/* Arrival order can change, so choose the winner by profile, not seat. */
static unsigned roster(unsigned done, unsigned size)
{
    unsigned seen = 0, winner = size;
    assert(view.count == size && view.size == size && view.seat < size);
    for (unsigned i = 0; i < size; i++) {
        const Racer *p = &view.players[i];
        unsigned id = 0;
        assert(sscanf(p->name, "Racer%7u", &id) == 1 && id >= 1 && id <= size);
        seen |= 1u << id;
        if (id == size) winner = i;
        assert(p->xp == done * (id == size ? 50 : 25));
        assert(p->level == 1 + p->xp / 100);
        assert(same_team(p->team,picks[id-1]));
        if (view.phase != NET_VOTE) assert(p->vote == (id == 1 ? 2 : 4));
    }
    assert(seen == (2u << size) - 2);
    return winner;
}

/* The Python peer leaves after the relay emits frame 2. Check the exact
 * cutover tick even when the worker has already received the BOT marker. */
static void handoff(void)
{
    wait_for(NET_VOTE, 2);
    assert(view.size == 8 && view.seat == 1);
    net_vote(4);
    wait_for(NET_LOAD, 2);
    assert(view.size == 2 && view.seat == 1);
    assert(net_grid());
    for (unsigned t = 0; t < 8; ++t) {
        uint16_t inputs[8];
        assert(net_input(42, inputs));
        assert(net_cpus() == (t >= 3));
        assert(inputs[0] == (t < 3 ? 10 + t : 0));
        assert(inputs[1] == (t < 2 ? 0 : 42));
    }
    net_finish(1);
    wait_for(NET_RESULTS, 2);
    assert(view.cpu_mask == 1 && !strcmp(view.players[0].name, "CPU_1"));
    assert(same_team(view.players[0].team,picks[1]));
    assert(!view.players[0].xp && view.players[1].xp == 50);
}

/* Two consecutive private matches on one transport. Exercise both a
 * partial grid expanding again and the reset of input/score state. */
static void rematch(NetProfile *profile,unsigned id,unsigned capacity)
{
    profile->room=id==1 ? ROOM_CREATE : ROOM_JOIN;
    if (id==2) {
        for (int i=0;i<2000;i++) {
            FILE *f=fopen("invite","rb");
            if (f) {
                assert(fread(profile->code,1,ROOM_DIGITS,f)==ROOM_DIGITS);
                fclose(f);
                break;
            }
            usleep(1000);
        }
        assert(profile->code[0]);
    }
    assert(net_open(profile,capacity));
    if (id==1) {
        wait_for(NET_VOTE,1);
        strcpy(profile->code,view.code);
        FILE *f=fopen("invite.tmp","wb");
        assert(f && fwrite(view.code,1,ROOM_DIGITS,f)==ROOM_DIGITS && !fclose(f));
        assert(!rename("invite.tmp","invite"));
    }
    unsigned last=0;
    for (unsigned round=0;round<2;round++) {
        wait_for(NET_VOTE,2);
        assert(view.series.revision && view.series.round==round+1);
        if (!round) {
            if (id==1) {
                RoomRules r={profile->mode,capacity==8 ? 3 : 1,capacity==8 ? 3 : 0,capacity-1,2};
                net_set_rules(&r,view.series.revision);
            }
            for (int j=0;j<2000 && view.series.rules.rounds!=2;j++) {
                usleep(1000);
                net_poll(&view);
            }
        }
        assert(view.series.rules.rounds==2 && view.series.rules.cpus==capacity-1);
        assert(!strcmp(view.code,profile->code) && view.size==capacity && view.mode==profile->mode);
        assert(view.seat==id-1 && !view.scores_ready && !view.cpu_mask && !view.finish_seconds);
        unsigned m=0;
        while (m<4 && online_mode_at(m)!=view.mode) m++;
        assert(m<4 && view.careers[0].played[m]==round && view.careers[0].wins[m]==round);
        assert(!net_cpus() && !net_ticks() && !net_ports() && !view.players[id-1].vote);
        for (int j=0;j<4;j++) assert(view.choices[j]!=last);
        if (id==2) net_prepare(view.series.revision,1);
        net_vote(4);
        if (id==1) {
            for (int i=0;i<1000 && view.players[1].vote!=4;i++) {
                usleep(1000);
                net_poll(&view);
            }
            assert(view.players[1].vote==4);
            net_start_room();
        }
        wait_for(NET_LOAD,capacity);
        NetPlan plan;
        assert(net_plan(&plan) && plan.private_room && plan.size==capacity && plan.track!=last);
        assert(view.cpu_mask==(1u<<capacity)-4 && !view.series.practice);
        assert(plan.engine==(capacity==8 ? 3 : 1) && plan.items==(capacity==8 ? 3 : 0));
        last=plan.track;
        assert(net_grid());
        net_check(123+round);
        for (unsigned t=0;t<12;t++) {
            uint16_t pad[8];
            assert(net_input(id+round*10,pad));
            assert(net_cpus()==(1u<<capacity)-4);
            for (unsigned i=2;i<capacity;i++) assert(!pad[i]);
            for (unsigned i=0;i<2;i++) assert(pad[i]==(t<2 ? 0 : 1+i+round*10));
        }
        const unsigned scores[4]={3,2};
        net_battle_scores(scores,4,1);
        net_finish(round);
        wait_for(NET_RESULTS,capacity);
        assert(view.series.wins[0]==1 && view.series.wins[1]==round);
        assert(view.careers[0].played[m]==round+1 && view.careers[0].wins[m]==1);
        assert(view.careers[1].wins[m]==round && view.careers[0].best==1);
        assert(view.careers[0].streak==1-round && view.careers[1].streak==round);
        assert(view.winner==round && !strcmp(view.code,profile->code));
        assert(view.players[0].xp==(round ? 75 : 50) && view.players[1].xp==(round ? 75 : 25));
    }
    net_close();
}

static void championship(NetProfile *p) {
    p->room=ROOM_CREATE;
    p->create_gp=1;
    assert(net_open(p,8));
    wait_for(NET_VOTE,1);
    assert(view.series.rules.cup==CUP_MUSHROOM && view.series.rules.tracks[0]==1);
    RoomRules r={MODE_VS,2,0,7,2,CUP_CUSTOM,{16,3}};
    net_set_rules(&r,view.series.revision);
    for (unsigned i=0;i<2000 && view.series.rules.cup!=CUP_CUSTOM;i++) {
        usleep(1000);
        net_poll(&view);
    }
    assert(view.series.rules.cup==CUP_CUSTOM);
    for (unsigned race=0;race<2;race++) {
        wait_for(NET_VOTE,1);
        assert(view.series.round==race+1 && view.series.points[0]==race*10);
        assert(view.series.rules.tracks[race]==r.tracks[race]);
        net_start_room();
        wait_for(NET_LOAD,8);
        assert(view.track==r.tracks[race] && view.series.practice && view.cpu_mask==254);
        assert(net_grid());
        uint16_t frame[8];
        assert(net_input(1,frame));
        unsigned places[8];
        for (unsigned j=0;j<8;j++) places[j]=race ? 8-j : j+1;
        net_finish_race(race ? 7 : 0,places);
        wait_for(NET_RESULTS,8);
        assert(!memcmp(view.series.places,places,sizeof places));
        assert(view.series.points[0]==10 && view.series.points[7]==race*10);
        assert(!view.players[0].xp && !view.careers[0].played[0]);
    }
    net_close();
}

static void wait_team(RaceTeam team) {
    for (unsigned i=0;i<2000 && !same_team(view.players[0].team,team);i++) {
        usleep(1000);
        net_poll(&view);
    }
    assert(view.phase==NET_VOTE && same_team(view.players[0].team,team));
}

/* Leaving on purpose must not look like a dropped link. */
static void walk_out(NetProfile *p) {
    p->room=ROOM_CREATE;
    for (unsigned racing=0;racing<2;racing++) {
        assert(net_open(p,8));
        wait_for(NET_VOTE,1);
        /* Both changes are on the wire before the first reply. */
        net_team(view.series.revision,picks[1]);
        net_team(view.series.revision,picks[4]);
        wait_team(picks[4]);
        RoomRules r={MODE_VS,1,0,1,1};
        net_set_rules(&r,view.series.revision);
        for (unsigned i=0;i<2000 && !view.series.rules.cpus;i++) {
            usleep(1000);
            net_poll(&view);
        }
        net_vote(4);
        for (unsigned i=0;i<2000 && !view.players[0].vote;i++) {
            usleep(1000);
            net_poll(&view);
        }
        net_start_room();
        wait_for(NET_LOAD,2);
        if (racing) {
            uint16_t frame[8];
            assert(net_grid() && net_input(1,frame));
            net_poll(&view);
            assert(view.phase==NET_RACE);
        }
        net_leave();
        wait_for(NET_ERROR,2);
        assert(!view.retry && !net_returning() && !net_ports());
        assert(!strcmp(view.error,"You left the match. No XP awarded."));
        net_close();
    }
}

/* The friend closed the listed room and opened another. */
static void follow(NetProfile *p) {
    FILE *f=fopen("friend","r");
    assert(f && fscanf(f,"%u",&p->friend_code)==1 && !fclose(f));
    p->room=ROOM_JOIN;
    strcpy(p->code,"00000000");
    assert(net_open(p,8));
    wait_for(NET_VOTE,2);
    assert(strcmp(view.code,p->code) && view.seat==1);
    net_close();
}

int main(int argc, char **argv)
{
    assert(argc == 5);
    NetProfile cfg={0};
    assert(net_valid_name("Long Player-1234"));
    assert(!net_valid_name("Long Player-12345"));
    assert(!net_valid_name(" Leading") && !net_valid_name("Trailing "));
    assert(!net_valid_name("A\nB") && !net_valid_name("!") && !net_valid_name(""));
    assert(!net_valid_name("\xe6\x97\xa5"));
    const char *custom="wss://kart.test:8443/race Player_2\r\n";
    const char *direct="192.168.1.2 31942";
    assert(race_endpoint(&cfg,RACE_DEFAULT,strlen(RACE_DEFAULT)));
    assert(cfg.secure && cfg.port==443 && !strcmp(cfg.host,"kart.callmebrado.xyz"));
    assert(race_endpoint(&cfg,custom,strlen(custom)));
    assert(cfg.secure && cfg.port==8443 && !strcmp(cfg.name,"Player_2"));
    assert(race_endpoint(&cfg,direct,strlen(direct)));
    assert(!cfg.secure && cfg.port==31942 && !cfg.name[0]);
    const char *invalid[]={"ws://kart.test/race","wss://kart.test:0/race","wss://kart.test/",
        "wss://kart.test/race/other","wss://user@kart.test/race","wss://x\r\nX:y/race",
        "wss://kart.test/race One Two","kart.test 443"};
    for (unsigned i=0;i<sizeof invalid/sizeof *invalid;i++)
        assert(!race_endpoint(&cfg,invalid[i],strlen(invalid[i])));
    unsigned id = atoi(argv[2]), done = atoi(argv[3]);
    NetProfile profile = {.host = "127.0.0.1", .port = atoi(argv[1])};
    profile.team=picks[id ? id-1 : 0];
    snprintf(profile.name, sizeof profile.name, "Racer%07u", id);
    if (done==2) strcpy(profile.name,"Long Player-1234");
    snprintf(profile.key, sizeof profile.key, "%032x", id);
    profile.mode = atoi(argv[4]);
    unsigned size = battle_mode(profile.mode) ? 4 : 8;
    if (done==10) {
        assert(net_open(&profile,size));
        unsigned previous=0;
        if (id==3) {
            for (unsigned i=0;i<5000 && !view.queue_position;i++) {
                usleep(1000);
                net_poll(&view);
            }
            assert(view.phase==NET_CONNECT && view.queue_position==1);
            assert(view.waiting_players==2 && view.waiting_track && !net_ports());
            previous=view.waiting_track;
        } else {
            wait_for(NET_VOTE,2);
            net_vote(4);
            wait_for(NET_LOAD,2);
            previous=view.track;
            assert(net_grid());
            uint16_t inputs[8];
            for (int i=0;i<8;i++) assert(net_input(0,inputs));
            net_finish(0);
            wait_for(NET_RESULTS,2);
        }
        wait_for(NET_VOTE,3);
        assert(!net_ports() && !net_ticks() && !view.queue_position && view.seconds>0);
        assert(!view.cpu_mask && !view.players[view.seat].vote && view.size==size);
        for (unsigned i=0;i<4;i++) assert(view.choices[i]!=previous);
        net_vote(4);
        wait_for(NET_LOAD,3);
        assert(net_grid());
        uint16_t inputs[8];
        for (int i=0;i<8;i++) assert(net_input(0,inputs));
        net_finish(0);
        wait_for(NET_RESULTS,3);
        assert(view.players[view.seat].xp==(id==3 ? 25u : view.seat ? 50u : 100u));
        net_close();
        return 0;
    }
    if (done==9) { follow(&profile); return 0; }
    if (done==8) { walk_out(&profile); return 0; }
    if (done==7) { championship(&profile); return 0; }
    if (done==6) {
        assert(net_my_stats(&profile));
        wait_for(id ? NET_MY_STATS : NET_ERROR,0);
        assert(!net_ports() && !net_ticks() && !view.room);
        if (id) {
            assert(view.players[0].xp==(id==8 ? 100 : 50));
            assert(view.careers[0].played[0]==2 && view.careers[0].wins[0]==(id==8 ? 2 : 0));
        } else assert(!view.players[0].level && !view.careers[0].played[0]);
        net_close();
        return 0;
    }
    if (done==5) { rematch(&profile,id,size); return 0; }
    if (done==4) {
        int count=-1;
        for (unsigned i=0;i<500 && count==-1;++i) {
            count=net_population(&profile,1000*i,0);
            usleep(1000);
        }
        assert(count==(id ? 0 : -2));
        net_population_stop();
        return 0;
    }
    if (size == 4) assert(!net_open(&profile, 8));
    assert(net_open(&profile, size));
    if (!id) {
        wait_for(NET_ERROR, 0);
        assert(!net_ports() && !view.count);
        assert(strstr(view.error, done ? "timed out" : "Invalid server message"));
    } else if (done == 2) {
        wait_for(NET_VOTE, 1);
        assert(!strcmp(view.players[0].name,"Long Player-1234"));
        assert(!view.seconds && view.players[0].level == 2 && view.players[0].xp == 100);
        net_vote(2);
        for (unsigned i = 0; i < 2000 && !view.players[0].vote; ++i) {
            usleep(1000);
            net_poll(&view);
        }
        assert(view.phase == NET_VOTE && !view.seconds && view.players[0].vote == 2);
    } else if (done == 3) {
        handoff();
    } else {
        wait_for(NET_VOTE, size);
        assert(view.mode == profile.mode && !view.scores_ready);
        unsigned winner = roster(done, size);
        assert(!strcmp(view.players[view.seat].name, profile.name));
        net_vote(id == 1 ? 2 : 4);
        wait_for(NET_LOAD, size);
        NetPlan plan;
        assert(net_plan(&plan) && plan.size == size && net_ports() == size);
        assert(plan.mode == profile.mode && plan.seed && plan.track == ballot[3]);
        assert(plan.seat == view.seat && roster(done, size) == winner);
        for (unsigned i=0;i<size;i++) assert(same_team(plan.teams[i],view.players[i].team));
        assert(net_grid());
        net_check(plan.seed);
        /* Two neutral ticks, then advance through the buffered stream.
         * Set the forbidden pause bit on every input and check it is stripped. */
        for (unsigned t = 0; t < 32; ++t) {
            uint16_t inputs[8];
            assert(net_input(0x8080 | (plan.seat << 8) | t, inputs));
            assert(net_ticks() == t + 1);
            for (unsigned i = 0; i < size; ++i)
                assert(inputs[i] == (t < 2 ? 0 : (0x8000 | (i << 8) | (t - 2))));
        }
        const unsigned scores[4] = {3, 2, 1, 0};
        int holder = plan.mode == MODE_SHINE ? (int)winner : -1;
        net_battle_scores(scores, 4, holder);
        net_finish(winner);
        wait_for(NET_RESULTS, size);
        assert(!net_ports() && view.winner == winner && roster(done + 1, size) == winner);
        assert(view.careers[winner].streak==done+1 && view.careers[winner].best==done+1);
        assert(view.mode == plan.mode && view.scores_ready == battle_mode(plan.mode));
        if (view.scores_ready) {
            assert(view.holder == holder && view.target == 4);
            assert(!memcmp(view.scores, scores, sizeof scores));
        }
    }
    net_close();
    net_poll(&view);
    assert(view.phase == NET_OFF);
}
