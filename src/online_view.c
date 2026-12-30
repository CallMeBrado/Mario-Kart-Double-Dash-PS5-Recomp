/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "online.h"
#include "course_preview.h"
#include "team_art.h"
#include <stdio.h>
#include <string.h>

/* Match the width and top band of the player menu. Everything inside the
 * returned rectangle is opaque so the GL path can reuse its UI texture. */
enum { LEFT=240, W=1440, CAPACITY=sizeof(((OnlineView *)0)->players)/sizeof(Racer) };
typedef struct { uint32_t *p; int stride,style,switch_key; char *hint; int margin; } Surface;
static Surface shifted(Surface s,int dx)
{
    if (s.margin) s.p+=dx;
    return s;
}
/* Only one port-authored hint is formatted at a time. */
#define PAD_HINT(surface,literal) pad_hint((surface).hint,192,(surface).style,literal)
static const uint32_t ink=0xff06173f, white=0xffffffff, gold=0xffffda32,
    ice=0xffb8eaff, sky=0xff49ceff, navy=0xff0a2860;
static const uint32_t seats[]={0xfff43c43,0xff2886f6,0xff00ae78,0xffffa700,
                               0xff984dec,0xffdc438a,0xff00899e,0xffc9541f};
_Static_assert(CAPACITY<=sizeof seats/sizeof *seats,"Each racer needs a color");
static const char *const courses[]={
    "Luigi Circuit","Peach Beach","Baby Park","Dry Dry Desert",
    "Mushroom Bridge","Mario Circuit","Daisy Cruiser","Waluigi Stadium",
    "Sherbet Land","Mushroom City","Yoshi Circuit","DK Mountain",
    "Wario Colosseum","Dino Dino Jungle","Bowser's Castle","Rainbow Road"
};
enum { COURSE_COUNT=sizeof courses/sizeof *courses };
static const char *const arenas[]={
    "Cookie Land","Nintendo GameCube","Block City","Pipe Plaza","Luigi's Mansion","Tilt-A-Kart"
};
enum { ARENA_COUNT=sizeof arenas/sizeof *arenas };

static const char *mode_name(unsigned mode)
{
    switch (mode) {
    case MODE_BALLOON: return "Balloon Battle";
    case MODE_SHINE: return "Shine Thief";
    case MODE_BOMB: return "Bob-omb Blast";
    default: return "VS Race";
    }
}

static const char *cup_name(unsigned cup)
{
    static const char *const names[]={"VS Race","Mushroom Cup","Flower Cup","Star Cup",
                                      "Special Cup","All-Cup Tour","Custom Cup"};
    return cup<=CUP_CUSTOM ? names[cup] : "Grand Prix";
}

static const char *const titles[]={"Racer","On the Grid","Race Winner","Triple Threat","Arena Ace",
    "Cup Champion","Victory Lane","Veteran","Prestige Driver","All-Rounder","Long Haul"};
static const char *const goals[]={"","Finish an online match","Win a match","Win three in a row",
    "Win a battle","Win an online cup","Win ten matches","Finish 100 matches","Prestige once",
    "Win in all four modes","Drive 50 online miles"};
static const char *const badges[]={"None","Flag","Star","Bolt","Crown","Trophy","Flame","Shield","Diamond","Globe","Wing"};
static const char *const colors[]={"Ice","Gold","Mint","Coral","Violet","Pink","Orange","Silver"};
static const char *const profile_tabs[]={"Stats","Style","Achievements","Favorites","History"};

/* Votes refer to slots. Titles and previews take one-based course IDs. */
static const char *course_name(unsigned id,unsigned mode)
{
    if (battle_mode(mode)) return id && id<=ARENA_COUNT ? arenas[id-1] : "Arena unavailable";
    return id && id<=COURSE_COUNT ? courses[id-1] : "Course unavailable";
}

static void box(Surface s,int x,int y,int w,int h,uint32_t c)
{
    for (int j=0;j<h;++j) {
        uint32_t *row=s.p+(j+y)*s.stride+x;
        for (int i=0;i<w;++i) row[i]=c;
    }
}

static void panel(Surface s,int x,int y,int w,int h,uint32_t c)
{
    for (int j=0;j<h;++j) box(s,x+(h-2*j)/12,y+j,w,1,c);
}

static void dot(Surface s,int x,int y,int radius,uint32_t c)
{
    int width=radius;
    for (int j=0;j<=radius;++j) {
        while (width*width+j*j>radius*radius) --width;
        box(s,x-width,y+j,2*width+1,1,c);
        if (j) box(s,x-width,y-j,2*width+1,1,c);
    }
}

static void text(Surface s,int x,int baseline,int size,uint32_t c,const char *str)
{
    ui_label(s.p,s.stride,x,baseline,size,c,str);
    if (size>=24) ui_label(s.p,s.stride,x+1,baseline,size,c,str);
}

static void centered(Surface s,int x,int y,int size,uint32_t c,const char *str)
{
    text(s,x-ui_label_width(size,str)/2,y,size,c,str);
}

static int fit(const char *str,int size,int width)
{
    while (size>12 && ui_label_width(size,str)>width) --size;
    return size;
}

static void chevron(Surface s,int x,int y,int h,int w,uint32_t c)
{
    for (int j=0;j<h;++j) {
        int offset=(h-1-j<j ? h-1-j : j)*2/3;
        box(s,x+offset,y+j,w,1,c);
    }
}

static void racer_banner(Surface s,const OnlineView *v)
{
    char name[RACER_NAME_MAX+1],progress[48];
    snprintf(name,sizeof name,"%.*s",RACER_NAME_MAX,v->players[0].name);
    if (!name[0]) strcpy(name,"Racer");
    if (v->last_level)
        snprintf(progress,sizeof progress,"Last seen   Lv. %u   %u XP",v->last_level,v->last_xp);
    else strcpy(progress,"View XP in My Stats");

    panel(s,940,49,481,94,ink);
    panel(s,940,49,7,94,sky);
    text(s,973,81,22,ice,"Racing as");
    int size=fit(progress,21,287);
    text(s,1394-ui_label_width(size,progress),81,size,ice,progress);
    text(s,973,125,fit(name,38,421),gold,name);
}

static void population(Surface s,const OnlineView *v)
{
    s=shifted(s,112);
    const int vote=v->phase==NET_VOTE;
    int x=vote ? 1030 : 1132, y=vote ? 214 : 204;
    int width=vote ? 192 : 223;
    int available=v->population>=0 && v->population<=128;
    char label[32];
    if (available) snprintf(label,sizeof label,"%d online",v->population);
    else strcpy(label,v->population==-1 ? "Checking..." : "Unavailable");
    panel(s,x,y,width,64,0xff164482);
    panel(s,x+3,y+3,width-6,58,navy);
    dot(s,x+30,y+32,8,available ? 0xff48f5bb : ice);
    centered(s,x+(width+32)/2,y+41,fit(label,26,width-57),white,label);
}

static void header(Surface s,const OnlineView *v)
{
    int pad=s.margin;
    box(s,-pad,0,W+2*pad,1080,ink);
    for (int y=40;y<152;++y) {
        box(s,-pad,y,W+2*pad,1,0xff0a45ad);
        for (int j=pad ? -11 : 0;j<(pad ? 77 : 64);++j) {
            int x=j*22+(y/14%2)*11;
            if (x>=-pad && x+11<=W+pad) box(s,x,y,11,1,0xff1f70d4);
        }
    }
    box(s,-pad,152,W+2*pad,5,sky);
    box(s,-pad,157,W+2*pad,4,0xff1770ec);
    s=shifted(s,-150);
    for (int i=0;i<9;++i) {
        int x=58+i*18;
        for (int j=0;j<6;++j) {
            int y=52+j*14;
            panel(s,x-j*3,y,18,14,(i+j)%2 ? ink : white);
        }
    }
    panel(s,215,40,603,112,ink);
    for (int i=0;i<3;++i) panel(s,830+i*31,40,18,112,i==0 ? gold : white);
    text(s,266,128,72,0xffad5b02,"ONLINE PLAY");
    text(s,266,123,72,gold,"ONLINE PLAY");
    text(s,268,123,72,gold,"ONLINE PLAY");
    /* Lean the title forward without rotating the stationary checker band. */
    for (int y=50;y<138;++y) {
        uint32_t *row=s.p+y*s.stride+236;
        memmove(row+(138-y)/5,row,540*sizeof *row);
    }
    s=shifted(s,294);
    if (v->phase==NET_SELECT || (v->phase>=NET_DRIVER && v->phase<=NET_CODE))
        racer_banner(s,v);
    else {
        panel(s,1080,62,345,70,ink);
        const char *title=v->phase==NET_FRIENDS ? "Friends" : v->phase==NET_COURSES || v->trial.course ? "Time Trials" :
                         v->phase==NET_BOARD ? "Rankings" : v->phase==NET_MY_STATS ? "My Stats" : v->series.rules.cup ? "Grand Prix" :
                         v->room && (v->phase==NET_ERROR || v->phase==NET_CONNECT)
                        ? "Private room" : mode_name(v->mode);
        centered(s,1250,110,fit(title,38,318),white,title);
    }
}

enum { CROSS, CIRCLE, TRIANGLE, DPAD, SQUARE };
static void button(Surface s,int x,int y,int key)
{
    dot(s,x,y,23,0xff6186c8);
    dot(s,x,y,21,ink);
    if (key==DPAD) {
        box(s,x-13,y-4,27,9,white);
        box(s,x-4,y-13,9,27,white);
    } else if (s.style) {
        static const int keys[]={14,13,12,0,15};
        centered(s,x,y+9,26,pad_color(s.style,keys[key]),pad_label(s.style,keys[key]));
    } else if (key==SQUARE) {
        box(s,x-11,y-11,23,23,0xfff995dc);
        box(s,x-8,y-8,17,17,ink);
    } else if (key==CIRCLE) {
        dot(s,x,y,13,0xffff747d);
        dot(s,x,y,9,ink);
    } else if (key==CROSS) {
        for (int j=-9;j<=9;++j) {
            box(s,x+j-2,y+j,5,1,sky);
            box(s,x-j-2,y+j,5,1,sky);
        }
    } else {
        uint32_t mint=0xff48f5bb;
        for (int j=0;j<21;++j) {
            box(s,x-j*3/5-2,y-11+j,4,1,mint);
            box(s,x+j*3/5-1,y-11+j,4,1,mint);
        }
        box(s,x-13,y+7,27,4,mint);
    }
}

/* The DualSense touchpad tapers toward the sticks. */
static void touchpad(Surface s,int x,int y)
{
    for (int j=0;j<31;++j) {
        int half=29-j/5;
        if (j<3) half-=3-j;
        if (j>27) half-=j-27;
        box(s,x-half,y+j-15,2*half+1,1,white);
        if (j>=3 && j<28)
            box(s,x-half+3,y+j-15,2*half-5,1,navy);
    }
    for (int j=-1;j<=1;++j)
        for (int i=-3;i<=3;++i)
            box(s,x+6*i-1,y+6*j-1,2,2,ice);
}

static UiRect menu_shortcuts(Surface s)
{
    /* Keep both shortcuts in one upload, below the heading, to the right
     * of the P1 badge and above the first controller. */
    enum { X=600, Y=164, WIDTH=788, HEIGHT=56, MID=Y+26 };
    box(s,X,Y,WIDTH,HEIGHT,ink);
    box(s,X,Y+HEIGHT-3,WIDTH,3,sky);
    text(s,620,MID+10,30,white,"Hold");
    touchpad(s,730,MID);
    text(s,772,MID+10,30,white,"for port settings");
    box(s,1034,MID-16,2,33,0xff6186c8);
    button(s,1079,MID,TRIANGLE);
    text(s,1121,MID+10,30,white,"Online Play");
    chevron(s,1320,MID-15,30,8,gold);
    chevron(s,1339,MID-15,30,8,gold);
    return (UiRect){LEFT+X,Y,WIDTH,HEIGHT};
}

