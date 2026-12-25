/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "team_art.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <string.h>

enum { FST=0x440, OUTER=0x480, INNER=0x500, BTI=0x580, PIXELS=BTI+32 };
static uint8_t fixture[PIXELS+2048];

static void put32(unsigned pos,unsigned n) {
    for (int i=3;i>=0;i--,n>>=8) fixture[pos+i]=(uint8_t)n;
}

static void directory(unsigned pos,const char *file) {
    memcpy(fixture+pos,"RARC",4);
    put32(pos+4,sizeof fixture-pos);
    put32(pos+8,32);
    put32(pos+12,96);
    put32(pos+40,1);
    put32(pos+44,32);
    put32(pos+48,32);
    put32(pos+52,64);
    fixture[pos+68]=0x11;
    put32(pos+76,sizeof fixture-pos-128);
    strcpy((char *)fixture+pos+96,file);
}

static void load(const char *path,size_t bytes) {
    FILE *out=fopen(path,"wbx");
    assert(out && fwrite(fixture,1,bytes,out)==bytes && !fclose(out));
    team_art_load(path);
    assert(!remove(path));
}

static void original(const char *iso) {
    team_art_load(iso);
    const uint32_t *all[41];
    for (unsigned i=0;i<41;i++) {
        int w=0,h=0;
        all[i]=i<20 ? driver_art(i+1,&w,&h) : kart_art(i-20,&w,&h);
        assert(all[i] && w==64 && h==64);
        unsigned covered=0;
        for (int j=0;j<w*h;j++) covered+=all[i][j]>>24==255;
        assert(covered>100 && covered<4096);
        for (unsigned j=0;j<i;j++)
            assert(memcmp(all[i],all[j],4096*sizeof *all[i]));
    }
    puts("20 driver portraits and 21 kart thumbnails loaded from disc");
}

int main(int argc,char **argv) {
    assert(argc==2 || argc==3);
    if (argc==3) original(argv[2]);
    const char *path=argv[1];
    memcpy(fixture,"GM4E01",6);
    put32(0x424,FST);
    put32(0x428,64);
    put32(FST+8,2);
    put32(FST+16,OUTER);
    put32(FST+20,sizeof fixture-OUTER);
    strcpy((char *)fixture+FST+24,"MRAM.arc");
    directory(OUTER,"race2d.arc");
    directory(INNER,"mario.bti");
    fixture[BTI]=14;
    fixture[BTI+3]=fixture[BTI+5]=64;
    put32(BTI+28,32);
    put32(PIXELS,0xf80007e0); // red / green / two interpolated colors
    fixture[PIXELS+4]=0x1b;
    put32(PIXELS+8,0x001fffff); // blue / white / average / transparent
    fixture[PIXELS+12]=0x1b;
    load(path,sizeof fixture);
    int w,h;
    const uint32_t *p=driver_art(7,&w,&h);
    assert(p && w==64 && h==64 && !driver_art(8,NULL,NULL));
    assert(p[0]==0xffff0000 && p[1]==0xff00ff00 && p[2]==0xff9f5f00 && p[3]==0xff5f9f00);
    assert(p[4]==0xff0000ff && p[5]==0xffffffff && p[6]==0xff7f7fff && !(p[7]>>24));
    assert(!driver_art(0,&w,&h) && !w && !h && !driver_art(21,NULL,NULL));
    assert(!kart_art(0,NULL,NULL) && !kart_art(21,NULL,NULL));
    strcpy((char *)fixture+INNER+96,"indexkartextra.bti");
    load(path,sizeof fixture);
    assert(kart_art(20,NULL,NULL) && !driver_art(7,NULL,NULL));
    load(path,sizeof fixture-1);
    assert(!kart_art(20,NULL,NULL));
    const unsigned corrupt[]={BTI+28,INNER+72,INNER+52,INNER+40,OUTER+12,FST+8,0x428};
    for (unsigned i=0;i<sizeof corrupt/sizeof *corrupt;i++) {
        unsigned offset=corrupt[i];
        uint8_t saved[4];
        memcpy(saved,fixture+offset,4);
        put32(offset,UINT32_MAX);
        load(path,sizeof fixture);
        assert(!kart_art(20,NULL,NULL));
        memcpy(fixture+offset,saved,4);
    }
    team_art_load(NULL);
    puts("Team art tile order, transparency and invalid archive checks passed");
}
