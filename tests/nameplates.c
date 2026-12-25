/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "nameplates.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

enum { STRIDE=1937, H=1080 };
static uint32_t pixels[H+2][STRIDE];
static const uint32_t base=0xff808080;

static unsigned draw(OnlineView *v,NetTag *tags,int wide)
{
    for (int y=0;y<H+2;y++) for (int x=0;x<STRIDE;x++) pixels[y][x]=base;
    nameplates_draw(v,tags,pixels[1],STRIDE,wide,0);
    unsigned changed=0;
    for (int y=0;y<H+2;y++) for (int x=0;x<STRIDE;x++) {
        if (pixels[y][x]==base) continue;
        assert(y>0 && y<=H && x<1920 && (pixels[y][x]>>24)==255);
        changed++;
    }
    return changed;
}

int main(void)
{
    OnlineView v={.phase=NET_RACE,.count=4,.mode=MODE_VS,.seat=1};
    NetTag tags[8]={{.x=960,.y=540,.depth=1100},{.x=960,.y=540,.depth=300}};
    for (unsigned i=0;i<8;i++) {
        v.players[i].level=1;
        snprintf(v.players[i].name,sizeof v.players[i].name,"Player %u",i+1);
    }
    assert(!draw(&v,tags,1)); /* The starting countdown owns screen center. */
    v.match_tick=460;
    unsigned first=draw(&v,tags,1);
    assert(first>4000 && first<12000);
    uint32_t dark=pixels[497][960];
    assert(dark!=base && (dark&255)>46);
    tags[0].depth=5400;
    assert(draw(&v,tags,1) && (pixels[497][960]&255)>(dark&255));
    tags[0].depth=6000;
    assert(!draw(&v,tags,1));
    tags[0].depth=1100;
    v.cpu_mask=1;
    assert(!draw(&v,tags,1));
    v.cpu_mask=0;
    v.mode=MODE_BALLOON;
    v.scores_ready=1;
    assert(!draw(&v,tags,1));
    v.scores[0]=2;
    assert(draw(&v,tags,1)==first);
    tags[0].x=138;
    assert(!draw(&v,tags,0) && draw(&v,tags,1)==first);
    tags[0].x=960;
    tags[2]=tags[3]=tags[0];
    assert(draw(&v,tags,1)==first);
    v.scores[2]=v.scores[3]=1;
    unsigned two=draw(&v,tags,1);
    assert(two>first && two<3*first);
    v.phase=NET_RESULTS;
    assert(!draw(&v,tags,1));
    v.phase=NET_RACE;
    tags[2].depth=tags[3].depth=0;
    v.players[0].level=100;
    strcpy(v.players[0].name,"WWWWWWWWWWWWWWWW");
    assert(draw(&v,tags,1)>first);
    tags[0].y=92;
    assert(!draw(&v,tags,1)); /* Don't cover the battle scoreboard. */
    puts("Online nameplates, fading, collision, CPU takeover and canvas limits passed.");
    return 0;
}