static void footer(Surface s,const OnlineView *v)
{
    unsigned phase=v->phase;
    int select=phase==NET_SELECT,vote=phase==NET_VOTE;
    int picking=phase>=NET_DRIVER && phase<=NET_MODE;
    box(s,-s.margin,928,W+2*s.margin,3,sky);
    box(s,-s.margin,931,W+2*s.margin,108,navy);
    if (phase==NET_COURSES) {
        button(s,78,985,DPAD); text(s,118,995,27,white,"Choose course");
        button(s,556,985,CROSS); text(s,596,995,27,white,"View records");
        button(s,1130,985,CIRCLE); text(s,1170,995,27,white,"Back");
        return;
    }
    if (phase==NET_TIMES) {
        button(s,66,985,DPAD); text(s,104,995,24,white,"Racer / page");
        button(s,339,985,CROSS); text(s,380,995,24,v->trial.count ? gold : ice,"Race ghost");
        button(s,636,985,SQUARE); text(s,679,995,24,v->trial.personal ? white : ice,"My ghost");
        button(s,932,985,TRIANGLE); text(s,969,995,24,white,"Solo");
        button(s,1195,985,CIRCLE); text(s,1235,995,24,white,"Back");
        return;
    }
    if (phase==NET_RESULTS && v->trial.course) {
        button(s,1011,985,CIRCLE); text(s,1052,995,27,white,"Course records");
        return;
    }
    if ((phase==NET_ERROR && v->retry) || (phase==NET_CONNECT && v->resuming)) {
        button(s,1130,985,CIRCLE); text(s,1172,995,27,white,"Cancel");
        return;
    }
    if (phase==NET_BOARD) {
        button(s,70,985,DPAD); text(s,108,995,25,white,"Category / page");
        button(s,439,985,SQUARE); text(s,480,995,25,white,v->board.weekly ? "All time" : "This week");
        button(s,798,985,CROSS); text(s,838,995,25,white,"Refresh");
        button(s,1156,985,CIRCLE); text(s,1195,995,25,white,"Back");
        return;
    }
    if (phase==NET_MY_STATS) {
        if (v->players[0].level) {
            text(s,71,994,25,ice,PAD_HINT(s,"L1"));
            for (unsigned i=0;i<5;i++)
                centered(s,200+i*182,994,24,v->profile.tab==i ? gold : white,profile_tabs[i]);
            text(s,1018,994,25,ice,PAD_HINT(s,"R1"));
            button(s,1170,985,CIRCLE); text(s,1211,995,29,white,"Back");
            return;
        }
        if (v->players[0].level || v->error[0]) {
            button(s,94,985,CROSS);
            text(s,135,995,29,white,v->error[0] ? "Try again" : "Refresh");
        }
        button(s,1170,985,CIRCLE); text(s,1211,995,29,white,"Back");
        return;
    }
    if (phase==NET_MODE) {
        button(s,82,985,DPAD); text(s,123,995,27,white,"Choose");
        button(s,306,985,CROSS); text(s,347,995,27,white,v->cursor==6 ? "Open friends" : v->cursor==5 ? "Host Grand Prix" :
                                     v->cursor==4 ? "View stats" : "Public");
        if (v->cursor<4) {
            button(s,516,985,SQUARE); text(s,557,995,27,white,"Create room");
        }
        button(s,840,985,TRIANGLE); text(s,881,995,27,white,"Join by code");
        button(s,1215,985,CIRCLE); text(s,1256,995,27,white,"Back");
        return;
    }
    if (phase==NET_FRIENDS && !v->friends.keypad) {
        button(s,70,985,DPAD); text(s,108,995,25,white,v->friends.dialog ? "Choose" : "Player / page");
        button(s,369,985,CROSS); text(s,408,995,25,gold,v->friends.dialog==2 ? "Confirm" : "Select");
        if (!v->friends.dialog) {
            button(s,596,985,TRIANGLE); text(s,634,995,25,white,"Add friend");
            button(s,885,985,SQUARE); text(s,924,995,25,white,"Refresh");
        }
        button(s,1175,985,CIRCLE); text(s,1215,995,25,white,"Back");
        return;
    }
    if (vote && v->editing==3) {
        button(s,78,985,DPAD); text(s,118,995,26,white,"Slot");
        button(s,343,985,CROSS); text(s,383,995,26,white,"Load");
        button(s,676,985,SQUARE); text(s,718,995,26,white,v->menu.overwrite ? "Replace" : "Save");
        button(s,1115,985,CIRCLE); text(s,1155,995,26,white,"Back");
        return;
    }
    if (vote && v->editing==2) {
        button(s,67,985,DPAD); text(s,102,995,25,white,"Move");
        button(s,251,985,CROSS); text(s,286,995,25,white,"Add / remove");
        button(s,545,985,SQUARE); text(s,581,995,25,white,"Undo last");
        button(s,835,985,TRIANGLE);
        text(s,874,995,25,v->draft.rounds>=2 ? gold : ice,"Apply cup");
        text(s,1048,995,24,ice,PAD_HINT(s,"R1  Slots"));
        button(s,1240,985,CIRCLE); text(s,1278,995,25,white,"Back");
        return;
    }
    if (vote && v->editing) {
        if (!v->seat) {
            button(s,83,985,DPAD); text(s,124,995,26,white,"Choose and change");
            button(s,627,985,CROSS); text(s,667,995,26,gold,v->draft.cup==CUP_CUSTOM ? "Choose courses" : "Apply settings");
        }
        button(s,1140,985,CIRCLE); text(s,1180,995,26,white,v->seat ? "Back" : "Cancel");
        return;
    }
    if (vote && v->menu.control) {
        button(s,80,985,DPAD); text(s,120,995,26,white,"Choose");
        button(s,549,985,CROSS); text(s,593,995,26,gold,v->menu.control==2 ? "Confirm" : "Select");
        button(s,1115,985,CIRCLE); text(s,1155,995,26,white,"Cancel");
        return;
    }
    if (vote && v->room && !v->seat && v->focus>1) {
        button(s,70,985,DPAD); text(s,111,995,25,white,"Player");
        button(s,300,985,CROSS); text(s,340,995,25,white,v->show_stats ? "Close stats" : "View stats");
        button(s,598,985,TRIANGLE); text(s,637,995,25,gold,"Manage");
        button(s,871,985,SQUARE); text(s,911,995,25,white,"Lobby");
        button(s,1165,985,CIRCLE); text(s,1204,995,25,white,"Back");
        return;
    }
    if (phase==NET_CODE || phase==NET_FRIENDS || (vote && v->focus)) {
        int code=phase==NET_CODE || phase==NET_FRIENDS;
        button(s,95,985,DPAD); text(s,135,995,27,white,code ? "Choose" : "Player");
        button(s,375,985,CROSS);
        text(s,415,995,27,white,code ? "Select" : v->show_stats ? "Close stats" : "View stats");
        button(s,720,985,SQUARE); text(s,760,995,27,white,code ? "Delete digit" : v->series.rules.cup ? "Back to cup" : "Back to vote");
        button(s,1115,985,CIRCLE); text(s,1155,995,27,white,"Back");
        return;
    }
    if (vote) {
        button(s,75,985,DPAD); text(s,114,995,26,white,v->series.rules.cup ? "Browse" : "Choose");
        button(s,299,985,CROSS); text(s,338,995,26,white,v->series.rules.cup ? "Next up" : "Vote");
        button(s,480,985,SQUARE); text(s,519,995,26,white,"Players");
        if (v->room && v->series.revision) {
            box(s,693,965,58,39,white);
            box(s,696,968,52,33,ink);
            centered(s,722,993,23,white,PAD_HINT(s,"L1"));
            text(s,764,995,26,white,"Rules");
        }
        if (v->room && v->seat && v->seat<8) {
            text(s,888,995,25,gold,v->lobby.ready&(1u<<v->seat) ? PAD_HINT(s,"R1  Unready") : PAD_HINT(s,"R1  Ready"));
        } else if (v->room && !v->seat && (v->count>=2 || v->series.rules.cpus)) {
            button(s,918,985,TRIANGLE);
            text(s,957,995,26,v->count<=8 && v->lobby.ready==(1u<<v->count)-1 ? gold : ice,"Start");
        }
        button(s,1115,985,CIRCLE);
        text(s,1155,995,26,white,v->room ? "Leave room" : "Cancel");
        return;
    }
    if (select) {
        if (v->can_switch_name) {
            button(s,95,985,TRIANGLE);
            text(s,134,995,26,white,v->use_alias ? "Use PS5 name" : "Use alias");
        }
        int swap=v->can_switch_name ? 414 : 95;
        button(s,swap,985,SQUARE);
        text(s,swap+40,995,26,white,"Swap drivers");
    }
    if (picking) {
        button(s,95,985,DPAD);
        text(s,134,995,29,white,"Choose");
    }
    if (select || picking) {
        button(s,725,985,CROSS);
        const char *find=v->trial.course ? "Start trial" :
                         v->room==ROOM_CREATE ? "Create room" : v->room==ROOM_JOIN ? "Join room" :
                         battle_mode(v->mode) ? "Find a battle" : "Find a race";
        text(s,765,995,29,white,select ? find : "Confirm");
    }
    button(s,1115,985,CIRCLE);
    text(s,1155,995,29,white,phase==NET_RESULTS ? (v->room ? "Leave room" : "Leave lobby") :
        select || picking || phase==NET_ERROR ? "Back" : "Cancel");
}

/* The ballot and results use the original 256x184 disc image. Only the
 * pre-race course collection uses reduced thumbnails. */
static void course(Surface s,int x,int y,unsigned id,int small,unsigned mode)
{
    const uint32_t *image=battle_mode(mode) ? arena_preview(id-1) : course_preview(id-1);
    if (!image) {
        char number[12]="?";
        if (id && id<=COURSE_COUNT) snprintf(number,sizeof number,"%02u",id);
        dot(s,x,y,small ? 23 : 76,ink);
        dot(s,x,y,small ? 20 : 70,0xff175eb9);
        centered(s,x,y+(small ? 7 : 21),small ? 19 : 60,white,number);
        return;
    }
    int w=small==2 ? 128 : small ? 64 : 256,h=small==2 ? 92 : small ? 46 : 184;
    x-=w/2;
    y-=h/2;
    box(s,x-4,y-4,w+8,h+8,ink);
    box(s,x-2,y-2,w+4,h+4,white);
    for (int j=0;j<h;++j) {
        uint32_t *row=s.p+(y+j)*s.stride+x;
        if (!small) {
            memcpy(row,image+j*w,w*sizeof *row);
            continue;
        }
        if (small==2) {
            for (int i=0;i<w;i++) row[i]=image[j*512+2*i];
            continue;
        }
        const uint32_t *src=image+j*4*256;
        for (int i=0;i<w;++i,src+=4) {
            unsigned rb=0x80008,g=0x800;
            for (int a=0;a<4;++a) for (int b=0;b<4;++b) {
                uint32_t pixel=src[256*a+b];
                rb+=pixel&0xff00ff;
                g+=pixel&0xff00;
            }
            row[i]=0xff000000 | ((rb>>4)&0xff00ff) | ((g>>4)&0xff00);
        }
    }
}

static const char *const drivers[]={
    "Baby Mario","Baby Luigi","Paratroopa","Koopa Troopa","Peach","Daisy",
    "Mario","Luigi","Wario","Waluigi","Yoshi","Birdo","Donkey Kong","Diddy Kong",
    "Bowser","Bowser Jr.","Toad","Toadette","King Boo","Petey Piranha"
};
static const char *const karts[]={
    "Red Fire","DK Jumbo","Turbo Yoshi","Koopa Dasher","Heart Coach","Goo-Goo Buggy",
    "Wario Car","Koopa King","Green Fire","Barrel Train","Turbo Birdo","Para-Wing",
    "Bloom Coach","Rattle Buggy","Waluigi Racer","Bullet Blaster","Toad Kart",
    "Toadette Kart","Boo Pipes","Piranha Pipes","Parade Kart"
};
_Static_assert(sizeof drivers/sizeof *drivers==DRIVER_COUNT && sizeof karts/sizeof *karts==KART_COUNT,
               "Incomplete roster");

static const char *team_name(unsigned id,int kart)
{
    if (kart) return id<KART_COUNT ? karts[id] : "Choose kart";
    return id && id<=DRIVER_COUNT ? drivers[id-1] : "Choose driver";
}

static const char *weight(unsigned n)
{
    return n==0 ? "Light" : n==1 ? "Medium" : n==2 ? "Heavy" : "Any class";
}

/* Native CMPR menu artwork has cutout alpha. Missing artwork never hides
 * the text labels or prevents navigating an otherwise supported disc. */
static void icon(Surface s,int x,int y,int size,unsigned id,int kart,int dim)
{
    int w,h;
    const uint32_t *art=kart ? kart_art(id,&w,&h) : driver_art(id,&w,&h);
    if (!art) {
        if (size>=48) centered(s,x,y+size/6,size/2,ice,"?");
        return;
    }
    for (int j=0;j<size;j++) {
        const uint32_t *src=art+((2*j+1)*h/(2*size))*w;
        uint32_t *dst=s.p+(y-size/2+j)*s.stride+x-size/2;
        for (int i=0;i<size;i++) {
            uint32_t p=src[(2*i+1)*w/(2*size)];
            if (p>>24) dst[i]=dim ? 0xff5275a5 : p;
        }
    }
}

