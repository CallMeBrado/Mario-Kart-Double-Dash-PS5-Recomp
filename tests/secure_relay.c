/* SPDX-License-Identifier: GPL-3.0-or-later */
/* One native client per process, with a test-only CA and loopback DNS. */
#if !defined(MKDD_WSS) || !defined(MKDD_LOOPBACK_TEST) || defined(__PROSPERO__)
#error This test requires a loopback-only secure host build.
#endif
#include "net_client.h"
#include "netplay.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static OnlineView view;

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
    assert(argc==3);
    unsigned id=atoi(argv[2]);
    NetProfile p={.host="kart.test",.port=atoi(argv[1]),.secure=1};
    snprintf(p.name,sizeof p.name,"Kart%u",id);
    snprintf(p.key,sizeof p.key,"%032x",id);
    assert(net_open(&p,8));
    if (!id) {
        wait_for(NET_ERROR);
        assert(!view.count && !net_ports());
    } else {
        wait_for(NET_VOTE);
        assert(view.size==8 && !strcmp(view.players[view.seat].name,p.name));
        unsigned choice=view.choices[2];
        net_vote(3);
        wait_for(NET_LOAD);
        NetPlan plan;
        assert(net_plan(&plan) && plan.track==choice && plan.size==8 && plan.seed);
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
    }
    net_close();
    return 0;
}
