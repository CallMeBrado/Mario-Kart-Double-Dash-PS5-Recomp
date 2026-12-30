/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "online.h"
#include "course_preview.h"
#include "team_art.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <string.h>

enum { STRIDE=1952, HEIGHT=1080 };
static uint32_t pixels[STRIDE*(HEIGHT+2)];

static UiRect draw(const OnlineView *view,const char *dir,const char *name)
{
    memset(pixels,0x44,sizeof pixels);
    uint32_t *dst=pixels+STRIDE;
    Tuning wide={.wide_menus=1};
    pad_defaults(&wide.pad[0]);
    UiRect full=online_draw_controls(view,dst,STRIDE,&wide);
    if (full.h==HEIGHT) {
        assert(full.w==1920 && full.x==0 && full.y==0);
        for (int y=-1;y<=HEIGHT;y++) for (int x=0;x<STRIDE;x++) {
            uint32_t c=dst[y*STRIDE+x];
            if (y>=0 && y<HEIGHT && x<1920) assert((c>>24)==255);
            else assert(c==0x44444444);
        }
        if (dir && name) {
            char path[512];
            int n=snprintf(path,sizeof path,"%s/wide-%s.bgra",dir,name);
            assert(n>0 && n<(int)sizeof path);
            FILE *f=fopen(path,"wb");
            assert(f);
            for (int y=0;y<HEIGHT;y++) assert(fwrite(dst+y*STRIDE,4,1920,f)==1920);
            assert(!fclose(f));
        }
    }
    memset(pixels,0x44,sizeof pixels);
    UiRect r=online_draw(view,dst,STRIDE);
    if (full.h!=HEIGHT) assert(full.w==r.w && full.x==r.x && full.y==r.y && full.h==r.h);
    assert(r.x>=0 && r.y>=0 && r.x+r.w<=1920 && r.y+r.h<=HEIGHT);
    for (int y=-1;y<=HEIGHT;++y) for (int x=0;x<STRIDE;++x) {
        uint32_t c=dst[y*STRIDE+x];
        if (x>=r.x && x<r.x+r.w && y>=r.y && y<r.y+r.h) assert((c>>24)==255);
        else assert(c==0x44444444);
    }
    if (dir && name) {
        char path[512];
        int n=snprintf(path,sizeof path,"%s/%s.bgra",dir,name);
        assert(n>0 && n<(int)sizeof path);
        FILE *f=fopen(path,"wb");
        assert(f);
        for (int y=0;y<HEIGHT;++y)
            assert(fwrite(dst+y*STRIDE,sizeof *dst,1920,f)==1920);
        assert(!fclose(f));
    }
    return r;
}

/* Compare a specific region against the previous draw. */
static int changed(const OnlineView *view,int x,int y,int w,int h)
{
    static uint32_t scratch[540*280];
    assert(w*h<=(int)(sizeof scratch/sizeof *scratch));
    uint32_t *src=pixels+(y+1)*STRIDE+240+x;
    for (int j=0;j<h;++j) memcpy(scratch+j*w,src+j*STRIDE,w*sizeof *src);
    draw(view,NULL,NULL);
    for (int j=0;j<h;++j)
        if (memcmp(scratch+j*w,src+j*STRIDE,w*sizeof *src)) return 1;
    return 0;
}

static void check_picture(unsigned course_id,int x,int y)
{
    const uint32_t *preview=course_preview(course_id-1);
    assert(preview);
    for (int j=0;j<184;++j)
        assert(!memcmp(pixels+(y+1+j)*STRIDE+240+x,preview+j*256,256*sizeof *preview));
}