static void team_summary(Surface s,RaceTeam t,int step)
{
    static const char *const roles[]={"Driver","Partner","Kart"};
    unsigned picks[]={t.front,t.rear,t.kart};
    text(s,889,253,39,white,"Your team");
    for (int i=0;i<3;i++) {
        int active=step==i, y=302+181*i;
        // Backing out midway through selection can leave an incompatible kart.
        int picked=step>=i && !(step==3 && i==2 && !valid_team(t));
        unsigned id=picks[i];
        uint32_t accent=active ? gold : step>i ? sky : 0xff345a94;
        panel(s,885,y,467,162,accent);
        panel(s,889,y+4,459,154,navy);
        dot(s,972,y+81,66,ink);
        if (picked) icon(s,972,y+81,108,id,i==2,0);
        else centered(s,972,y+98,52,0xff6186c8,"?");
        text(s,1066,y+46,23,accent,roles[i]);
        if (picked) {
            const char *name=team_name(id,i==2);
            text(s,1066,y+94,fit(name,34,257),white,name);
            const char *kind=i==2 ? weight(id==PARADE_KART ? 3 : kart_weight(id)) : weight(driver_weight(id));
            text(s,1066,y+130,23,ice,kind);
        } else text(s,1066,y+99,26,ice,step==3 ? "Choose a kart" : "Up next");
    }
}

static void picker(Surface s,const OnlineView *v)
{
    Surface original=s;
    s=shifted(s,-144);
    const int kart=v->phase==NET_KART,step=kart ? 2 : v->phase==NET_PARTNER;
    const char *heading=kart ? "Choose your kart" : step ? "Choose your partner" : "Choose your driver";
    text(s,76,253,44,white,heading);
    char number[12];
    snprintf(number,sizeof number,"%d / 3",step+1);
    panel(original,702,206,112,60,gold);
    centered(original,758,247,29,ink,number);
    RaceTeam t=v->players[0].team;
    unsigned ids[KART_COUNT];
    unsigned count=kart ? team_karts(t,ids) : DRIVER_COUNT;
    int columns=kart ? 3 : 4, height=kart ? 181 : 108;
    int width=kart ? 254 : 190;
    if (s.margin) width+=144/columns;
    int unavailable=0,duplicate=0;
    for (unsigned i=0;i<count;i++) {
        int x=70+(i%columns)*width,y=298+(i/columns)*height;
        int w=width-12,h=height-9,focus=i==v->cursor;
        unsigned id=kart ? ids[i] : driver_at(i);
        int locked=!((kart ? v->karts : v->drivers)&(1u<<id));
        int used=step==1 && id==t.front;
        const char *name=team_name(id,kart);
        box(s,x,y,w,h,focus ? white : locked ? 0xff22416e : used ? sky : 0xff217ddb);
        box(s,x+4,y+4,w-8,h-8,focus ? gold : locked ? navy : 0xff104696);
        int cx=x+w/2;
        icon(s,cx,y+(kart ? 68 : 37),kart ? 111 : 60,id,kart,locked);
        if (locked) {
            dot(s,x+22,y+20,8,ice);
            dot(s,x+22,y+20,5,ink);
            box(s,x+11,y+20,22,15,ice);
            dot(s,x+22,y+27,3,ink);
        } else if (used) {
            box(s,x+5,y+5,34,24,sky);
            centered(s,x+22,y+22,17,ink,"P1");
        }
        centered(s,cx,y+h-12,fit(name,kart ? 26 : 21,w-15),
                 focus ? ink : locked ? 0xff93afcf : white,name);
        if (focus) {
            unavailable=locked;
            duplicate=used;
            if (kart) t.kart=id;
            else if (step) t.rear=id;
            else t.front=id;
        }
    }
    s=original;
    team_summary(shifted(s,94),t,step);
    char note[100];
    if (unavailable) snprintf(note,sizeof note,"Locked on this save. Unlock it in Grand Prix.");
    else if (duplicate) snprintf(note,sizeof note,"Already driving. Pick a different partner.");
    else if (kart) snprintf(note,sizeof note,"%s team  /  Showing compatible karts",weight(team_weight(t)));
    else if (step) snprintf(note,sizeof note,"%s team  /  The heavier driver sets the kart class.",weight(team_weight(t)));
    else snprintf(note,sizeof note,"Choose who starts at the wheel. Switch drivers with %s during a race.",pad_label(s.style,s.switch_key));
    centered(s,720,889,25,unavailable || duplicate ? gold : ice,note);
}

static void mode_symbol(Surface s,int x,int y,unsigned mode)
{
    if (battle_mode(mode)) {
        int w,h;
        const uint32_t *image=battle_icon(mode==MODE_BALLOON ? 0 : mode==MODE_SHINE ? 1 : 2,&w,&h);
        if (image && w==40 && h==40) {
            for (int j=0;j<h;j++) for (int i=0;i<w;i++) {
                uint32_t p=image[j*w+i];
                if ((p>>24)>127) s.p[(y+j-20)*s.stride+x+i-20]=p|0xff000000;
            }
            return;
        }
    }
    box(s,x-18,y-16,3,35,white);
    for (int j=0;j<3;j++) for (int i=0;i<5;i++)
        box(s,x-15+6*i,y-16+6*j,6,6,(i+j)%2 ? white : navy);
}

static void mode_picker(Surface s,const OnlineView *v)
{
    static const char *const rules[4][2]={
        {"Race to the finish","on 16 courses."},
        {"Pop rival balloons.","Keep one to win."},
        {"Hold the Shine until","your timer hits zero."},
        {"Hit rivals with bombs","to fill your stars."}
    };
    const int extra=s.margin ? 144 : 0;
    text(shifted(s,-extra),70,248,46,white,"Choose a mode");
    for (int i=0;i<2;i++) {
        int x=i ? 784 : 463;
        panel(s,x,204,i ? 320 : 292,64,navy);
        box(s,x+20,217,58,39,white);
        box(s,x+23,220,52,33,ink);
        centered(s,x+49,245,23,white,i ? PAD_HINT(s,"R1") : PAD_HINT(s,"L1"));
        text(s,x+96,245,26,white,i ? "World rankings" : "Time Trials");
    }
    for (unsigned i=0;i<4;i++) {
        unsigned mode=online_mode_at(i);
        int x=70+662*(i%2),y=282+284*(i/2),w=0,h=0;
        int focus=i==v->cursor;
        uint32_t fore=focus ? ink : white;
        Surface card=shifted(s,i%2 ? 0 : -extra);
        box(card,x,y+7,638+extra,260,0xff020d2e);
        box(card,x,y,638+extra,260,focus ? white : 0xff217ddb);
        box(card,x+5,y+5,628+extra,250,focus ? gold : 0xff104696);
        Surface original=s;
        s=shifted(card,extra/3);
        const uint32_t *shot=i ? battle_scene(i-1,&w,&h) : NULL;
        if (shot && w==272 && h==160) {
            box(s,x+20,y+46,280,168,ink);
            for (int j=0;j<160;j++)
                memcpy(s.p+(y+50+j)*s.stride+x+24,shot+272*j,272*sizeof *shot);
        } else course(s,x+160,y+130,i ? i : 6,0,mode);
        s=shifted(card,2*extra/3);
        const char *title=mode_name(mode);
        text(s,x+320,y+69,fit(title,38,298),fore,title);
        for (int j=0;j<2;j++) {
            const char *line=rules[i][j];
            text(s,x+320,y+119+33*j,fit(line,25,300),focus ? navy : ice,line);
        }
        panel(s,x+320,y+178,287,55,ink);
        mode_symbol(s,x+353,y+206,mode);
        centered(s,x+484,y+215,24,white,i ? "2 to 4 players" : "2 to 8 racers");
        s=original;
    }
    static const char *const shortcuts[]={"My Stats","Grand Prix","Friends"};
    for (int i=0;i<3;i++) {
        int x=70+i*441,active=v->cursor==4u+i;
        uint32_t fore=active ? ink : white;
        Surface original=s;
        s=shifted(s,(2*i-3)*extra/3);
        box(s,x,846,418+2*extra/3,68,active ? white : 0xff217ddb);
        box(s,x+4,850,410+2*extra/3,60,active ? gold : navy);
        if (i==2) {
            dot(s,x+52,870,9,fore); dot(s,x+34,875,7,fore);
            box(s,x+39,882,27,13,fore); box(s,x+24,886,13,9,fore);
        } else if (i) mode_symbol(s,x+46,881,MODE_VS);
        else for (int j=0;j<3;j++) box(s,x+29+j*13,883-j*9,9,12+j*9,active ? ink : sky);
        text(s,x+105+extra/3,891,32,fore,shortcuts[i]);
        chevron(s,x+371+2*extra/3,865,30,8,active ? ink : sky);
        s=original;
    }
}

static void code_picker(Surface s,const OnlineView *v)
{
    int add=v->phase==NET_FRIENDS;
    static const char *const keys[]={"1","2","3","4","5","6","7","8","9","Clear","0","Next"};
    int len=0;
    while (len<ROOM_DIGITS && v->code[len]) ++len;
    text(s,72,251,46,white,add ? "Add a friend" : "Join a private room");
    panel(s,74,302,664,525,0xff175eb9);
    panel(s,79,307,654,515,navy);
    centered(s,406,410,30,ice,add ? "Enter an 8-digit friend code" : "Enter the host's 8-digit code");
    for (int i=0;i<ROOM_DIGITS;i++) {
        int x=105+73*i+(i>=4 ? 20 : 0);
        int here=i==len;
        box(s,x,463,65,105,here ? gold : 0xff3266a4);
        box(s,x+3,466,59,99,ink);
        if (i<len) {
            char digit[2]={v->code[i],0};
            centered(s,x+32,536,51,white,digit);
        } else box(s,x+19,539,27,4,here ? gold : ice);
    }
    centered(s,406,662,29,white,add ? "They'll see your racer name." : "The host chooses the mode.");
    centered(s,406,716,26,ice,add ? "They can accept under Requests." : "Check your team before joining.");
    for (int i=0;i<12;i++) {
        int x=803+(i%3)*193,y=302+(i/3)*135,focus=(int)v->cursor==i;
        int disabled=i==11 ? len<ROOM_DIGITS : i==9 ? !len : len==ROOM_DIGITS;
        box(s,x,y+5,178,119,0xff020d2e);
        box(s,x,y,178,119,focus ? white : 0xff217ddb);
        box(s,x+4,y+4,170,111,focus ? gold : disabled ? navy : 0xff104696);
        centered(s,x+89,y+(i==9 || i==11 ? 72 : 78),i==9 || i==11 ? 34 : 50,
                 focus ? ink : disabled ? 0xff86a3cc : white,add && i==11 ? "Send" : keys[i]);
    }
    centered(s,W/2,889,26,ice,add ? "Choose Send to request a friendship." : len==ROOM_DIGITS ? "Select Next to continue." :
             "Ask the host for the code shown above the vote.");
}

