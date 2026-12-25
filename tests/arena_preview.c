/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "course_preview.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <string.h>

/* Build a minimal synthetic disc with a single texture per RARC. */
enum {
    FST=0x440, MAP=FST+128, MENU=MAP+128+32+192*136/2,
    CUP=MENU+128+32+272*160/2, END=CUP+128+32+256*184/2
};
static uint8_t disc[END];

static void put32(unsigned pos,unsigned value) {
    for (int j=3;j>=0;j--,value>>=8) disc[pos+j]=(uint8_t)value;
}

static void fixture(unsigned index,const char *arc,unsigned at,unsigned end,const char *file,
                    unsigned type,unsigned w,unsigned h) {
    unsigned e=FST+12*index,offset=20*(index-1);
    put32(e,offset);
    put32(e+4,at);
    put32(e+8,end-at);
    strcpy((char *)disc+FST+48+offset,arc);
    memcpy(disc+at,"RARC",4);
    put32(at+4,end-at);
    put32(at+8,32);
    put32(at+12,96);
    put32(at+40,1);
    put32(at+44,32);
    put32(at+48,32);
    put32(at+52,64);
    disc[at+68]=0x11;
    put32(at+76,end-at-128);
    strcpy((char *)disc+at+96,file);
    disc[at+128]=(uint8_t)type;
    put32(at+130,(w<<16)|h);
    put32(at+156,32);
}

static void load(const char *path,size_t n) {
    FILE *f=fopen(path,"wbx");
    assert(f && fwrite(disc,1,n,f)==n && !fclose(f));
    course_previews_load(path);
    assert(!remove(path));
}

static void supplied_disc(const char *path) {
    course_previews_load(path);
    for (unsigned i=0;i<16;i++) assert(course_preview(i));
    for (unsigned i=0;i<6;i++) {
        const uint32_t *p=arena_preview(i);
        assert(p);
        for (int j=0;j<256*184;j++) assert((p[j]>>24)==255);
        for (unsigned j=0;j<i;j++) assert(memcmp(p,arena_preview(j),256*184*4));
    }
    for (unsigned i=0;i<3;i++) {
        int w,h;
        const uint32_t *p=battle_icon(i,&w,&h);
        assert(p && w==40 && h==40);
        unsigned visible=0;
        for (int j=0;j<w*h;j++) visible+=(p[j]>>24)!=0;
        assert(visible>100 && visible<1600);
        const uint32_t *s=battle_scene(i,&w,&h);
        assert(s && w==272 && h==160);
        for (unsigned j=0;j<i;j++) {
            assert(memcmp(p,battle_icon(j,NULL,NULL),40*40*4));
            assert(memcmp(s,battle_scene(j,NULL,NULL),272*160*4));
        }
    }
    puts("16 tracks, six arenas and three Battle Mode scenes and icons verified");
}

int main(int argc,char **argv) {
    assert(argc==2 || argc==3);
    if (argc==3) supplied_disc(argv[2]);
    const char *path=argv[1];
    memcpy(disc,"GM4E01",6);
    put32(0x424,FST);
    put32(0x428,MAP-FST);
    put32(FST+8,4);
    fixture(1,"mapselect.arc",MAP,MENU,"battlemapsnap3.bti",14,192,136);
    fixture(2,"menu.arc",MENU,MENU+128+32+40*40*2,"shine00.bti",5,40,40);
    fixture(3,"courseselect.arc",CUP,END,"cop_luigi_circuit.bti",14,256,184);
    put32(MAP+160,0xf80007e0); // red at top left
    put32(MENU-8,0x001fffff); // blue at bottom right
    put32(MENU+160,0xfc003f00); // RGB555 red, A3RGB4 red with 3/7 opacity
    put32(MENU+192,0x83e0801f); // second tile green, blue
    put32(CUP+160,0xffff0000);
    load(path,sizeof disc);
    const uint32_t *p=arena_preview(1);
    assert(p && p[0]==0xffff0000 && p[256*184-1]==0xff0000ff);
    assert(!arena_preview(0) && !arena_preview(6) && !arena_preview(UINT32_MAX));
    assert(course_preview(0) && course_preview(0)[0]==0xffffffff && !course_preview(1));
    int w=0,h=0;
    const uint32_t *icon=battle_icon(1,&w,&h);
    assert(icon && w==40 && h==40);
    assert(icon[0]==0xffff0000 && icon[1]==0x6dff0000 && !icon[2]);
    assert(icon[4]==0xff00ff00 && icon[5]==0xff0000ff);
    assert(!battle_icon(3,&w,&h) && !w && !h && !battle_scene(1,NULL,NULL));
    strcpy((char *)disc+MAP+96,"battlemapsnap6.bti");
    load(path,sizeof disc);
    assert(arena_preview(4) && !arena_preview(1));
    const unsigned corrupt[]={MAP+4,MAP+12,MAP+40,MAP+44,MAP+52,MAP+72,MAP+76,MAP+128,MAP+156};
    for (unsigned i=0;i<sizeof corrupt/sizeof *corrupt;i++) {
        uint8_t saved[4];
        memcpy(saved,disc+corrupt[i],4);
        put32(corrupt[i],UINT32_MAX);
        load(path,sizeof disc);
        assert(!arena_preview(4) && battle_icon(1,NULL,NULL) && course_preview(0));
        memcpy(disc+corrupt[i],saved,4);
    }
    fixture(2,"menu.arc",MENU,CUP,"battlesnap3.bti",14,272,160);
    put32(MENU+160,0x07e00000);
    load(path,sizeof disc);
    p=battle_scene(2,&w,&h);
    assert(p && w==272 && h==160 && p[0]==0xff00ff00);
    assert(!battle_scene(3,&w,&h) && !w && !h && !battle_icon(1,NULL,NULL));
    load(path,MENU-1);
    assert(!arena_preview(4) && !course_preview(0) && !battle_scene(2,NULL,NULL));
    course_previews_load(NULL);
    assert(!arena_preview(4) && !course_preview(0) && !battle_icon(1,NULL,NULL));
    puts("Arena indexing, CMPR scaling, RGB5A3 transparency and archive bounds passed");
}