static void check_profile(OnlineView v,const char *out)
{
    // The final character matters, including on the narrowest roster.
    _Static_assert(RACER_NAME_MAX==16,"Update the widest name fixture");
    strcpy(v.players[0].name,"WWWWWWWWWWWWWWWW");
    v.phase=NET_DRIVER;
    draw(&v,out,"driver-name");
    v.players[0].name[15]='I';
    assert(changed(&v,963,88,440,49));
    v.phase=NET_SELECT;
    v.players[0].name[15]='W';
    draw(&v,out,"first-join");
    v.last_level=100;
    v.last_xp=9999;
    assert(changed(&v,1100,55,310,30));
    v.can_switch_name=1;
    assert(changed(&v,66,950,282,70));
    draw(&v,out,"profile");
    v.players[0].name[15]='I';
    assert(changed(&v,963,88,440,49));
    v.use_alias=1;
    strcpy(v.players[0].name,"Racer7253");
    assert(changed(&v,135,950,225,70));
    draw(&v,out,"alias");

    v.last_level=v.last_xp=0;
    v.phase=NET_RESULTS;
    v.seat=1;
    v.count=v.size=2;
    v.track=8;
    v.winner=0;
    strcpy(v.players[0].name,"WWWWWWWWWWWWWWWW");
    draw(&v,out,"long-result");
    v.players[0].name[15]='I';
    assert(changed(&v,150,680,540,80));
    v.players[0].name[15]='W';
    assert(changed(&v,960,344,306,84));
    v.count=v.size=8;
    v.phase=NET_VOTE;
    v.players[0].level=100;
    v.players[0].xp=9999;
    strcpy(v.players[1].name,"Test-12345678901");
    draw(&v,out,"long-grid");
    v.players[0].name[15]='I';
    assert(changed(&v,919,320,235,29));
    // Portrait and rank columns must stay clear of the name.
    v.players[0].name[15]='W';
    assert(!changed(&v,1156,318,211,55));
}