static void friends_screen(Surface s,const OnlineView *v)
{
    const Friends *f=&v->friends;
    if (f->keypad) { code_picker(s,v); return; }
    static const char *const labels[]={"Friends","Requests","Sent","Recent","Blocked"};
    static const char *const actions[]={"","Add friend","Accept","Decline","Remove friend","Block player",
                                         "Unblock","Cancel request","Join room"};
    static const char *const notices[]={"","Request sent.","Friend added.","Request declined.","Friend removed.",
                                      "Player blocked.","Player unblocked.","Request canceled."};
    static const char *const empty[]={"No friends yet","No pending requests","No requests sent","No recent opponents","No blocked players"};
    char line[90];
    text(s,72,256,42,white,"Players");
    if (f->code) {
        text(s,813,252,24,ice,"Your friend code");
        snprintf(line,sizeof line,"%04u %04u",f->code/10000,f->code%10000);
        panel(s,1074,191,282,87,gold);
        centered(s,1213,249,41,ink,line);
    }
    text(s,78,335,24,ice,PAD_HINT(s,"L1   /   R1"));
    for (unsigned i=0;i<FRIEND_TABS;i++) {
        int y=368+i*87,active=f->tab==i;
        panel(s,78,y,328,70,active ? gold : navy);
        text(s,108,y+46,30,active ? ink : white,labels[i]);
        if (i==INBOX && f->inbox) {
            snprintf(line,sizeof line,"%u",f->inbox);
            centered(s,358,y+45,fit(line,27,68),active ? ink : gold,line);
        }
    }
    if (!f->ready || !f->count) {
        centered(s,915,510,37,white,v->error[0] ? "Friends unavailable" :
                 !f->ready ? "Checking players..." : empty[f->tab%FRIEND_TABS]);
        if (f->ready && f->tab==FRIENDS)
            centered(s,915,577,27,ice,PAD_HINT(s,"Press Triangle to enter a friend's code."));
    } else if (f->dialog && v->cursor<f->count && v->cursor<8) {
        const Contact *c=&f->rows[v->cursor];
        unsigned choices[3],n=contact_actions(c,choices);
        box(s,469,323,880,505,navy);
        snprintf(line,sizeof line,"%.16s",c->name);
        centered(s,909,404,fit(line,43,770),white,line);
        for (unsigned j=0;j<n;j++) {
            if (f->dialog==2 && f->action!=j) continue;
            int y=f->dialog==2 ? 533 : 459+106*j,active=f->action==j;
            panel(s,594,y,633,82,active ? gold : ink);
            snprintf(line,sizeof line,"%s%s",actions[choices[j]],f->dialog==2 ? "?" : "");
            centered(s,909,y+53,32,active ? ink : white,line);
        }
    } else {
        for (unsigned i=0;i<f->count && i<8;i++) {
            const Contact *c=&f->rows[i];
            int y=306+i*64,active=i==v->cursor;
            panel(s,471,y,878,57,active ? gold : navy);
            dot(s,510,y+29,9,c->phase ? 0xff3ee9a5 : 0xff778cab);
            snprintf(line,sizeof line,"%.16s",c->name);
            text(s,546,y+39,fit(line,29,369),active ? ink : white,line);
            const char *activity=c->relation==BLOCKED ? "Blocked" : c->relation==SENT ? "Request sent" :
                c->relation==INBOX ? "Wants to be friends" : c->relation==MET ? "Recent player" :
                c->room[0] ? "Hosting   /   Join room" : c->mode==MODE_TRIAL ? "Time Trial" :
                c->phase==NET_RACE ? mode_name(c->mode) : c->phase==NET_VOTE ? "In lobby" :
                c->phase==NET_RESULTS ? "Results" : c->phase==NET_LOAD ? "Loading" :
                c->phase ? "Online" : "Offline";
            text(s,965,y+38,fit(activity,25,353),active ? ink : c->room[0] ? gold : ice,activity);
        }
        snprintf(line,sizeof line,"Page %u of %u",f->page+1,(f->total+7)/8);
        centered(s,911,849,22,ice,line);
    }
    const char *tip=v->error[0] ? v->error : f->dialog ? PAD_HINT(s,"Choose a player action or press Circle to cancel.") :
        f->pending ? "Checking friends..." : !f->ok ? "Action unavailable. Check the friend code and try again." :
        f->notice && f->notice<8 ? notices[f->notice] :
        "Friends can see your activity and join private rooms you host.";
    centered(s,720,894,25,ice,tip);
}

static void clock_text(char out[24],unsigned ms)
{
    if (!ms) strcpy(out,"--:--.---");
    else snprintf(out,24,"%u:%02u.%03u",ms/60000,ms/1000%60,ms%1000);
}

static void trial_courses(Surface s,const OnlineView *v)
{
    text(s,70,250,43,white,"Choose a course");
    for (unsigned i=0;i<16;i++) {
        int x=70+213*(i%4),y=279+146*(i/4),focus=v->cursor==i;
        box(s,x,y,201,135,focus ? white : 0xff28528c);
        box(s,x+4,y+4,193,127,focus ? gold : navy);
        course(s,x+100,y+54,i+1,2,MODE_VS);
        centered(s,x+100,y+125,fit(courses[i],22,188),focus ? ink : white,courses[i]);
    }
    unsigned id=v->cursor%16;
    box(s,946,279,426,573,navy);
    course(s,1159,430,id+1,0,MODE_VS);
    centered(s,1159,602,fit(courses[id],39,398),gold,courses[id]);
    centered(s,1159,665,26,white,id==2 ? "7 laps" : id==12 ? "2 laps" : "3 laps");
    centered(s,1159,754,28,ice,"Solo or ghost race");
    centered(s,720,892,25,ice,"Set a personal best or challenge a ghost from the course rankings.");
}

static void trial_board(Surface s,const OnlineView *v)
{
    const TrialView *t=&v->trial;
    char line[80],total[24],lap[24];
    text(s,70,248,44,white,course_name(t->course,MODE_VS));
    panel(s,905,196,449,72,gold);
    centered(s,1129,243,30,ink,t->by_lap ? "FASTEST LAP" : "COURSE TIME");
    box(s,68,300,417,544,navy);
    course(s,276,440,t->course,0,MODE_VS);
    centered(s,276,601,28,ice,"PERSONAL BEST");
    clock_text(total,t->best); clock_text(lap,t->lap);
    centered(s,276,660,44,gold,total);
    snprintf(line,sizeof line,"Best lap   %s",lap);
    centered(s,276,722,27,white,line);
    if (t->rank) snprintf(line,sizeof line,"Your rank   #%u",t->rank);
    else strcpy(line,"Unranked");
    centered(s,276,792,28,ice,line);
    if (!t->ready || !t->count) {
        centered(s,930,539,35,white,v->error[0] ? "Records unavailable" :
                 t->ready ? "No times posted yet" : "Loading records...");
        centered(s,930,605,27,ice,v->error[0] ? PAD_HINT(s,"Press L1 to try again.") :
                 t->ready ? PAD_HINT(s,"Press Triangle to set the first time.") : "");
    } else {
        text(s,550,319,23,ice,"Rank");
        text(s,674,319,23,ice,"Racer");
        centered(s,1074,319,24,t->by_lap ? ice : gold,"Total");
        centered(s,1264,319,24,t->by_lap ? gold : ice,"Best lap");
        for (unsigned i=0;i<t->count && i<8;i++) {
            int y=338+59*i,focus=v->cursor==i;
            uint32_t fg=focus ? ink : white;
            box(s,532,y,834,53,focus ? gold : t->rows[i].id==t->personal ? 0xff1557ae : navy);
            snprintf(line,sizeof line,"#%u",t->rows[i].rank);
            centered(s,592,y+36,fit(line,26,108),fg,line);
            snprintf(line,sizeof line,"%.16s%s",t->rows[i].name,t->rows[i].id==t->personal ? "  (You)" : "");
            text(s,670,y+36,fit(line,26,302),fg,line);
            clock_text(total,t->rows[i].total); clock_text(lap,t->rows[i].lap);
            centered(s,1074,y+36,25,fg,total); centered(s,1264,y+36,25,fg,lap);
        }
        snprintf(line,sizeof line,"Page %u of %u   /   Ghosts replay the fastest complete run",t->page+1,(t->total+7)/8);
        centered(s,948,845,23,ice,line);
    }
    centered(s,720,894,24,ice,PAD_HINT(s,"L1   Refresh       /       R1   Total or best lap       /       Left and Right   Change page"));
}

static void trial_panel(Surface s,const OnlineView *v)
{
    const TrialView *t=&v->trial;
    int results=v->phase==NET_RESULTS,select=v->phase==NET_SELECT;
    char line[100],value[24];
    text(s,70,252,44,white,course_name(t->course,MODE_VS));
    panel(s,80,314,565,504,0xff217ddb);
    panel(s,85,319,555,494,navy);
    course(s,368,473,t->course,0,MODE_VS);
    if (results) {
        centered(s,349,648,27,ice,t->record ? "NEW PERSONAL BEST" : t->fastest ? "NEW BEST LAP" : "FINISH TIME");
        clock_text(value,t->elapsed);
        centered(s,334,742,68,gold,value);
        text(s,748,254,40,white,"Lap times");
        unsigned best=0;
        for (unsigned i=1;i<t->laps && i<7;i++) if (t->lap_times[i]<t->lap_times[best]) best=i;
        for (unsigned i=0;i<t->laps && i<7;i++) {
            int y=323+69*i;
            box(s,744,y,593,60,navy);
            snprintf(line,sizeof line,"Lap %u",i+1);
            text(s,775,y+40,28,white,line);
            if (i==best) text(s,914,y+39,23,gold,"FASTEST");
            clock_text(value,t->lap_times[i]);
            centered(s,1193,y+40,30,i==best ? gold : white,value);
        }
        centered(s,720,889,26,ice,"Run verified. Your fastest full run is available as a ghost.");
        return;
    }
    centered(s,347,649,27,ice,t->target ? "GHOST CHALLENGE" : "SOLO TIME TRIAL");
    snprintf(line,sizeof line,"%.16s",t->target ? (t->ghost[0] ? t->ghost : "Loading ghost...") : v->players[0].name);
    centered(s,330,736,fit(line,46,458),gold,line);
    if (select) {
        team_summary(s,v->players[0].team,3);
        centered(s,720,890,24,ice,"Verified bests share your racer name, time and ghost. Suspicious runs go to race review.");
    } else {
        centered(s,1012,491,38,white,v->phase==NET_LOAD ? "Preparing time trial" :
                 t->ghost_frames ? "Downloading ghost" : "Checking game data");
        if (t->ghost_frames) {
            unsigned percent=(unsigned)((uint64_t)t->downloaded*100/t->ghost_frames);
            if (percent>100) percent=100;
            box(s,812,565,400,12,navy); box(s,812,565,4*percent,12,gold);
            clock_text(value,t->ghost_time);
            centered(s,1012,649,37,gold,value);
        }
        centered(s,720,890,26,ice,"Hold the touchpad during the run to leave.");
    }
}

static void quick_match(Surface s,const OnlineView *v)
{
    int battle=battle_mode(v->mode);
    text(s,74,262,43,white,v->room==ROOM_CREATE ? "Create a private room" :
         v->room==ROOM_JOIN ? "Join a private room" : "Quick Match");
    panel(s,76,318,693,220,white);
    panel(s,80,322,685,212,gold);
    int wide_title=battle || v->room;
    for (int i=0;i<(wide_title ? 2 : 3);++i) {
        chevron(s,(wide_title ? 118 : 136)+i*28,373,68,16,ink);
        chevron(s,(wide_title ? 640 : 595)+i*28,373,68,16,ink);
    }
    char code[16];
    snprintf(code,sizeof code,"%.4s %.4s",v->code,v->code+4);
    const char *title=v->room==ROOM_JOIN ? code : v->create_gp ? "Grand Prix" : battle ? mode_name(v->mode) :
                      v->room ? "VS Race" : "100cc";
    centered(s,422,battle || v->room ? 421 : 438,fit(title,86,376),ink,title);
    centered(s,422,500,31,ink,v->room==ROOM_JOIN ? "Room code" :
             battle ? "2 to 4 players" : "2 to 8 racers");
    panel(s,76,560,693,270,0xff175eb9);
    panel(s,81,565,683,260,navy);
    if (v->room) {
        int host=v->room==ROOM_CREATE;
        centered(s,422,639,35,white,host ? "Invite your friends" : "Play with friends");
        centered(s,422,705,27,ice,host ? "Share the code shown in your room." : "The room sets the mode automatically.");
        centered(s,422,759,27,ice,v->create_gp ? PAD_HINT(s,"Press L1 in the room to pick a cup.") :
                 host ? PAD_HINT(s,"Press L1 in the room to change rules.") : "The host starts each match.");
    } else {
        centered(s,422,620,35,white,battle ? "4 random picks from 6 arenas" : "4 random picks from 16 courses");
        for (int i=0;i<(battle ? ARENA_COUNT : COURSE_COUNT);++i)
            course(s,battle ? 172+100*i : 159+75*(i%8),battle ? 700 : 670+58*(i/8),i+1,1,v->mode);
        centered(s,422,798,25,ice,"Vote as soon as you join. Most votes win!");
    }
    team_summary(s,v->players[0].team,3);
}

static void record_ratio(const Career *record,char *dst,size_t cap)
{
    uint64_t wins=0,played=0;
    for (int m=0;m<4;m++) {
        wins+=record->wins[m];
        played+=record->played[m];
    }
    if (!played || wins>played) snprintf(dst,cap,"--");
    else if (wins==played) snprintf(dst,cap,"%llu:0",(unsigned long long)wins);
    else {
        uint64_t ratio=(wins*100+(played-wins)/2)/(played-wins);
        snprintf(dst,cap,"%llu.%02u",(unsigned long long)(ratio/100),(unsigned)(ratio%100));
    }
}

