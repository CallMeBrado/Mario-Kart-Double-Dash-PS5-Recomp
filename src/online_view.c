/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "online.h"
#include "course_preview.h"
#include <stdio.h>
#include <string.h>

/* Match the width and top band of the player menu. Everything inside the
 * returned rectangle is opaque so the GL path can reuse its UI texture. */
enum { LEFT=240, W=1440, CAPACITY=sizeof(((OnlineView *)0)->players)/sizeof(Racer) };
typedef struct { uint32_t *p; int stride; } Surface;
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

/* Votes refer to slots. Titles and previews take one-based course IDs. */
static const char *course_name(unsigned id)
{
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

static void header(Surface s)
{
    box(s,0,0,W,1080,ink);
    for (int y=40;y<152;++y) {
        box(s,0,y,W,1,0xff0a45ad);
        for (int j=0;j<64;++j) {
            int x=j*22+(y/14%2)*11;
            box(s,x,y,11,1,0xff1f70d4);
        }
    }
    box(s,0,152,W,5,sky);
    box(s,0,157,W,4,0xff1770ec);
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
    panel(s,1080,62,345,70,ink);
    centered(s,1250,110,38,white,"VS RACE");
}

enum { CROSS, CIRCLE, TRIANGLE, DPAD };
static void button(Surface s,int x,int y,int key)
{
    dot(s,x,y,23,0xff6186c8);
    dot(s,x,y,21,ink);
    if (key==DPAD) {
        box(s,x-13,y-4,27,9,white);
        box(s,x-4,y-13,9,27,white);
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

static void footer(Surface s,const OnlineView *v)
{
    unsigned phase=v->phase;
    int select=phase==NET_SELECT,vote=phase==NET_VOTE;
    box(s,0,928,W,3,sky);
    box(s,0,931,W,108,navy);
    if (select) {
        char name[14];
        snprintf(name,sizeof name,"%.12s",v->players[0].name);
        text(s,74,995,27,ice,"Racing as");
        text(s,225,995,fit(name,30,432),gold,name);
    }
    if (vote) {
        button(s,95,985,DPAD);
        text(s,134,995,29,white,"Choose");
    }
    if (select || vote) {
        button(s,725,985,CROSS);
        text(s,765,995,29,white,select ? "Find a race" : "Vote");
    }
    button(s,1115,985,CIRCLE);
    text(s,1155,995,29,white,phase==NET_RESULTS ? "Return to game" :
        select || phase==NET_ERROR ? "Back" : "Cancel");
}

/* The ballot and results use the original 256x184 disc image. Only the
 * pre-race course collection uses reduced thumbnails. */
static void course(Surface s,int x,int y,unsigned id,int small)
{
    const uint32_t *image=id && id<=COURSE_COUNT ? course_preview(id-1) : NULL;
    if (!image) {
        char number[12]="?";
        if (id && id<=COURSE_COUNT) snprintf(number,sizeof number,"%02u",id);
        dot(s,x,y,small ? 23 : 76,ink);
        dot(s,x,y,small ? 20 : 70,0xff175eb9);
        centered(s,x,y+(small ? 7 : 21),small ? 19 : 60,white,number);
        return;
    }
    int w=small ? 64 : 256,h=small ? 46 : 184;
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

static void quick_match(Surface s)
{
    text(s,74,262,43,white,"Quick Match");
    panel(s,76,318,693,220,white);
    panel(s,80,322,685,212,gold);
    for (int i=0;i<3;++i) {
        chevron(s,136+i*28,373,68,16,ink);
        chevron(s,595+i*28,373,68,16,ink);
    }
    centered(s,422,438,86,ink,"100cc");
    centered(s,422,500,31,ink,"2 to 8 racers");
    panel(s,76,560,693,270,0xff175eb9);
    panel(s,81,565,683,260,navy);
    centered(s,422,620,35,white,"4 random picks from 16 courses");
    for (int i=0;i<COURSE_COUNT;++i)
        course(s,159+75*(i%8),670+58*(i/8),i+1,1);
    centered(s,422,798,25,ice,"Vote as soon as you join. Most votes win!");
    text(s,852,262,41,white,"Race rules");
    static const char *const rules[][3]={
        {"60 seconds","The countdown starts when","a second racer joins."},
        {"Full grid","All 8 votes start the race.","Otherwise, wait up to 5 seconds."},
        {"Dropped racers","A CPU takes over if a player","disconnects during the race."},
    };
    for (int i=0;i<3;++i) {
        int y=318+177*i;
        panel(s,852,y,520,158,navy);
        panel(s,852,y,8,158,sky);
        text(s,895,y+49,30,gold,rules[i][0]);
        for (int j=1;j<3;++j)
            text(s,895,y+55+37*j,fit(rules[i][j],25,447),white,rules[i][j]);
    }
}

static void roster(Surface s,const OnlineView *v,unsigned size)
{
    int local=v->phase==NET_CONNECT;
    char buf[48];
    text(s,852,262,41,white,v->phase==NET_RESULTS ? "Racer levels" : "Starting grid");
    snprintf(buf,sizeof buf,"%u / %u",local ? 1 : v->count,size);
    centered(s,1300,261,34,ice,buf);
    int compact=size>4, gap=compact ? 7 : 20;
    int label=compact ? 928 : 965, detail=compact ? 19 : 22;
    for (unsigned i=0;i<size;++i) {
        int y=318+(512+gap)*i/size;
        int h=318+(512+gap)*(i+1)/size-y-gap;
        int baseline=y+(compact ? h/2-4 : 40+(h-113)/3);
        int lower=y+(compact ? h/2+18 : 76+(h-113)*2/3);
        const Racer *player=v->players+i;
        int present=local ? i==0 : i<v->count;
        int cpu=(v->cpu_mask & (1u<<i))!=0;
        int me=present && !cpu && i==(local ? 0 : v->seat);
        panel(s,852,y,520,h,me ? sky : 0xff1b5193);
        panel(s,855,y+3,514,h-6,me ? 0xff0f438f : navy);
        int badge=compact ? 890 : 909;
        dot(s,badge,y+h/2,compact ? 24 : 35,ink);
        dot(s,badge,y+h/2,compact ? 21 : 31,present ? seats[i] : 0xff28528c);
        snprintf(buf,sizeof buf,"P%u",i+1);
        centered(s,badge,y+h/2+(compact ? 7 : 9),compact ? 20 : 26,present ? white : ice,buf);
        if (!present) {
            text(s,label,y+h/2+9,compact ? 24 : 27,ice,"Waiting...");
            continue;
        }
        char name[14];
        snprintf(name,sizeof name,"%.12s",player->name);
        if (!name[0]) strcpy(name,cpu ? "CPU" : "Racer");
        text(s,label,baseline,fit(name,compact ? 24 : size==2 ? 35 : 29,
             (me ? 1151 : 1222)-label),white,name);
        if (cpu) {
            panel(s,1256,y+h/2-16,83,32,ice);
            centered(s,1298,y+h/2+7,21,ink,"CPU");
            text(s,label,lower,detail,v->phase==NET_RESULTS && i==v->winner ? gold : ice,
                 v->phase==NET_RESULTS && i==v->winner ? "Winner" : "Computer driver");
            continue;
        }
        if (me) {
            panel(s,1166,baseline-(compact ? 19 : 27),65,compact ? 22 : 32,sky);
            centered(s,1198,baseline-(compact ? 2 : 4),compact ? 17 : 20,ink,"YOU");
        }
        if (!player->level) {
            text(s,label,lower,detail,ice,"Join to see your level");
            continue;
        }
        snprintf(buf,sizeof buf,"Lv. %u",player->level);
        centered(s,1296,baseline,fit(buf,compact ? 23 : 26,102),gold,buf);
        if (v->phase==NET_VOTE || v->phase==NET_LOAD) {
            const char *choice=player->vote && player->vote<=4 ?
                course_name(v->choices[player->vote-1]) :
                v->phase==NET_LOAD ? "No vote" : "Deciding...";
            text(s,label,lower,fit(choice,detail,1205-label),ice,choice);
        }
        else if (v->phase==NET_RESULTS && v->winner==i)
            text(s,label,lower,detail,gold,"Winner");
        snprintf(buf,sizeof buf,"%u XP",player->xp);
        text(s,1340-ui_label_width(detail,buf),lower,detail,ice,buf);
        if (!compact) {
            box(s,965,lower+14,375,7,ink);
            unsigned progress=player->level>=100 ? 100 : player->xp%100;
            box(s,965,lower+14,375*progress/100,7,gold);
        }
    }
}

static void choices(Surface s,const OnlineView *v)
{
    text(s,74,262,43,white,"Vote for a course");
    if (v->count>=2) {
        char left[18];
        snprintf(left,sizeof left,"%u s",v->seconds);
        panel(s,620,197,152,94,gold);
        centered(s,696,228,20,ink,"RACE IN");
        centered(s,696,273,fit(left,40,126),ink,left);
    }
    for (unsigned i=0;i<4;++i) {
        int selected=i==v->cursor;
        int x=64+(i%2)*366,y=316+(i/2)*266;
        uint32_t color=selected ? ink : white;
        box(s,x,y+6,348,248,0xff030e33);
        box(s,x,y,348,248,selected ? white : 0xff217ddb);
        box(s,x+4,y+4,340,240,selected ? gold : 0xff104696);
        course(s,x+142,y+105,v->choices[i],0);
        const char *name=course_name(v->choices[i]);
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

static void status(Surface s,const OnlineView *v,unsigned size)
{
    int results=v->phase==NET_RESULTS;
    int loading=v->phase==NET_LOAD;
    text(s,74,262,43,white,results ? "Race results" : loading ? "Course selected" :
         "Connecting...");
    panel(s,76,318,693,512,0xff175eb9);
    panel(s,81,323,683,502,navy);
    char value[44];
    if (loading || results) {
        const char *name=course_name(v->track);
        course(s,422,469,v->track,0);
        centered(s,422,635,fit(name,47,545),white,name);
        if (results) {
            if (v->winner<size && v->winner<v->count) {
                snprintf(value,sizeof value,"%.12s wins!",v->players[v->winner].name);
                if (v->winner==v->seat) strcpy(value,"You win!");
                centered(s,422,726,fit(value,39,562),gold,value);
            }
        } else centered(s,422,726,36,gold,"Preparing the race...");
    } else {
        panel(s,134,425,574,120,ink);
        for (int i=0;i<CAPACITY;++i) {
            int x=420+(2*i+1-CAPACITY)*33;
            dot(s,x,485,24,0xff345493);
            dot(s,x,485,20,i==0 ? gold : 0xff153262);
        }
        centered(s,422,635,51,white,"Quick Match");
        centered(s,422,716,30,ice,"Joining the lobby");
    }
}

static void message(Surface s,const OnlineView *v)
{
    panel(s,148,331,1144,417,0xff1464ba);
    panel(s,153,336,1134,407,navy);
    centered(s,720,468,45,gold,"Online play unavailable");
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

UiRect online_draw(const OnlineView *v,uint32_t *pixels,int stride)
{
    Surface s={pixels+LEFT,stride};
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
    if (v->phase==NET_HINT) {
        /* Free space between the menu heading and the P1 ribbon. */
        box(s,1040,172,348,64,ink);
        box(s,1040,233,348,3,sky);
        button(s,1079,203,TRIANGLE);
        text(s,1121,214,31,white,"Online Play");
        chevron(s,1320,188,30,8,gold);
        chevron(s,1339,188,30,8,gold);
        return (UiRect){LEFT+1040,172,348,64};
    }
    if (v->phase==NET_OFF || v->phase==NET_RACE || v->phase>NET_ERROR) return (UiRect){0};
    header(s);
    if (v->phase==NET_ERROR) message(s,v);
    else {
        unsigned size=v->phase==NET_VOTE || v->phase==NET_CONNECT ? CAPACITY : v->size;
        if (size<2 || size>CAPACITY) size=CAPACITY;
        if (v->phase==NET_SELECT) quick_match(s);
        else {
            roster(s,v,size);
            if (v->phase==NET_VOTE) choices(s,v);
            else status(s,v,size);
        }
        const char *tip="Finish for 25 XP. Win for 25 more.";
        if (v->phase==NET_LOAD) tip="Hold the touchpad during the race to leave.";
        if (v->phase==NET_VOTE) tip=v->count<2 ? "Waiting for racers. You can vote now." :
            "The course with the most votes wins. Ties are broken at random.";
        if (v->phase==NET_RESULTS) tip="Every 100 XP earns a level, up to level 100.";
        centered(s,W/2,890,26,ice,tip);
    }
    footer(s,v);
    return (UiRect){LEFT,0,W,1080};
}