int main(int argc,char **argv)
{
    const char *out=argc>1 ? argv[1] : NULL;
    if (argc>2) {
        course_previews_load(argv[2]);
        team_art_load(argv[2]);
        for (int i=0;i<16;++i) assert(course_preview(i));
    }
    OnlineView view={.size=4,.count=4,.seconds=15,.winner=2,.seat=0,.cursor=2,.track=0,
        .choices={13,7,16,5},
        .drivers=0x1fffe,.karts=0x1ff,
        .players={{"Racer",8,750,3,{7,8,8}},{"QuickFox",2,150,3,{1,2,3}},
                  {"Comet",100,9900,1,{5,6,4}},{"Rocket",1,0,0,{9,10,6}},
                  {"Redline",17,1650,2,{1,13,1}},{"Burnout",23,2250,1,{11,12,2}},
                  {"Apex",3,225,4,{16,4,3}},{"Skyline",9,875,3,{9,19,18}}}};
    check_profile(view,out);
    OnlineView battle=view;
    battle.population=128;
    battle.phase=NET_MODE;
    battle.cursor=1;
    draw(&battle,out,"modes");
    battle.population=0;
    assert(changed(&battle,1130,200,235,72));
    battle.population=-2;
    assert(changed(&battle,1130,200,235,72));
    OnlineView mine=view;
    mine.phase=NET_MODE;
    mine.cursor=4;
    assert(changed(&mine,70,846,540,68));
    draw(&mine,out,"modes-stats");
    mine.phase=NET_MY_STATS;
    mine.players[0].level=0;
    draw(&mine,out,"stats-loading");
    strcpy(mine.error,"Could not load your stats. Check your connection and try again.");
    assert(changed(&mine,460,570,520,60));
    draw(&mine,out,"stats-error");
    mine.error[0]=0;
    mine.players[0].level=8;
    draw(&mine,out,"stats-empty");
    mine.careers[0]=(Career){.played={24,10,5,6},.wins={16,8,2,1},
                              .miles100=8475,.seconds=7899,.streak=3,.best=7};
    assert(changed(&mine,89,429,214,103));
    draw(&mine,out,"my-stats");
    OnlineView career=mine;
    career.profile.draft=(Style){2,3,3,1,511,0};
    career.profile.favorites[0]=7;
    career.profile.favorites[2]=6;
    for (int i=0;i<3;i++) career.profile.uses[i]=12;
    for (unsigned tab=1;tab<=4;tab++) {
        career.profile.tab=tab;
        draw(&career,out,tab==1 ? "style" : tab==2 ? "awards" : tab==3 ? "favorites" : "history");
    }
    career.phase=NET_RESULTS;
    career.seat=0;
    career.careers[0].style.unlocked=6;
    draw(&career,out,"unlock");
    OnlineView board=mine;
    board.phase=NET_BOARD;
    board.board=(Leaderboard){.ready=1,.count=8,.rank=2,.score=75,.total=15};
    for (unsigned i=0;i<8;i++) {
        strcpy(board.board.rows[i].name,view.players[i].name);
        board.board.rows[i].rank=i+1;
        board.board.rows[i].score=80-i*5;
        board.board.rows[i].self=i==1;
    }
    draw(&board,out,"rankings");
    OnlineView friends=view;
    friends.phase=NET_FRIENDS;
    friends.cursor=0;
    friends.friends=(Friends){.code=45728837,.ready=1,.ok=1,.inbox=1,.count=4,.total=4,
        .rows={{12345678,0,2,3,"Skyline","12345678"},{22345678,0,4,4,"Rocket",""},
               {32345678,0,1,0,"QuickFox",""},{42345678,0,0,0,"Apex",""}}};
    draw(&friends,out,"friends");
    friends.friends.dialog=1;
    draw(&friends,out,"friend-actions");
    OnlineView trial=mine;
    trial.phase=NET_COURSES;
    trial.cursor=2;
    draw(&trial,out,"courses");
    trial.phase=NET_TIMES;
    trial.trial=(TrialView){.course=3,.ready=1};
    draw(&trial,out,"empty-times");
    TrialView *t=&trial.trial;
    t->total=t->count=8; t->rank=3; t->personal=3; t->best=98456; t->lap=13453;
    for (unsigned i=0;i<8;i++) {
        t->rows[i].rank=t->rows[i].id=i+1;
        t->rows[i].total=96456+1000*i;
        t->rows[i].lap=13253+100*i;
        strcpy(t->rows[i].name,view.players[i].name);
    }
    draw(&trial,out,"time-board");
    t->by_lap=1;
    assert(changed(&trial,904,190,470,83));
    t->target=1;
    strcpy(t->ghost,"Fast racer");
    trial.phase=NET_RACE;
    t->delta=-348; t->has_delta=1;
    draw(&trial,out,"live-delta");
    trial.phase=NET_RESULTS;
    t->elapsed=98000; t->laps=7; t->record=1;
    for (int i=0;i<7;i++) t->lap_times[i]=14000;
    draw(&trial,out,"time-results");
    mine.players[0].level=100;
    mine.players[0].xp=9999;
    assert(changed(&mine,574,374,174,9));
    OnlineView room=view;
    room.phase=NET_CODE;
    room.room=ROOM_JOIN;
    strcpy(room.code,"047");
    draw(&room,out,"keypad");
    strcpy(room.code,"04715026");
    room.cursor=11;
    draw(&room,out,"keypad-ready");
    room.phase=NET_SELECT;
    draw(&room,out,"invite");
    room.phase=NET_VOTE;
    room.room=ROOM_CREATE;
    room.population=128;
    room.mode=MODE_VS;
    room.size=8;
    room.cursor=0;
    draw(&room,out,"private-host");
    OnlineView rules=room;
    rules.series=(RoomSeries){.rules={MODE_VS,3,3,7,4},.revision=3,.round=2};
    rules.draft=rules.series.rules;
    draw(&rules,out,"series");
    rules.editing=1;
    rules.rule_cursor=1;
    draw(&rules,out,"host-settings");
    rules.seat=1;
    rules.draft=(RoomRules){MODE_BOMB,1,0,3,2};
    draw(&rules,out,"guest-settings");
    rules.editing=0;
    rules.phase=NET_RESULTS;
    rules.series.round=4;
    rules.series.wins[2]=3;
    rules.cpu_mask=0xf0;
    rules.track=1;
    draw(&rules,out,"set-results");
    OnlineView gp=room;
    gp.phase=NET_MODE; gp.cursor=5;
    draw(&gp,out,"host-gp");
    gp.phase=NET_VOTE; gp.cursor=0;
    gp.series=(RoomSeries){.rules={MODE_VS,1,0,0,4,CUP_MUSHROOM,{1,2,3,4}},
                        .round=2,.revision=3,.points={10,6,8,4},.wins={1,0,0,0}};
    draw(&gp,out,"schedule");
    gp.lobby=(Lobby){.ready=7,.member={1,2,3,4},.ping={12,93,38,178}};
    draw(&gp,out,"players-ready");
    gp.focus=2; gp.menu.control=2;
    draw(&gp,out,"manage");
    gp.focus=gp.menu.control=0;
    gp.editing=3;
    gp.menu.saved[0]=(SavedCup){4,{4,2,15,11}};
    draw(&gp,out,"slots");
    gp.editing=2; gp.course_cursor=13;
    gp.draft=(RoomRules){MODE_VS,1,0,0,4,CUP_CUSTOM,{5,16,14,3}};
    draw(&gp,out,"course-editor");
    gp.editing=0; gp.phase=NET_RESULTS; gp.winner=2;
    gp.count=gp.size=8; gp.track=2;
    for (unsigned i=0;i<8;i++) gp.series.places[i]=1+(i+6)%8;
    gp.series.points[2]=18;
    draw(&gp,out,"standings");
    gp.series.round=4;
    draw(&gp,out,"podium");
    room.seat=2;
    room.room=ROOM_JOIN;
    room.population=4;
    room.mode=MODE_SHINE;
    room.choices[0]=2;room.choices[1]=3;room.choices[2]=1;room.choices[3]=5;
    room.size=4;
    draw(&room,out,"private-guest");
    battle.cursor=2;
    assert(changed(&battle,70,566,300,200));
    battle.mode=MODE_SHINE;
    battle.phase=NET_SELECT;
    draw(&battle,out,"battle-select");
    battle.phase=NET_VOTE;
    battle.choices[0]=1; battle.choices[1]=3; battle.choices[2]=5; battle.choices[3]=6;
    draw(&battle,out,"battle-vote");
    battle.phase=NET_LOAD;
    battle.track=5;
    draw(&battle,out,"battle-load");
    battle.phase=NET_RESULTS;
    draw(&battle,out,"battle-results");
    battle.phase=NET_RACE;
    battle.scores_ready=1;
    battle.holder=1;
    battle.scores[0]=60;
    battle.scores[1]=38;
    UiRect score=draw(&battle,out,"shine-hud");
    assert(score.x+score.w/2==960 && score.y>32);
    battle.mode=MODE_BOMB;
    battle.scores[0]=1;
    battle.scores[1]=2;
    battle.target=4;
    draw(&battle,out,"bomb-hud");
    battle.mode=MODE_BALLOON;
    battle.count=3;
    assert(draw(&battle,out,"balloon-hud").w<score.w);
    battle.count=5;
    assert(!draw(&battle,NULL,NULL).w);
    assert(!draw(&view,NULL,NULL).w);
    view.phase=NET_RACE;
    assert(!draw(&view,NULL,NULL).w);
    view.finish_seconds=45;
    UiRect timer=draw(&view,out,"timer");
    assert(timer.w>0 && timer.x+timer.w/2==960 && timer.y>32);
    view.finish_seconds=10;
    assert(changed(&view,timer.x-240,timer.y,timer.w,timer.h));
    view.finish_seconds=0;
    assert(!draw(&view,NULL,NULL).w);
    view.phase=NET_HINT;
    UiRect hint=draw(&view,out,"hint");
    // Clear the checkered heading, P1 badge and top of the first controller.
    assert(hint.y>=160 && hint.y+hint.h<=224);
    assert(hint.x>=800 && hint.x+hint.w<=1680);
    // Both shortcuts share one opaque rectangle. Check the touchpad outline
    // and the Triangle so neither can disappear behind an undersized upload.
    unsigned pad=0,triangle=0;
    for (int y=hint.y;y<hint.y+hint.h;++y) {
        const uint32_t *row=pixels+(y+1)*STRIDE;
        for (int x=940;x<1000;++x) pad+=row[x]==0xffffffff;
        for (int x=1295;x<1343;++x) triangle+=row[x]==0xff48f5bb;
    }
    assert(pad>300 && triangle>100);
    Tuning tuning={0};
    pad_defaults(&tuning.pad[0]);
    for (int style=STYLE_XBOX;style<=STYLE_GC;style++) {
        tuning.glyphs=style;
        UiRect themed=online_draw_controls(&view,pixels+STRIDE,STRIDE,&tuning);
        assert(themed.x==hint.x && themed.w==hint.w);
        unsigned bright=0;
        for (int y=hint.y;y<hint.y+hint.h;y++) for (int x=1295;x<1343;x++)
            bright+=pixels[(y+1)*STRIDE+x]==pad_color(style,12);
        assert(bright>30);
    }
    OnlineView queued={.phase=NET_CONNECT,.mode=MODE_VS,.waiting_track=16,
                       .waiting_players=2,.queue_position=1};
    draw(&queued,out,"queued");
    queued.mode=MODE_SHINE;
    queued.waiting_track=6;
    assert(changed(&queued,200,400,430,260));
    draw(&queued,out,"queued-battle");
    view.phase=NET_DRIVER;
    view.cursor=0;
    draw(&view,out,"driver");
    view.cursor=8;
    assert(changed(&view,58,300,205,108));
    draw(&view,out,"locked");
    view.phase=NET_PARTNER;
    view.cursor=1;
    draw(&view,out,"partner");
    view.phase=NET_KART;
    draw(&view,out,"kart");
    view.players[0].team=(RaceTeam){1,2,3};
    view.cursor=2;
    view.karts=0x1fffff;
    draw(&view,out,"light");
    view.players[0].team=(RaceTeam){7,8,8};
    view.phase=NET_SELECT;
    view.players[0].level=0;
    draw(&view,out,"select");
    view.cursor=6;
    assert(!changed(&view,360,318,500,260)); // No size picker
    view.phase=NET_CONNECT;
    draw(&view,out,"connect");
    view.players[0].level=8;
    view.cursor=2;
    view.phase=NET_VOTE;
    /* Verify all sixteen previews at the full ballot size. */
    for (unsigned cup=0;cup<4;++cup) {
        OnlineView ballot=view;
        char tag[12];
        snprintf(tag,sizeof tag,"cup%u",cup+1);
        for (unsigned i=0;i<4;++i) ballot.choices[i]=4*cup+i+1;
        draw(&ballot,out,tag);
        if (argc>2) for (unsigned i=0;i<4;++i)
            check_picture(ballot.choices[i],78+366*(i%2),329+266*(i/2));
    }
    view.count=1;
    view.seconds=0;
    draw(&view,out,"solo");
    view.seconds=60;
    assert(!changed(&view,600,180,210,120)); // Wait for two racers before timing
    view.count=2;
    assert(changed(&view,600,180,210,120));
    view.seconds=59;
    assert(changed(&view,600,180,210,120));
    draw(&view,out,"duel");
    view.count=4;
    draw(&view,out,"vote");
    /* A player's vote is a slot. The roster follows the course in that slot. */
    view.choices[0]=14;
    assert(!changed(&view,928,344,230,23));
    view.choices[2]=12;
    assert(changed(&view,928,344,230,23));
    view.choices[2]=16;
    view.track=16;
    view.cpu_mask=2;
    strcpy(view.players[1].name,"CPU_2");
    view.phase=NET_LOAD;
    draw(&view,out,"load");
    if (argc>2) check_picture(view.track,422-128,469-92);
    view.players[1].level=100;
    view.players[1].xp=9900;
    assert(!changed(&view,840,440,540,150)); // A CPU has no visible XP
    view.phase=NET_RESULTS;
    view.winner=1;
    draw(&view,out,"results");
    view.cpu_mask=0;
    assert(changed(&view,840,440,540,150));
    view.players[1]=(Racer){"QuickFox",2,150,3,{1,2,3}};
    for (unsigned size=2;size<=8;++size) {
        view.count=view.size=size;
        view.seat=size-1;
        view.phase=NET_LOAD;
        draw(&view,NULL,NULL);
    }
    view.phase=NET_VOTE;
    view.track=0;
    view.seconds=5;
    view.careers[1]=(Career){.played={24,10,5,6},.wins={16,8,2,1},
                              .miles100=8475,.seconds=7899,.streak=3,.best=7};
    view.careers[2]=(Career){.played={6},.wins={6},.miles100=512,.seconds=1324,.streak=6,.best=6};
    view.focus=2;
    view.show_stats=1;
    draw(&view,out,"player-card");
    view.careers[1].miles100++;
    assert(changed(&view,545,465,210,59));
    view.focus=3;
    draw(&view,out,"unbeaten");
    view.focus=4;
    draw(&view,out,"new-player");
    view.focus=view.show_stats=0;
    draw(&view,out,"vote8");
    /* The last player's vote must also update the course totals. */
    view.players[7].vote=2;
    assert(changed(&view,344,627,60,90));
    view.phase=NET_RESULTS;
    view.track=16;
    view.winner=7;
    view.cpu_mask=1;
    strcpy(view.players[3].name,"WWWWWWWWWWWWWWWW");
    strcpy(view.players[0].name,"CPU_1");
    draw(&view,out,"results8");
    view.careers[1].wins[1]--;
    assert(changed(&view,1020,380,245,38));
    view.count=view.size=4;
    view.seat=1;
    view.winner=2;
    draw(&view,out,"results4");
    view.phase=NET_ERROR;
    strcpy(view.error,"Set up your matchmaking server before joining an online race.");
    draw(&view,out,"error");
    /* Check bounded fields even if a caller supplies an invalid snapshot. */
    memset(&view,255,sizeof view);
    for (unsigned i=NET_SEARCH;i<=NET_FRIENDS;++i) {
        view.phase=i;
        draw(&view,NULL,NULL);
    }
    course_previews_load(NULL);
    team_art_load(NULL);
    assert(!course_preview(0) && !course_preview(16));
    puts("Online lobby panels PASS");
}