static void roster(Surface s,const OnlineView *v,unsigned size)
{
    int local=v->phase==NET_CONNECT;
    char buf[48];
    text(s,852,262,41,white,v->phase==NET_RESULTS ? "Online records" :
         v->phase==NET_VOTE ? "Players" :
         battle_mode(v->mode) ? "Players" : "Starting grid");
    snprintf(buf,sizeof buf,"%u / %u",local ? 1 : v->count,size);
    centered(s,1300,261,34,ice,buf);
    int compact=size>4, gap=compact ? 7 : 20;
    int label=compact ? 923 : 965, detail=compact ? 19 : 22;
    for (unsigned i=0;i<size;++i) {
        int y=318+(512+gap)*i/size;
        int h=318+(512+gap)*(i+1)/size-y-gap;
        int baseline=y+(compact ? h/2-4 : 40+(h-113)/3);
        int lower=y+(compact ? h/2+18 : 76+(h-113)*2/3);
        const Racer *player=v->players+i;
        int present=local ? i==0 : i<v->count;
        int cpu=(v->cpu_mask & (1u<<i))!=0;
        int me=present && !cpu && i==(local ? 0 : v->seat);
        int focus=v->phase==NET_VOTE && v->focus==i+1 && present;
        if (focus) chevron(s,814,y+h/2-18,36,10,gold);
        panel(s,852,y,520,h,focus ? gold : me ? sky : 0xff1b5193);
        panel(s,855,y+3,514,h-6,focus ? 0xff21467b : me ? 0xff0f438f : navy);
        int badge=compact ? 890 : 909;
        dot(s,badge,y+h/2,compact ? 24 : 35,ink);
        dot(s,badge,y+h/2,compact ? 21 : 31,present ? seats[i] : 0xff28528c);
        snprintf(buf,sizeof buf,"P%u",i+1);
        if (me) {
            centered(s,badge,y+h/2-1,compact ? 16 : 22,white,buf);
            centered(s,badge,y+h/2+(compact ? 13 : 18),compact ? 13 : 17,white,"YOU");
        } else centered(s,badge,y+h/2+(compact ? 7 : 9),compact ? 20 : 26,present ? white : ice,buf);
        if (!present) {
            int cpu_slot=v->phase==NET_VOTE && v->room && i<v->count+v->series.rules.cpus;
            text(s,label,y+h/2+9,compact ? 24 : 27,ice,cpu_slot ? "CPU if open" : "Waiting...");
            continue;
        }
        char name[RACER_NAME_MAX+1];
        snprintf(name,sizeof name,"%.*s",RACER_NAME_MAX,player->name);
        if (!name[0]) strcpy(name,cpu ? "CPU" : "Racer");
        // On taller rows the icons can sit beside the course, leaving
        // the full first line for a sixteen-character display name.
        int results=v->phase==NET_RESULTS && !cpu;
        int lobby=v->phase==NET_VOTE && v->room && v->lobby.member[i];
        int name_width=(results ? 1137 : compact || lobby ? 1151 : 1256)-label;
        int font=fit(name,compact ? 24 : size==2 ? 35 : 29,name_width);
        text(s,label,baseline,font,white,name);
        if (results) {
            char ratio[24];
            record_ratio(&v->careers[i],ratio,sizeof ratio);
            snprintf(buf,sizeof buf,"W/L %s",ratio);
            int x=label+ui_label_width(font,name)+14;
            int w=1264-x;
            if (w>115) w=115;
            panel(s,x,baseline-21,w,26,0xff154987);
            centered(s,x+w/2,baseline-1,fit(buf,20,w-8),white,buf);
        }
        if (valid_team(player->team)) {
            int iy=compact ? (results || lobby ? lower-6 : y+h/2) : lower-5;
            int dim=compact && (results || lobby) ? 22 : 32;
            icon(s,1174,iy,dim,player->team.front,0,0);
            icon(s,1209,iy,dim,player->team.rear,0,0);
            icon(s,1244,iy,dim,player->team.kart,1,0);
        }
        if (cpu) {
            panel(s,1271,y+h/2-16,81,32,ice);
            centered(s,1312,y+h/2+7,21,ink,"CPU");
            const char *note=v->phase==NET_RESULTS && i==v->winner ? "Winner" : "Computer driver";
            if (v->phase==NET_RESULTS && v->series.rules.rounds>1) {
                snprintf(buf,sizeof buf,"%s%u round win%s",i==v->winner ? "Won / " : "",
                         v->series.wins[i],v->series.wins[i]==1 ? "" : "s");
                note=buf;
            }
            text(s,label,lower,fit(note,detail,215),v->phase==NET_RESULTS && i==v->winner ? gold : ice,note);
            continue;
        }
        if (!player->level) {
            text(s,label,lower,detail,ice,"Join to see your level");
            continue;
        }
        snprintf(buf,sizeof buf,"Lv. %u",player->level);
        centered(s,1312,baseline,fit(buf,compact ? 22 : 24,86),gold,buf);
        if (v->phase==NET_VOTE || v->phase==NET_LOAD) {
            char points[32];
            snprintf(points,sizeof points,"%u pts",v->series.points[i]);
            const char *choice=v->series.rules.cup ? points : player->vote && player->vote<=4 ?
                course_name(v->choices[player->vote-1],v->mode) :
                v->phase==NET_LOAD ? "No vote" : "Deciding...";
            if (lobby) {
                int ready=(v->lobby.ready&(1u<<i))!=0;
                centered(s,1205,baseline,20,!i ? gold : ready ? 0xff65ffd4 : ice,
                         !i ? "HOST" : ready ? "READY" : "WAIT");
                if (v->lobby.ping[i]) snprintf(buf,sizeof buf,"%u ms",v->lobby.ping[i]);
                else strcpy(buf,"-- ms");
                centered(s,1115,lower,fit(buf,18,75),v->lobby.ping[i]>=150 ? gold : ice,buf);
            }
            text(s,label,lower,fit(choice,detail,(lobby ? 1071 : 1151)-label),ice,choice);
        }
        else if (v->phase==NET_RESULTS && v->series.rules.rounds>1) {
            snprintf(buf,sizeof buf,"%s%u round win%s",i==v->winner ? "Won / " : "",
                     v->series.wins[i],v->series.wins[i]==1 ? "" : "s");
            text(s,label,lower,fit(buf,detail,215),i==v->winner ? gold : ice,buf);
        } else if (v->phase==NET_RESULTS && v->winner==i)
            text(s,label,lower,detail,gold,"Winner");
        snprintf(buf,sizeof buf,"%u XP",player->xp);
        centered(s,1312,lower,fit(buf,detail,86),ice,buf);
        if (!compact) {
            box(s,965,lower+14,375,7,ink);
            unsigned progress=player->level>=100 ? 100 : player->xp%100;
            box(s,965,lower+14,375*progress/100,7,gold);
        }
    }
}

static void emblem(Surface s,int x,int y,unsigned badge,uint32_t color)
{
    dot(s,x,y,32,color);
    dot(s,x,y,28,ink);
    if (!badge || badge>AWARDS) return;
    // Each collectible uses a distinct five-column silhouette.
    static const unsigned char patterns[][5]={
        {31,21,31,16,16},{4,31,14,10,17},{6,12,31,6,12},{21,31,31,14,14},
        {31,21,14,4,14},{4,13,31,27,14},{31,31,27,14,4},{14,31,27,14,4},
        {14,21,31,21,14},{31,15,22,12,8}
    };
    for (int j=0;j<5;j++) for (int i=0;i<5;i++)
        if (patterns[badge-1][j]&(16>>i)) box(s,x-17+7*i,y-17+7*j,7,7,color);
}

static void player_card(Surface s,const OnlineView *v,unsigned seat)
{
    const Racer *p=&v->players[seat];
    const Career *c=&v->careers[seat];
    unsigned played=0,wins=0;
    char name[RACER_NAME_MAX+1],value[3][32],summary[48];
    for (int i=0;i<4;i++) {
        played+=c->played[i];
        wins+=c->wins[i];
    }
    snprintf(name,sizeof name,"%.*s",RACER_NAME_MAX,p->name);
    box(s,65,312,715,526,0xff217ddb);
    box(s,69,316,707,518,navy);
    box(s,69,316,707,94,0xff104696);
    dot(s,119,363,31,seats[seat]);
    if (v->phase==NET_MY_STATS) strcpy(summary,"You");
    else snprintf(summary,sizeof summary,"P%u",seat+1);
    const Style *a=&c->style;
    uint32_t tint=plate_color(a->color);
    if (a->badge) emblem(s,119,363,a->badge,tint);
    else centered(s,119,372,24,white,summary);
    text(s,167,360,fit(name,36,390),a->color ? tint : white,name);
    char rank[24]="";
    if (a->prestige) snprintf(rank,sizeof rank,"P%u  ",a->prestige);
    snprintf(summary,sizeof summary,"%sLv. %u   %u XP   /   %s",rank,p->level,p->xp,titles[a->title%(AWARDS+1)]);
    text(s,167,391,fit(summary,21,395),ice,summary);
    if (v->phase==NET_MY_STATS) {
        unsigned progress=p->level>=100 ? 100 : p->xp%100;
        if (p->level>=100) strcpy(summary,"Max level");
        else snprintf(summary,sizeof summary,"%u XP to Lv. %u",100-progress,p->level+1);
        centered(s,661,357,21,white,summary);
        box(s,574,374,174,9,ink);
        box(s,574,374,174*progress/100,9,gold);
    } else if (valid_team(p->team)) {
        icon(s,603,362,52,p->team.front,0,0);
        icon(s,661,362,52,p->team.rear,0,0);
        icon(s,721,362,52,p->team.kart,1,0);
    }
    record_ratio(c,value[0],sizeof value[0]);
    unsigned rate=played ? (unsigned)(((uint64_t)wins*1000+played/2)/played) : 0;
    if (played) snprintf(value[1],sizeof value[1],"%u.%u%%",rate/10,rate%10);
    else strcpy(value[1],"--");
    snprintf(value[2],sizeof value[2],"%u.%02u",c->miles100/100,c->miles100%100);
    static const char *const titles[]={"W/L ratio","Win rate","Miles driven"};
    for (int j=0;j<3;j++) {
        int x=89+j*226;
        box(s,x,429,214,103,ink);
        centered(s,x+107,462,22,ice,titles[j]);
        centered(s,x+107,511,fit(value[j],39,191),j ? white : gold,value[j]);
    }
    text(s,95,581,24,ice,"Mode");
    centered(s,344,581,23,ice,"Wins");
    centered(s,437,581,23,ice,"Losses");
    box(s,91,593,390,2,0xff215198);
    box(s,498,553,2,253,0xff215198);
    static const char *const labels[]={"Matches","Win streak","Best streak","Play time"};
    unsigned fields[]={played,c->streak,c->best,0};
    for (int j=0;j<4;j++) {
        int y=627+j*49;
        unsigned mode=online_mode_at(j);
        mode_symbol(s,116,y-8,mode);
        text(s,146,y,fit(mode_name(mode),22,153),white,mode_name(mode));
        snprintf(summary,sizeof summary,"%u",c->wins[j]);
        centered(s,344,y,fit(summary,23,76),white,summary);
        snprintf(summary,sizeof summary,"%u",c->played[j]-c->wins[j]);
        centered(s,437,y,fit(summary,23,76),white,summary);
        text(s,518,y,21,ice,labels[j]);
        if (j==3) snprintf(summary,sizeof summary,"%uh %um",c->seconds/3600,(c->seconds/60)%60);
        else snprintf(summary,sizeof summary,"%u",fields[j]);
        int size=fit(summary,22,112);
        text(s,753-ui_label_width(size,summary),y,size,gold,summary);
    }
}

