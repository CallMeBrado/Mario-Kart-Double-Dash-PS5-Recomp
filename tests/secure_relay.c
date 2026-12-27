/* SPDX-License-Identifier: GPL-3.0-or-later */
/* One native client per process, with a test-only CA and loopback DNS. */
#if !defined(MKDD_WSS) || !defined(MKDD_LOOPBACK_TEST) || defined(__PROSPERO__)
#error This test requires a loopback-only secure host build.
#endif
#include "net_client.h"
#include "netplay.h"
#include "secure_ws.h"
#include <assert.h>
#include <stdio.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static OnlineView view;
static _Atomic bool cancel;

static void *stop_soon(void *unused)
{
    (void)unused;
    usleep(300000);
    cancel=true;
    return NULL;
}

static void check_post(unsigned port,bool valid)
{
    static unsigned char payload[32769];
    for (size_t i=0;i<sizeof payload;i++) payload[i]=(unsigned char)i;
    char reply[16];
    const char *type="application/octet-stream";
    int status=https_post("kart.test",port,"/fixed",type,payload,sizeof payload,
                          reply,sizeof reply,NULL);
    if (!valid) { assert(!status && !*reply); return; }
    assert(status==201 && !strcmp(reply,"hello"));
    const struct { const char *path; int status; const char *body; } cases[]={
        {"/chunked",200,"123456789abcdef"}, {"/close",202,"closed"},
        {"/empty",204,""}, {"/redirect",302,"stay"},
        {"/oversize",0,""}, {"/badchunk",0,""}, {"/truncated",0,""},
        {"/conflict",0,""}, {"/bad\r\nHeader: value",0,""}
    };
    for (size_t i=0;i<sizeof cases/sizeof *cases;i++) {
        status=https_post("kart.test",port,cases[i].path,type,NULL,0,reply,sizeof reply,&cancel);
        assert(status==cases[i].status && !strcmp(reply,cases[i].body));
    }
    assert(!https_post("kart.test",port,"/","bad\r\nX: y",NULL,0,reply,sizeof reply,&cancel));
    pthread_t timer;
    assert(!pthread_create(&timer,NULL,stop_soon,NULL));
    assert(!https_post("kart.test",port,"/cancel",type,NULL,0,reply,sizeof reply,&cancel));
    assert(cancel && !*reply);
    pthread_join(timer,NULL);
    assert(!https_post("kart.test",port,"/never",type,NULL,0,reply,sizeof reply,&cancel));
    /* Live View. The server hangs up after two requests, and the third must
     * arrive once on a new connection. */
    for (int i=0;i<3;i++) {
        status=https_post_keep("kart.test",port,"/keep",type,payload,sizeof payload,reply,sizeof reply,NULL);
        assert(status==200 && !strcmp(reply,"kept"));
    }
    https_close();
    https_close();
}

static void wait_for(unsigned phase)
{
    for (int i=0;i<8000;i++) {
        net_poll(&view);
        if (view.phase==phase && (phase!=NET_VOTE || view.count==8)) return;
        if (view.phase==NET_ERROR || (phase==NET_ERROR && view.phase==NET_VOTE)) break;
        usleep(1000);
    }
    fprintf(stderr,"Expected phase %u, got %u (%s)\n",phase,view.phase,view.error);
    exit(1);
}

int main(int argc,char **argv)
{
    assert(argc==4);
    unsigned id=atoi(argv[2]);
    NetProfile p={.host="kart.test",.port=atoi(argv[1]),.secure=1,.team={9,10,6}};
    snprintf(p.name,sizeof p.name,"PS5 Racer-00%04u",id);
    snprintf(p.key,sizeof p.key,"%032x",id);
    assert(net_open(&p,8));
    if (!id) {
        wait_for(NET_ERROR);
        assert(!view.count && !net_ports());
        check_post(atoi(argv[3]),false);
    } else {
        wait_for(NET_VOTE);
        assert(view.size==8 && !strcmp(view.players[view.seat].name,p.name));
        // A second TLS context may post while matchmaking is active.
        if (id==1) check_post(atoi(argv[3]),true);
        unsigned choice=view.choices[2];
        net_vote(3);
        wait_for(NET_LOAD);
        NetPlan plan;
        assert(net_plan(&plan) && plan.track==choice && plan.size==8 && plan.seed);
        for (unsigned i=0;i<8;i++) assert(same_team(plan.teams[i],p.team));
        assert(net_grid());
        net_check(plan.seed);
        for (unsigned tick=0;tick<32;tick++) {
            uint16_t frame[8];
            assert(net_input(0x4000 | (plan.seat<<8) | tick,frame));
            for (unsigned i=0;i<8;i++)
                assert(frame[i]==(tick<2 ? 0 : (0x4000 | (i<<8) | (tick-2))));
        }
        net_finish(0);
        wait_for(NET_RESULTS);
        assert(view.winner==0 && !view.cpu_mask && net_ticks()==32);
        for (unsigned i=0;i<8;i++) assert(view.players[i].xp==(i ? 25 : 50));
        unsigned winner=view.seat==view.winner;
        assert(net_my_stats(&p));
        wait_for(NET_MY_STATS);
        assert(!view.count && !net_ports() && view.players[0].xp==(winner ? 50 : 25));
        assert(view.careers[0].played[0]==1 && view.careers[0].wins[0]==winner);
        Leaderboard b={0};
        assert(net_board(&p,&b));
        wait_for(NET_BOARD);
        assert(view.board.ready && view.board.count==8 && view.board.total==8);
        assert(view.board.rank==(winner ? 1 : 2) && view.board.score==(winner ? 50 : 25));
        unsigned found=0;
        for (unsigned i=0;i<8;i++) found+=view.board.rows[i].self;
        assert(found==1);
    }
    net_close();
    return 0;
}
