/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "team_art.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { SIDE=64, DRIVERS=20, KARTS=21, BTI_SIZE=32+SIDE*SIDE/2 };
/* GM4E01 uses native driver IDs starting at one and kart IDs starting at
 * zero. The order here is independent of the menu's grid positions. */
static const char *const names[]={
    "baby_mario.bti","baby_luigi.bti","pata.bti","noko.bti","peach.bti",
    "daisy.bti","mario.bti","luigi.bti","wario.bti","waluigi.bti",
    "yoshi.bti","catherine.bti","donky.bti","diddy.bti","koopa.bti",
    "koopa_jr.bti","kinopio.bti","kinopico.bti","teresa.bti","pakkun.bti",
    "indexkartmario.bti","indexkartdonkey.bti","indexkartyoshi.bti",
    "indexkartnokonoko.bti","indexkartpeach.bti","indexkartbabymario.bti",
    "indexkartwario.bti","indexkartkoopa.bti","indexkartluigi.bti",
    "indexkartdiddy.bti","indexkartcatherine.bti","indexkartpatapata.bti",
    "indexkartdaisy.bti","indexkartbabyluigi.bti","indexkartwaluigi.bti",
    "indexkartkoopajr.bti","indexkartkinopio.bti","indexkartkinopico.bti",
    "indexkartteresa.bti","indexkartpakkun.bti","indexkartextra.bti"
};
_Static_assert(sizeof names/sizeof *names==DRIVERS+KARTS,"Missing selection image");
static uint32_t *images[DRIVERS+KARTS];

static const uint32_t *lookup(const uint32_t *p,int *w,int *h) {
    if (w) *w=p ? SIDE : 0;
    if (h) *h=p ? SIDE : 0;
    return p;
}
const uint32_t *driver_art(unsigned id,int *w,int *h) {
    return lookup(id && id<=DRIVERS ? images[id-1] : NULL,w,h);
}
const uint32_t *kart_art(unsigned id,int *w,int *h) {
    return lookup(id<KARTS ? images[DRIVERS+id] : NULL,w,h);
}

static unsigned be16(const uint8_t *p) { return (p[0]<<8)|p[1]; }
static unsigned be32(const uint8_t *p) { return (be16(p)<<16)|be16(p+2); }

static uint32_t rgb565(unsigned v) {
    unsigned r=v>>11,g=(v>>5)&63,b=v&31;
    return 0xff000000u | ((r*8+r/4)<<16) | ((g*4+g/16)<<8) | (b*8+b/4);
}

static uint32_t mix(uint32_t a,uint32_t b,unsigned wa,unsigned wb) {
    uint32_t out=0xff000000;
    for (unsigned shift=0;shift<24;shift+=8)
        out|=((((a>>shift)&255)*wa+((b>>shift)&255)*wb)/(wa+wb))<<shift;
    return out;
}

/* Native CMPR, four 4x4 blocks per tile. Unlike the opaque course
 * pictures, palette index 3 can be transparent on these icons. */
static void decode(const uint8_t *src,uint32_t *dst) {
    for (unsigned y=0;y<SIDE;y+=8) for (unsigned x=0;x<SIDE;x+=8)
        for (unsigned b=0;b<4;b++,src+=8) {
            unsigned a=be16(src),c=be16(src+2);
            uint32_t p[4]={rgb565(a),rgb565(c)};
            p[2]=a>c ? mix(p[0],p[1],5,3) : mix(p[0],p[1],1,1);
            p[3]=a>c ? mix(p[0],p[1],3,5) : p[2]&0xffffff;
            for (unsigned j=0;j<4;j++) for (unsigned i=0;i<4;i++)
                dst[(y+4*(b/2)+j)*SIDE+x+4*(b%2)+i]=p[(src[j+4]>>(6-2*i))&3];
        }
}

/* Read only the outer archive's directory and the small race2d archive.
 * No game data or derived images are cached on disk. */
static void read_archive(FILE *f,long offset,unsigned length,int outer) {
    uint8_t head[64];
    if (length<sizeof head || fseek(f,offset,SEEK_SET) ||
        fread(head,1,sizeof head,f)!=sizeof head || memcmp(head,"RARC",4) ||
        be32(head+4)!=length || be32(head+8)!=32) return;
    size_t base=32ull+be32(head+12),entries=32ull+be32(head+44),strings=32ull+be32(head+52);
    unsigned count=be32(head+40),bytes=be32(head+48);
    if (base>length || base<64 || entries>base || count>(base-entries)/20 ||
        strings>base || bytes>base-strings) return;
    size_t size=outer ? base : length;
    if (size>2097152) return;
    uint8_t *a=malloc(size);
    if (!a) return;
    memcpy(a,head,sizeof head);
    if (fread(a+64,1,size-64,f)!=size-64) { free(a); return; }
    for (unsigned i=0;i<count;i++) {
        const uint8_t *e=a+entries+20*i;
        unsigned name=be16(e+6),n=be32(e+12);
        size_t pos=base+be32(e+8);
        if (!(e[4]&1) || (e[4]&2) || pos>length || n>length-pos || name>=bytes) continue;
        const char *file=(const char *)a+strings+name;
        if (!memchr(file,0,bytes-name)) continue;
        if (outer) {
            if (strcmp(file,"race2d.arc")) continue;
            read_archive(f,offset+(long)pos,n,0);
            break;
        }
        if (n!=BTI_SIZE) continue;
        const uint8_t *b=a+pos;
        if (b[0]!=14 || be16(b+2)!=SIDE || be16(b+4)!=SIDE || be32(b+28)!=32) continue;
        for (unsigned j=0;j<DRIVERS+KARTS;j++) {
            if (images[j] || strcmp(file,names[j])) continue;
            images[j]=malloc(SIDE*SIDE*sizeof *images[j]);
            if (images[j]) decode(b+32,images[j]);
            break;
        }
    }
    free(a);
}

void team_art_load(const char *iso) {
    for (unsigned i=0;i<DRIVERS+KARTS;i++) { free(images[i]); images[i]=NULL; }
    if (!iso) return;
    FILE *f=fopen(iso,"rb");
    if (!f) return;
    uint8_t head[8],*fst=NULL;
    if (fread(head,1,6,f)!=6 || memcmp(head,"GM4E01",6) ||
        fseek(f,0x424,SEEK_SET) || fread(head,1,8,f)!=8) goto done;
    unsigned length=be32(head+4);
    if (length<12 || length>0x100000 || fseek(f,be32(head),SEEK_SET)) goto done;
    fst=malloc(length);
    if (!fst || fread(fst,1,length,f)!=length) goto done;
    unsigned count=be32(fst+8);
    if (count>length/12) goto done;
    for (unsigned i=1;i<count;i++) {
        const uint8_t *entry=fst+12*i;
        unsigned name=12*count+(be32(entry)&0xffffff);
        if (entry[0] || name>=length || length-name<sizeof "MRAM.arc" ||
            memcmp(fst+name,"MRAM.arc",sizeof "MRAM.arc")) continue;
        read_archive(f,be32(entry+4),be32(entry+8),1);
        break;
    }
done:
    free(fst);
    fclose(f);
}