static void rankings(Surface s,const OnlineView *v)
{
    const Leaderboard *b=&v->board;
    static const char *const metrics[BOARD_METRICS]={
        "XP earned","Total wins","Grand Prix titles","VS Race wins",
        "Balloon Battle wins","Shine Thief wins","Bob-omb Blast wins"
    };
    const uint32_t medals[]={gold,0xffc8e1ff,0xfff9995b};
    char line[80];
    text(s,70,249,44,white,"World rankings");
    panel(s,995,195,353,72,gold);
    centered(s,1170,242,30,ink,b->weekly ? "THIS WEEK" : "ALL TIME");
    for (unsigned i=0;i<BOARD_METRICS;i++) {
        int y=301+65*i,active=i==b->metric;
        panel(s,70,y,421,56,active ? gold : navy);
        text(s,102,y+38,27,active ? ink : white,metrics[i]);
        if (active) chevron(s,451,y+14,28,7,ink);
    }
    box(s,68,774,428,78,0xff104696);
    if (b->ready && b->rank) snprintf(line,sizeof line,"You    #%u    /    %u",b->rank,b->score);
    else snprintf(line,sizeof line,"%s",b->ready ? "You're unranked" : "Your rank    --");
    centered(s,282,824,fit(line,28,395),gold,line);
    if (!b->ready || !b->count) {
        centered(s,959,574,32,ice,v->error[0] ? "Rankings unavailable" :
                 b->ready ? "No scores yet" : "Loading rankings...");
    } else {
        centered(s,621,327,22,ice,"Rank");
        text(s,726,327,22,ice,"Player");
        centered(s,1249,327,22,ice,b->metric==0 ? "XP" : b->metric==2 ? "Titles" : "Wins");
        for (unsigned i=0;i<b->count && i<BOARD_ROWS;i++) {
            unsigned rank=b->rows[i].rank;
            int y=343+60*i;
            box(s,553,y,803,54,b->rows[i].self ? sky : 0xff1a4c8c);
            box(s,556,y+3,797,48,b->rows[i].self ? 0xff104696 : navy);
            snprintf(line,sizeof line,"#%u",rank);
            centered(s,621,y+36,fit(line,26,115),rank && rank<=3 ? medals[rank-1] : ice,line);
            snprintf(line,sizeof line,"%.16s%s",b->rows[i].name,b->rows[i].self ? "   (You)" : "");
            text(s,726,y+36,fit(line,28,417),white,line);
            snprintf(line,sizeof line,"%u",b->rows[i].score);
            centered(s,1249,y+36,fit(line,28,190),gold,line);
        }
        snprintf(line,sizeof line,"Page %u of %u",b->page+1,(b->total+BOARD_ROWS-1)/BOARD_ROWS);
        centered(s,957,854,23,ice,line);
    }
    centered(s,720,898,24,ice,b->weekly ? "Weekly rankings reset on Monday at 00:00 UTC." :
             "Left and Right change category. Up and Down change page.");
}

static void profile_page(Surface s,const OnlineView *v)
{
    const ProfileView *a=&v->profile;
    const Style *d=&a->draft;
    char buf[96];
    text(s,74,253,44,white,profile_tabs[a->tab%5]);
    if (a->tab==1) {
        const char *labels[]={"Nameplate","Badge","Title","Prestige"};
        const char *values[]={colors[d->color%COLORS],badges[d->badge%(AWARDS+1)],
            titles[d->title%(AWARDS+1)],v->players[0].level==100 ? "Available" : "Level 100"};
        for (unsigned i=0;i<4;i++) {
            int y=325+i*130,active=i==a->row;
            panel(s,75,y,695,110,active ? gold : navy);
            text(s,113,y+68,31,active ? ink : white,labels[i]);
            centered(s,563,y+68,fit(values[i],31,296),active ? ink : sky,values[i]);
            if (active && i!=3) {text(s,362,y+68,30,ink,"<");text(s,722,y+68,30,ink,">");}
        }
        uint32_t tint=plate_color(d->color);
        box(s,855,325,505,500,navy);
        centered(s,1107,391,25,ice,"RACER CARD");
        emblem(s,1107,472,d->badge,tint);
        snprintf(buf,sizeof buf,"%.16s",v->players[0].name);
        centered(s,1107,575,fit(buf,44,458),tint,buf);
        centered(s,1107,634,35,white,titles[d->title%(AWARDS+1)]);
        snprintf(buf,sizeof buf,"Prestige %u    /    Level %u",d->prestige,v->players[0].level);
        centered(s,1107,729,27,ice,buf);
        const char *tip=a->confirm ? PAD_HINT(s,"Cross again resets your level and XP. Keep achievements, career stats and ranking XP.") :
            a->notice==1 ? "Style saved." : a->notice==2 ? "Prestige earned. Your next climb starts at level 1." :
            a->row==3 ? PAD_HINT(s,"At level 100, press Cross to review the prestige reset.") :
            PAD_HINT(s,"Left and Right cycle unlocked choices. Cross saves your style.");
        centered(s,720,886,fit(tip,26,1340),a->confirm ? gold : ice,tip);
    } else if (a->tab==2) {
        for (unsigned i=1;i<=AWARDS;i++) {
            int x=72+663*((i-1)/5),y=301+110*((i-1)%5),earned=(d->earned>>i)&1;
            box(s,x,y,630,99,earned ? 0xff104696 : navy);
            emblem(s,x+56,y+49,i,earned ? gold : 0xff5781aa);
            text(s,x+110,y+40,28,earned ? white : ice,titles[i]);
            text(s,x+110,y+77,24,ice,goals[i]);
            text(s,x+494,y+40,20,earned ? gold : ice,earned ? "Earned" : "Locked");
        }
        centered(s,720,891,26,ice,"Each achievement unlocks a badge and title in Style.");
    } else if (a->tab==3) {
        static const char *const kind[]={"Character","Kart","Course"};
        for (int i=0;i<3;i++) {
            int x=70+i*442;
            box(s,x,315,411,515,navy);
            centered(s,x+206,388,35,white,kind[i]);
            if (!a->uses[i]) { centered(s,x+206,598,28,ice,"No results yet"); continue; }
            unsigned id=a->favorites[i];
            if (i==2) course(s,x+206,547,id,0,MODE_VS);
            else icon(s,x+206,547,168,id,i,0);
            const char *name=i==2 ? course_name(id,MODE_VS) : team_name(id,i);
            centered(s,x+206,714,fit(name,34,376),gold,name);
            snprintf(buf,sizeof buf,"%u %s",a->uses[i],i==2 ? (a->uses[i]==1 ? "race" : "races") :
                     (a->uses[i]==1 ? "match" : "matches"));
            centered(s,x+206,779,26,ice,buf);
        }
        centered(s,720,890,26,ice,"Both drivers count. Favorites update after completed multiplayer matches.");
    } else {
        if (!a->count) centered(s,720,563,32,ice,"Finish a multiplayer match to start your history.");
        for (unsigned i=0;i<a->count && i<8;i++) {
            int y=296+70*i,won=a->history[i].won;
            unsigned mode=a->history[i].mode;
            box(s,70,y,1300,62,navy);
            mode_symbol(s,111,y+31,mode);
            text(s,166,y+41,26,white,a->history[i].cup ? cup_name(a->history[i].cup) : mode_name(mode));
            text(s,496,y+41,26,ice,course_name(a->history[i].track,mode));
            snprintf(buf,sizeof buf,"%u karts",a->history[i].size);
            text(s,881,y+41,24,ice,buf);
            text(s,1059,y+41,26,won ? gold : white,won ? "Win" : "Loss");
            snprintf(buf,sizeof buf,"+%u XP",a->history[i].xp);
            text(s,1211,y+41,25,sky,buf);
        }
        centered(s,720,893,25,ice,"Your last eight completed matches, newest first.");
    }
}

static void my_stats(Surface s,const OnlineView *v)
{
    if (!v->players[0].level) {
        centered(s,W/2,536,42,white,v->error[0] ? "Stats unavailable" : "Loading your stats...");
        if (v->error[0]) centered(s,W/2,610,28,ice,v->error);
        return;
    }
    if (v->profile.tab) { profile_page(s,v); return; }
    text(s,74,253,42,white,"Online record");
    player_card(s,v,0);
    team_summary(s,v->players[0].team,3);
    unsigned played=0;
    for (int i=0;i<4;i++) played+=v->careers[0].played[i];
    centered(s,720,889,26,ice,played ? "Completed online matches only. Mileage is estimated." :
             "Finish your first online race or battle to start your record.");
}

static const char *const engines[]={"50cc","100cc","150cc","Mirror"};
static const char *const items[]={"Standard","No items","Basic","Frantic"};

static void cpu_label(const RoomRules *r,char *out,size_t size)
{
    if (!r->cpus) snprintf(out,size,"Off");
    else if (r->cpus>=(battle_mode(r->mode) ? 3u : 7u)) snprintf(out,size,"Fill grid");
    else snprintf(out,size,"Up to %u",r->cpus);
}

static void room_settings(Surface s,const OnlineView *v)
{
    const RoomRules *r=&v->draft;
    int battle=battle_mode(r->mode);
    char cpu[24],count[16];
    cpu_label(r,cpu,sizeof cpu);
    snprintf(count,sizeof count,"%u",r->rounds);
    const char *labels[]={"Game mode","Engine class","Items","CPU opponents",
                          r->cup ? "Cup" : battle ? "Battles" : "Races"};
    const char *values[]={r->cup ? "Grand Prix" : mode_name(r->mode),battle ? "Arena" : engines[r->engine%4],
                          battle ? "Mode default" : items[r->items%4],cpu,r->cup ? cup_name(r->cup) : count};
    for (unsigned i=0;i<5;i++) {
        int y=315+i*106,focus=!v->seat && v->rule_cursor==i;
        int fixed=battle && (i==1 || i==2);
        box(s,65,y,715,93,focus ? white : fixed ? navy : 0xff217ddb);
        box(s,69,y+4,707,85,focus ? gold : fixed ? ink : navy);
        text(s,94,y+57,29,focus ? ink : fixed ? 0xff86a3cc : ice,labels[i]);
        centered(s,577,y+58,fit(values[i],33,262),focus ? ink : fixed ? 0xff86a3cc : white,values[i]);
        if (focus) {
            centered(s,403,y+57,35,ink,"<");
            centered(s,748,y+57,35,ink,">");
        }
    }
}

static void course_editor(Surface s,const OnlineView *v)
{
    const RoomRules *r=&v->draft;
    unsigned n=r->rounds<=MAX_ROUNDS ? r->rounds : 0;
    char value[36];
    text(s,70,250,44,white,"Build a custom cup");
    text(s,950,250,36,white,"Race order");
    snprintf(value,sizeof value,"%u / 16",n);
    centered(s,1286,249,30,gold,value);
    for (unsigned i=0;i<16;i++) {
        unsigned j=0;
        while (j<n && r->tracks[j]!=i+1) ++j;
        int x=70+213*(i%4),y=279+146*(i/4),focus=v->course_cursor==i;
        box(s,x,y,201,135,focus ? white : j<n ? sky : 0xff28528c);
        box(s,x+4,y+4,193,127,focus ? gold : j<n ? 0xff104696 : navy);
        course(s,x+100,y+54,i+1,2,MODE_VS);
        if (j<n) {
            dot(s,x+30,y+27,20,ink);
            snprintf(value,sizeof value,"%u",j+1);
            centered(s,x+30,y+34,22,gold,value);
        }
        centered(s,x+100,y+125,fit(courses[i],22,188),focus ? ink : white,courses[i]);
    }
    box(s,948,279,416,573,navy);
    if (!n) {
        centered(s,1156,535,28,white,"Select 2 to 16 courses");
        centered(s,1156,582,23,ice,"Choose them in race order.");
    }
    for (unsigned i=0;i<n;i++) {
        int y=313+i*34;
        int here=r->tracks[i]==v->course_cursor+1;
        if (here) box(s,952,y-26,408,32,0xff175eb9);
        snprintf(value,sizeof value,"%02u",i+1);
        text(s,969,y,22,here ? gold : sky,value);
        text(s,1027,y,24,white,course_name(r->tracks[i],MODE_VS));
    }
    centered(s,720,890,25,ice,v->series.round>1 ? "Applying a different cup resets the standings." :
             "Each course can appear once. Select a course again to remove it.");
}

static void cup_slots(Surface s,const OnlineView *v)
{
    const RoomMenu *m=&v->menu;
    char line[80];
    text(s,70,252,42,white,"Saved cups");
    text(s,792,252,37,white,"Race order");
    for (unsigned i=0;i<CUP_SLOTS;i++) {
        const SavedCup *c=&m->saved[i];
        int active=m->slot==i,y=291+i*94;
        panel(s,72,y,620,83,active ? gold : navy);
        snprintf(line,sizeof line,"Cup %u",i+1);
        text(s,104,y+51,30,active ? ink : white,line);
        if (c->count && c->count<=16) {
            course(s,313,y+41,c->tracks[0],1,MODE_VS);
            snprintf(line,sizeof line,"%u races",c->count);
        } else strcpy(line,"Empty");
        text(s,410,y+51,28,active ? ink : ice,line);
    }
    const SavedCup *c=&m->saved[m->slot%CUP_SLOTS];
    box(s,787,291,556,554,navy);
    if (!c->count) centered(s,1064,566,30,ice,"No saved cup here");
    for (unsigned i=0;i<c->count && i<16;i++) {
        snprintf(line,sizeof line,"%02u    %s",i+1,course_name(c->tracks[i],MODE_VS));
        text(s,840,328+33*i,25,white,line);
    }
    centered(s,720,890,26,m->overwrite ? gold : ice,
             m->overwrite ? PAD_HINT(s,"Press Square again to replace this saved cup.") :
             m->notice==1 ? "Cup saved for this PS5 user." : m->notice==2 ? "Could not save this cup." :
             m->notice==3 ? "Select at least two courses before saving." :
             "Load a route into the editor or save your current selection.");
}

