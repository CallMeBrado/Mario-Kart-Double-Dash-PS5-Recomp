/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "course_preview.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { WIDTH=256, HEIGHT=184, BTI_SIZE=32+WIDTH*HEIGHT/2 };
enum { COURSES=16 };
static uint32_t *images[COURSES];

const uint32_t *course_preview(unsigned index) {
    return index<COURSES ? images[index] : NULL;
}

static unsigned be16(const uint8_t *p) { return (p[0]<<8)|p[1]; }
static unsigned be32(const uint8_t *p) { return (be16(p)<<16)|be16(p+2); }

static uint32_t rgb(unsigned v) {
    unsigned r=v>>11,g=(v>>5)&63,b=v&31;
    return 0xff000000u | ((r*255/31)<<16) | ((g*255/63)<<8) | (b*255/31);
}
static uint32_t mix(uint32_t a,uint32_t b,unsigned wa,unsigned wb) {
    uint32_t out=0xff000000;
    for (unsigned shift=0;shift<=16;shift+=8)
        out|=((((a>>shift)&255)*wa+((b>>shift)&255)*wb)/(wa+wb))<<shift;
    return out;
}

// Native CMPR stores four 4x4 subblocks per 8x8 tile, MSB first.
static void decode(const uint8_t *src,uint32_t *dst) {
    for (unsigned y=0;y<HEIGHT;y+=8) for (unsigned x=0;x<WIDTH;x+=8)
        for (unsigned b=0;b<4;b++,src+=8) {
            unsigned a=be16(src),c=be16(src+2);
            uint32_t p[4]={rgb(a),rgb(c)};
            p[2]=mix(p[0],p[1],a>c ? 5 : 1,a>c ? 3 : 1);
            p[3]=a>c ? mix(p[0],p[1],3,5) : p[2];
            for (unsigned j=0;j<4;j++) for (unsigned i=0;i<4;i++)
                dst[(y+4*(b/2)+j)*WIDTH+x+4*(b%2)+i]=p[(src[j+4]>>(6-2*i))&3];
        }
}

static void archive(const uint8_t *a,size_t length) {
    static const char *const names[COURSES]={
        "cop_luigi_circuit.bti","cop_peach_beach.bti","cop_baby_park.bti","cop_kara_kara_desert.bti",
        "cop_kinoko_bridge.bti","cop_mario_circuit.bti","cop_daisy_ship.bti","cop_waluigi_stadium.bti",
        "cop_sherbet_land.bti","cop_konoko_city.bti","cop_yoshi_circuit.bti","cop_dk_mountain.bti",
        "cop_wario_colosseum.bti","cop_dino_dino_jungle.bti","cop_bowser_castle.bti","cop_rainbow_road.bti"
    };
    if (length<64 || memcmp(a,"RARC",4) || be32(a+4)!=length) return;
    size_t data=32ull+be32(a+12),entries=32ull+be32(a+44),strings=32ull+be32(a+52);
    unsigned count=be32(a+40);
    if (data>length || entries>length || strings>length || count>(length-entries)/20) return;
    for (unsigned j=0;j<count;j++) {
        const uint8_t *e=a+entries+20*j;
        size_t pos=data+be32(e+8),name=strings+be16(e+6);
        if ((e[4]&2) || be32(e+12)!=BTI_SIZE || pos>length || BTI_SIZE>length-pos ||
            name>=length || !memchr(a+name,0,length-name)) continue;
        const uint8_t *b=a+pos;
        if (b[0]!=14 || be16(b+2)!=WIDTH || be16(b+4)!=HEIGHT || be32(b+28)!=32) continue;
        for (unsigned i=0;i<COURSES;i++) if (!images[i] && !strcmp((const char*)a+name,names[i])) {
            images[i]=malloc(WIDTH*HEIGHT*sizeof(uint32_t));
            if (images[i]) decode(b+32,images[i]);
        }
    }
}

// Read only the selection archive on demand. Locate it through the disc
// table so trimmed discs and the browser setup layout work identically.
void course_previews_load(const char *iso) {
    for (int i=0;i<COURSES;i++) { free(images[i]); images[i]=NULL; }
    if (!iso) return;
    FILE *f=fopen(iso,"rb");
    if (!f) return;
    uint8_t head[8], *fst=NULL;
    if (fseek(f,0x424,SEEK_SET) || fread(head,1,8,f)!=8) goto done;
    unsigned length=be32(head+4);
    if (length<12 || length>0x100000 || fseek(f,be32(head),SEEK_SET)) goto done;
    fst=malloc(length);
    if (!fst || fread(fst,1,length,f)!=length) goto done;
    unsigned count=be32(fst+8);
    if (count>length/12) goto done;
    for (unsigned i=1;i<count;i++) {
        const uint8_t *entry=fst+12*i;
        unsigned name=12*count+(be32(entry)&0xffffff),size=be32(entry+8);
        if (entry[0] || name>=length || length-name<sizeof "courseselect.arc" ||
            memcmp(fst+name,"courseselect.arc",sizeof "courseselect.arc") || !size ||
            size>2097152 || fseek(f,be32(entry+4),SEEK_SET)) continue;
        uint8_t *a=malloc(size);
        if (a && fread(a,1,size,f)==size) archive(a,size);
        free(a);
        break;
    }
done:
    free(fst);
    fclose(f);
}