static void schedule(Surface s,const OnlineView *v)
{
    const RoomRules *r=&v->series.rules;
    unsigned n=r->rounds;
    if (!n || n>MAX_ROUNDS || !v->series.round || v->series.round>n) return;
    unsigned pos=(v->series.round-1+v->cursor)%n;
    unsigned id=r->tracks[pos];
    char line[40];
    box(s,65,316,715,516,0xff217ddb);
    box(s,69,320,707,508,navy);
    course(s,422,450,id,0,MODE_VS);
    const char *name=course_name(id,MODE_VS);
    centered(s,422,609,fit(name,44,640),white,name);
    snprintf(line,sizeof line,"%s   /   Race %u of %u",pos+1==v->series.round ? "Next up" :
             pos+1<v->series.round ? "Completed" : "Preview",pos+1,n);
    centered(s,422,664,31,gold,line);
    for (unsigned i=0;i<n;i++) {
        int cols=n>8 ? 8 : n;
        int x=422+(2*(int)(i%cols)+1-cols)*39,y=(n>8 ? 697 : 717)+54*(i/8);
        box(s,x-33,y,66,46,i==pos ? gold : i+1==v->series.round ? sky : ink);
        snprintf(line,sizeof line,"%u",i+1);
        centered(s,x,y+32,25,i==pos || i+1==v->series.round ? ink : ice,line);
    }
}

static void choices(Surface s,const OnlineView *v)
{
    int battle=battle_mode(v->mode);
    int card=v->show_stats && v->focus && v->focus<=v->count && v->focus<=CAPACITY;
    text(s,74,262,v->room ? 37 : 43,white,v->menu.control ? "Manage player" : v->editing ? "Room settings" : card ? "Player stats" :
         v->series.rules.cup ? cup_name(v->series.rules.cup) :
         battle ? "Vote for an arena" : "Vote for a course");
    if (v->room) {
        char code[16];
        snprintf(code,sizeof code,"%.4s %.4s",v->code,v->code+4);
        panel(s,477,197,295,94,gold);
        centered(s,625,227,20,ink,"ROOM CODE");
        centered(s,625,274,42,ink,code);
    } else if (v->count>=2) {
        char left[18];
        snprintf(left,sizeof left,"%u s",v->seconds);
        panel(s,620,197,152,94,gold);
        centered(s,696,228,20,ink,battle ? "BATTLE IN" : "RACE IN");
        centered(s,696,273,fit(left,40,126),ink,left);
    }
    if (v->menu.control && v->focus>1 && v->focus<=v->count && v->focus<=8) {
        const char *name=v->players[v->focus-1].name;
        box(s,65,315,715,514,navy);
        char label[60];
        snprintf(label,sizeof label,"%.16s",name);
        centered(s,422,416,fit(label,44,630),white,label);
        if (v->menu.control==2) {
            centered(s,422,555,34,gold,v->menu.action ? "Remove this player?" : "Transfer host rights?");
            centered(s,422,640,24,ice,v->menu.action ? "They cannot rejoin this room." : "You will remain in the room as a guest.");
        } else for (unsigned i=0;i<2;i++) {
            int y=497+i*119;
            panel(s,124,y,595,92,i==v->menu.action ? gold : ink);
            centered(s,422,y+58,33,i==v->menu.action ? ink : white,i ? "Remove from room" : "Make host");
        }
        return;
    }
    if (v->editing) {
        room_settings(s,v);
        return;
    }
    if (card) {
        player_card(s,v,v->focus-1);
        return;
    }
    if (v->series.rules.cup) {
        schedule(s,v);
        return;
    }
    for (unsigned i=0;i<4;++i) {
        int selected=i==v->cursor;
        int x=64+(i%2)*366,y=316+(i/2)*266;
        uint32_t color=selected ? ink : white;
        box(s,x,y+6,348,248,0xff030e33);
        box(s,x,y,348,248,selected ? white : 0xff217ddb);
        box(s,x+4,y+4,340,240,selected ? gold : 0xff104696);
        course(s,x+142,y+105,v->choices[i],0,v->mode);
        const char *name=course_name(v->choices[i],v->mode);
        centered(s,x+174,y+232,fit(name,31,322),color,name);
        unsigned votes=0;
        for (unsigned j=0;j<CAPACITY && j<v->count;++j)
            if (!(v->cpu_mask&(1u<<j))) votes+=v->players[j].vote==i+1;
        char value[24];
        snprintf(value,sizeof value,"%u",votes);
        centered(s,x+308,y+93,45,color,value);
        centered(s,x+308,y+122,18,color,votes==1 ? "VOTE" : "VOTES");
        if (v->seat<CAPACITY && v->seat<v->count && v->players[v->seat].vote==i+1) {
            panel(s,x+280,y+150,55,28,selected ? ink : sky);
            centered(s,x+307,y+170,17,selected ? gold : ink,"YOU");
        }
    }
}

static int ahead(const RoomSeries *a,unsigned x,unsigned y)
{
    if (a->points[x]!=a->points[y]) return a->points[x]>a->points[y];
    if (a->wins[x]!=a->wins[y]) return a->wins[x]>a->wins[y];
    return a->places[x]<a->places[y];
}

static void championship(Surface s,const OnlineView *v)
{
    const RoomSeries *a=&v->series;
    const RoomRules *r=&a->rules;
    if (v->count<2 || v->count>8 || !a->round || a->round>r->rounds || r->rounds>16) return;
    int final=a->round==r->rounds;
    unsigned order[8];
    for (unsigned i=0;i<v->count;i++) {
        unsigned j=i;
        while (j && ahead(a,i,order[j-1])) { order[j]=order[j-1]; j--; }
        order[j]=i;
    }
    static const unsigned award[]={0,10,8,6,4,3,2,1,0};
    static const uint32_t medals[]={0xffffd441,0xffc8e1ff,0xfff9995b};
    char line[96];
    text(s,66,251,43,white,cup_name(r->cup));
    panel(s,65,289,548,535,0xff217ddb);
    panel(s,70,294,538,525,navy);
    if (final) {
        centered(s,348,359,28,ice,"CUP CHAMPION");
        snprintf(line,sizeof line,"%.16s",v->players[order[0]].name);
        centered(s,348,425,fit(line,49,473),gold,line);
        for (unsigned i=0;i<3 && i<v->count;i++) {
            int x=i==0 ? 339 : i==1 ? 174 : 504,y=575+i*52;
            RaceTeam t=v->players[order[i]].team;
            icon(s,x-32,y-57,71,t.front,0,0);
            icon(s,x+32,y-57,71,t.rear,0,0);
            box(s,x-77,y,154,777-y,medals[i]);
            snprintf(line,sizeof line,"%u",i+1);
            centered(s,x,y+51,45,ink,line);
            snprintf(line,sizeof line,"%u pts",a->points[order[i]]);
            centered(s,x,y+85,24,ink,line);
        }
    } else {
        snprintf(line,sizeof line,"Race %u of %u",a->round,r->rounds);
        centered(s,350,357,29,ice,line);
        course(s,343,486,v->track,0,MODE_VS);
        if (v->winner>=v->count) return;
        snprintf(line,sizeof line,"%.16s wins!",v->players[v->winner].name);
        centered(s,338,639,fit(line,36,467),gold,line);
        centered(s,323,706,23,ice,"NEXT COURSE");
        const char *next=course_name(r->tracks[a->round],MODE_VS);
        centered(s,318,764,fit(next,34,462),white,next);
    }
    text(s,690,251,40,white,final ? "Final standings" : "Cup standings");
    centered(s,1185,250,23,ice,"Race");
    centered(s,1312,250,23,ice,"Total");
    for (unsigned i=0;i<v->count;i++) {
        unsigned k=order[i],place=a->places[k];
        int y=287+69*i;
        int cpu=(v->cpu_mask&(1u<<k))!=0;
        box(s,685,y,680,62,k==v->seat ? sky : 0xff164482);
        box(s,688,y+3,674,56,k==v->seat ? 0xff104696 : navy);
        dot(s,723,y+31,22,i<3 ? medals[i] : ice);
        snprintf(line,sizeof line,"%u",i+1);
        centered(s,723,y+39,24,ink,line);
        snprintf(line,sizeof line,"%.16s",v->players[k].name);
        text(s,762,y+28,fit(line,26,335),white,line);
        if (!cpu) {
            char ratio[32];
            record_ratio(&v->careers[k],ratio,sizeof ratio);
            snprintf(line,sizeof line,"%sLv. %u   /   %u XP   /   W/L %s",k==v->seat ? "YOU   " : "",
                     v->players[k].level,v->players[k].xp,ratio);
        } else strcpy(line,"CPU");
        text(s,762,y+51,fit(line,19,339),ice,line);
        snprintf(line,sizeof line,"#%u  +%u",place,place<=8 ? award[place] : 0);
        centered(s,1185,y+40,25,white,line);
        snprintf(line,sizeof line,"%u",a->points[k]);
        centered(s,1312,y+42,31,gold,line);
    }
    snprintf(line,sizeof line,"%sBack to room %.4s %.4s in %u s",a->practice ? "Practice   /   " : "",
             v->code,v->code+4,v->seconds);
    centered(s,720,889,26,ice,line);
}

static void status(Surface s,const OnlineView *v,unsigned size)
{
    int results=v->phase==NET_RESULTS;
    int loading=v->phase==NET_LOAD;
    int battle=battle_mode(v->mode);
    text(s,74,262,43,white,results ? (battle ? "Battle results" : "Race results") :
         loading ? (battle ? "Arena selected" : "Course selected") :
         "Connecting...");
    panel(s,76,318,693,512,0xff175eb9);
    panel(s,81,323,683,502,navy);
    char value[44];
    if (loading || results) {
        const char *name=course_name(v->track,v->mode);
        course(s,422,469,v->track,0,v->mode);
        centered(s,422,635,fit(name,47,545),white,name);
        if (results) {
            if (v->winner<size && v->winner<v->count) {
                snprintf(value,sizeof value,"%.*s wins!",RACER_NAME_MAX,v->players[v->winner].name);
                if (v->winner==v->seat) strcpy(value,"You win!");
                centered(s,422,726,fit(value,39,562),gold,value);
            }
            if (v->series.rules.rounds>1 && v->count && v->count<=CAPACITY) {
                unsigned best=0,ties=1;
                for (unsigned i=1;i<v->count;i++) {
                    if (v->series.wins[i]>v->series.wins[best]) { best=i; ties=1; }
                    else if (v->series.wins[i]==v->series.wins[best]) ties++;
                }
                if (v->series.round==v->series.rules.rounds) {
                    if (ties>1) strcpy(value,"Set ends in a tie");
                    else snprintf(value,sizeof value,"Set winner   %.*s",RACER_NAME_MAX,v->players[best].name);
                } else snprintf(value,sizeof value,"Round %u of %u",v->series.round,v->series.rules.rounds);
                centered(s,422,788,fit(value,31,610),white,value);
            }
        } else centered(s,422,726,36,gold,battle ? "Preparing the battle..." : "Preparing the race...");
    } else {
        panel(s,134,425,574,120,ink);
        for (int i=0;i<(int)size;++i) {
            int x=420+(2*i+1-(int)size)*33;
            dot(s,x,485,24,0xff345493);
            dot(s,x,485,20,i==0 ? gold : 0xff153262);
        }
        centered(s,422,635,51,white,v->room ? "Private room" : "Quick Match");
        centered(s,422,716,30,ice,v->room==ROOM_CREATE ? "Creating your room" : "Joining the lobby");
    }
}

static void next_round(Surface s,const OnlineView *v)
{
    const int battle=battle_mode(v->mode);
    char line[80];
    const char *track=course_name(v->waiting_track,v->mode);
    text(s,74,262,43,white,battle ? "Waiting for the next battle" : "Waiting for the next race");
    panel(s,76,318,693,512,0xff175eb9);
    panel(s,81,323,683,502,navy);
    course(s,422,469,v->waiting_track,0,v->mode);
    centered(s,422,635,fit(track,47,545),white,track);
    centered(s,422,713,31,ice,battle ? "Current arena" : "Current course");
    text(s,850,405,32,ice,"Your place in line");
    snprintf(line,sizeof line,"#%u",v->queue_position);
    text(s,846,510,86,gold,line);
    box(s,850,555,492,3,sky);
    snprintf(line,sizeof line,"%u %s in this match",v->waiting_players,
             v->waiting_players==1 ? "player" : "players");
    text(s,850,623,32,white,line);
    text(s,850,696,27,ice,"Your spot is reserved.");
    text(s,850,739,27,ice,"You'll join the next vote automatically.");
}

static void message(Surface s,const OnlineView *v)
{
    panel(s,148,331,1144,417,0xff1464ba);
    panel(s,153,336,1134,407,navy);
    centered(s,720,468,45,gold,v->room==ROOM_JOIN ? "Unable to join room" : "Online play unavailable");
    char line[80];
    snprintf(line,sizeof line,"%.79s",v->error);
    char *rest=NULL;
    if (ui_label_width(31,line)>986) {
        rest=strchr(line+strlen(line)/2,' ');
        if (rest) *rest++=0;
    }
    centered(s,720,579,fit(line,31,1000),white,line);
    if (rest) centered(s,720,630,fit(rest,31,1000),white,rest);
}

/* Single-camera battle layouts don't have the split-screen scoreboards.
 * Keep all seats visible below the debug strip and clear of the map. */
static UiRect battle_scores(Surface s,const OnlineView *v)
{
    if (v->count<2 || v->count>4) return (UiRect){0};
    enum { CELL=178, TOP=40, HEIGHT=58 };
    int width=CELL*(int)v->count, left=(W-width)/2;
    box(s,left,TOP,width,HEIGHT,ink);
    for (unsigned i=0;i<v->count;i++) {
        int x=left+i*CELL, me=i==v->seat;
        int holding=v->mode==MODE_SHINE && v->holder==(int)i;
        unsigned score=v->scores[i];
        int out=v->mode==MODE_BALLOON && !score;
        uint32_t face=holding ? gold : out ? ink : navy;
        box(s,x+2,TOP+2,CELL-4,HEIGHT-4,face);
        box(s,x+2,TOP+HEIGHT-5,CELL-4,4,me ? white : seats[i]);
        dot(s,x+31,TOP+27,21,seats[i]);
        char label[32];
        snprintf(label,sizeof label,"P%u",i+1);
        int small=me || (v->cpu_mask&(1u<<i));
        centered(s,x+31,TOP+(small ? 26 : 34),small ? 17 : 21,white,label);
        if (small) centered(s,x+31,TOP+40,13,white,me ? "YOU" : "CPU");
        mode_symbol(s,x+81,TOP+27,v->mode);
        if (out) strcpy(label,"Out");
        else if (v->mode==MODE_SHINE) snprintf(label,sizeof label,"%us",score);
        else if (v->mode==MODE_BOMB) snprintf(label,sizeof label,"%u/%u",score,v->target);
        else snprintf(label,sizeof label,"%u",score);
        centered(s,x+136,TOP+37,fit(label,29,68),holding ? ink : out ? ice : white,label);
    }
    return (UiRect){LEFT+left,TOP,width,HEIGHT};
}

UiRect online_draw(const OnlineView *v,uint32_t *pixels,int stride)
{
    return online_draw_controls(v,pixels,stride,NULL);
}

UiRect online_draw_controls(const OnlineView *v,uint32_t *pixels,int stride,const Tuning *tuning)
{
    char hint[192];
    Surface s={pixels+LEFT,stride,tuning ? tuning->glyphs : STYLE_PS,tuning ? tuning->pad[0].keys[4] : 11,
               hint,tuning && tuning->wide_menus ? LEFT : 0};
    if (v->phase==NET_RACE && v->trial.course && v->trial.target) {
        const TrialView *t=&v->trial;
        char line[40];
        // Native Time Trial places its clock at the top center, unlike VS.
        const int top=134;
        box(s,500,top,440,57,ink);
        snprintf(line,sizeof line,"%.16s",t->ghost);
        text(s,519,top+38,fit(line,24,229),ice,line);
        if (t->has_delta) {
            unsigned a=t->delta<0 ? 0u-(unsigned)t->delta : (unsigned)t->delta;
            snprintf(line,sizeof line,"%c%u.%03u",t->delta<0 ? '-' : '+',a/1000,a%1000);
        } else strcpy(line,"--.---");
        centered(s,845,top+39,fit(line,31,170),!t->has_delta ? ice : t->delta<=0 ? 0xff65ffd4 : 0xffff9376,line);
        return (UiRect){LEFT+500,top,440,57};
    }
    if (v->phase==NET_RACE && battle_mode(v->mode) && v->scores_ready)
        return battle_scores(s,v);
    if (v->phase==NET_RACE && v->finish_seconds) {
        char label[24];
        snprintf(label,sizeof label,"%u s",v->finish_seconds);
        box(s,522,42,396,62,ink);
        box(s,522,100,396,4,sky);
        text(s,546,82,29,white,"Race ends in");
        box(s,796,42,122,58,v->finish_seconds<=10 ? 0xffff7749 : gold);
        centered(s,857,83,fit(label,34,114),ink,label);
        return (UiRect){LEFT+522,42,396,62};
    }
    if (v->phase==NET_HINT) return menu_shortcuts(s);
    if (v->phase==NET_OFF || v->phase==NET_RACE || v->phase>NET_FRIENDS) return (UiRect){0};
    header(s,v);
    if ((v->phase==NET_ERROR && v->retry) || (v->phase==NET_CONNECT && v->resuming)) {
        centered(s,720,478,50,white,"Reconnecting to your room...");
        centered(s,720,572,30,ice,"If a match is running, you'll rejoin at the next lobby.");
        centered(s,720,639,25,ice,PAD_HINT(s,"Press Circle to stop trying."));
    }
    else if (v->phase==NET_ERROR) message(s,v);
    else if (v->phase==NET_MODE) mode_picker(s,v);
    else if (v->phase==NET_FRIENDS) friends_screen(s,v);
    else if (v->phase==NET_MY_STATS) my_stats(s,v);
    else if (v->phase==NET_BOARD) rankings(s,v);
    else if (v->phase==NET_COURSES) trial_courses(s,v);
    else if (v->phase==NET_TIMES) trial_board(s,v);
    else if (v->trial.course && (v->phase==NET_RESULTS || v->phase==NET_CONNECT ||
             v->phase==NET_LOAD || v->phase==NET_SELECT)) trial_panel(s,v);
    else if (v->phase==NET_CODE) code_picker(s,v);
    else if (v->phase==NET_VOTE && v->editing==2) course_editor(s,v);
    else if (v->phase==NET_VOTE && v->editing==3) cup_slots(s,v);
    else if (v->phase==NET_RESULTS && v->series.rules.cup) championship(s,v);
    else if (v->phase>=NET_DRIVER && v->phase<=NET_KART) picker(s,v);
    else {
        unsigned capacity=battle_mode(v->mode) ? 4 : CAPACITY;
        unsigned size=v->phase==NET_VOTE || v->phase==NET_CONNECT ? capacity : v->size;
        if (size<2 || size>capacity) size=capacity;
        if (v->phase==NET_SELECT) quick_match(s,v);
        else if (v->phase==NET_CONNECT && v->queue_position) next_round(s,v);
        else {
            roster(shifted(s,90),v,size);
            if (v->phase==NET_VOTE) choices(shifted(s,-90),v);
            else status(shifted(s,-90),v,size);
        }
        const char *tip="Finish for 25 XP. Win for 25 more.";
        if (v->phase==NET_CONNECT && v->queue_position) tip=PAD_HINT(s,"Press Circle to leave the queue.");
        if (v->phase==NET_SELECT) tip="Finishes show your racer name on rankings. Game data, race activity and online IDs are checked for review.";
        if (v->phase==NET_LOAD) tip="Hold the touchpad during the match to leave.";
        if (v->phase==NET_VOTE) tip=v->count<2 ? "Waiting for racers. You can vote now." :
            battle_mode(v->mode) ? "The arena with the most votes wins. Ties are broken at random." :
            "The course with the most votes wins. Ties are broken at random.";
        char host[100];
        if (v->phase==NET_VOTE && v->room) {
            if (v->seat) {
                snprintf(host,sizeof host,"%.16s is hosting. Vote now and wait for the host to start.",v->players[0].name);
                tip=host;
            } else tip=v->count<2 ? "You're the host. Share the room code with a friend to start." :
                                    "You're the host. Start when everyone has joined and voted.";
        }
        char rules[140];
        if (v->phase==NET_VOTE && v->room && v->series.revision) {
            const RoomRules *r=&v->series.rules;
            char cpu[24],race[48]="";
            cpu_label(r,cpu,sizeof cpu);
            if (!battle_mode(v->mode))
                snprintf(race,sizeof race,"%s   /   %s   /   ",engines[r->engine%4],items[r->items%4]);
            snprintf(rules,sizeof rules,"%sCPU   %s   /   Round %u of %u   /   %s  Team   /   %s",race,cpu,
                     v->series.round,r->rounds,pad_label(s.style,8),v->seat ? "Guest" :
                     v->count>1 ? (v->count<=8 && v->lobby.ready==(1u<<v->count)-1 ? "All ready" : "Waiting for ready") :
                     r->cpus ? "Practice only" : "Waiting for a friend");
            tip=rules;
            if (v->rule_error) tip="Battle Mode supports up to four players. Check the room and try again.";
            if (v->editing) {
                tip=v->seat ? "Only the host can change these settings." :
                    battle_mode(v->draft.mode) && v->count>4 ? "Battle Mode supports up to four players." :
                    v->series.round>1 ? "Changing the rules restarts the series and clears the standings." :
                    v->draft.cup==CUP_CUSTOM ? PAD_HINT(s,"Press Cross to build your custom cup in race order.") :
                    v->draft.cup && v->rule_cursor==4 ? "Choose a cup or select Custom Cup to pick your own courses." :
                    v->rule_cursor==0 ? "Changing modes resets votes. Select Grand Prix to race for points." :
                    v->rule_cursor==3 ? "Friends take priority. Solo practice with CPUs earns no XP or stats." :
                    v->rule_cursor==4 ? "Vote between rounds. The most wins takes the set." :
                    "Race settings apply to everyone in this room.";
            }
        }
        if (v->phase==NET_VOTE && v->focus)
            tip=v->menu.control ? "Host controls apply to this private room." :
                v->show_stats ? "Completed online matches only. Mileage is estimated. Up and Down switch players." :
                               PAD_HINT(s,"Press Cross to view this player's online record.");
        if (v->phase==NET_RESULTS) tip="Every 100 XP earns a level, up to level 100.";
        char next[96];
        if (v->phase==NET_RESULTS && !v->room) {
            snprintf(next,sizeof next,"Next %s vote in %u s. Stay to play again or press %s to leave.",
                     battle_mode(v->mode) ? "arena" : "course",v->seconds,pad_label(s.style,13));
            tip=next;
        }
        if (v->phase==NET_RESULTS && v->room) {
            snprintf(next,sizeof next,"Back to room %.4s %.4s in %u s to vote for the next %s.",
                     v->code,v->code+4,v->seconds,battle_mode(v->mode) ? "arena" : "course");
            tip=next;
            if (v->series.practice) tip="Practice complete. No XP or stats. Returning to your room...";
        }
        centered(s,W/2,890,fit(tip,26,1340),ice,tip);
    }
    footer(s,v);
    if (v->phase==NET_RESULTS && v->seat<8 && v->careers[v->seat].style.unlocked) {
        unsigned mask=v->careers[v->seat].style.unlocked,id=1,extra=0;
        while (id<AWARDS && !(mask&(1u<<id))) id++;
        for (unsigned i=id+1;i<=AWARDS;i++) if (mask&(1u<<i)) extra++;
        char notice[80];
        snprintf(notice,sizeof notice,"Unlocked    %s    /    %s badge",titles[id],badges[id]);
        if (extra) snprintf(notice+strlen(notice),sizeof notice-strlen(notice),"    +%u more",extra);
        panel(s,77,950,926,70,gold);
        centered(s,540,996,fit(notice,29,870),ink,notice);
    }
    if (v->phase==NET_SELECT || (v->phase==NET_VOTE && v->editing<2) ||
        (v->phase>=NET_DRIVER && v->phase<=NET_CODE)) population(s,v);
    return (UiRect){LEFT-s.margin,0,W+2*s.margin,1080};
}
