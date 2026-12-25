/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "course_preview.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { WIDTH=256, HEIGHT=184, ARENA_W=192, ARENA_H=136, ICON=40, SCENE_W=272, SCENE_H=160 };
enum { COURSES=16, ARENAS=6, MODES=3, ICONS=COURSES+ARENAS, SCENES=ICONS+MODES, TOTAL=SCENES+MODES };
static uint32_t *images[TOTAL];

/* The arena order matches GM4E01's selection table, not the numbering
 * of its texture files. */
static const char *const names[]={
    "cop_luigi_circuit.bti","cop_peach_beach.bti","cop_baby_park.bti","cop_kara_kara_desert.bti",
    "cop_kinoko_bridge.bti","cop_mario_circuit.bti","cop_daisy_ship.bti","cop_waluigi_stadium.bti",
    "cop_sherbet_land.bti","cop_konoko_city.bti","cop_yoshi_circuit.bti","cop_dk_mountain.bti",
    "cop_wario_colosseum.bti","cop_dino_dino_jungle.bti","cop_bowser_castle.bti","cop_rainbow_road.bti",
    "battlemapsnap1.bti","battlemapsnap3.bti","battlemapsnap2.bti",
    "battlemapsnap4.bti","battlemapsnap6.bti","battlemapsnap5.bti",
    "balloon00.bti","shine00.bti","bomb00.bti",
    "battlesnap1.bti","battlesnap2.bti","battlesnap3.bti"
};
_Static_assert(sizeof names/sizeof *names==TOTAL,"Missing selection art");
typedef struct {
    const char *file;
    unsigned first,count;
} Group;
static const Group groups[]={
    {"courseselect.arc",0,COURSES},
    {"mapselect.arc",COURSES,ARENAS},
    {"menu.arc",ICONS,2*MODES},
};

const uint32_t *course_preview(unsigned index) {
    return index<COURSES ? images[index] : NULL;
}

const uint32_t *arena_preview(unsigned index) {
    return index<ARENAS ? images[COURSES+index] : NULL;
}

const uint32_t *battle_icon(unsigned index,int *width,int *height) {
    const uint32_t *p=index<MODES ? images[ICONS+index] : NULL;
    if (width) *width=p ? ICON : 0;
    if (height) *height=p ? ICON : 0;
    return p;
}

const uint32_t *battle_scene(unsigned index,int *width,int *height) {
    const uint32_t *p=index<MODES ? images[SCENES+index] : NULL;
    if (width) *width=p ? SCENE_W : 0;
    if (height) *height=p ? SCENE_H : 0;
    return p;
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
static void decode(const uint8_t *src,uint32_t *dst,unsigned width,unsigned height) {
    for (unsigned y=0;y<height;y+=8) for (unsigned x=0;x<width;x+=8)
        for (unsigned b=0;b<4;b++,src+=8) {
            unsigned a=be16(src),c=be16(src+2);
            uint32_t p[4]={rgb(a),rgb(c)};
            p[2]=mix(p[0],p[1],a>c ? 5 : 1,a>c ? 3 : 1);
            p[3]=a>c ? mix(p[0],p[1],3,5) : p[2];
            for (unsigned j=0;j<4;j++) for (unsigned i=0;i<4;i++)
                dst[(y+4*(b/2)+j)*width+x+4*(b%2)+i]=p[(src[j+4]>>(6-2*i))&3];
        }
}

/* GameCube RGB5A3 uses 4x4 tiles and two different layouts depending on
 * bit 15. Convert both to straight-alpha pixels for the menu. */
static void decode_icon(const uint8_t *src,uint32_t *dst) {
    for (unsigned y=0;y<ICON;y+=4) for (unsigned x=0;x<ICON;x+=4)
        for (unsigned j=0;j<4;j++) for (unsigned i=0;i<4;i++,src+=2) {
            uint32_t v=be16(src);
            dst[(y+j)*ICON+x+i]=(v&0x8000)
                ? 0xff000000u | (((v>>10)&31)*255/31<<16) | (((v>>5)&31)*255/31<<8) | ((v&31)*255/31)
                : ((v>>12)*255/7<<24) | (((v>>8)&15)*17<<16) | (((v>>4)&15)*17<<8) | ((v&15)*17);
        }
}

/* Resample the smaller arena photos once, keeping the same scale in
 * both directions. Clamp the few edge samples to the nearest texel. */
static void expand_arena(const uint32_t *src,uint32_t *dst) {
    for (int y=0;y<HEIGHT;y++) {
        int v=y*6-9; // ((y+0.5 - HEIGHT/2) * 3/4 + ARENA_H/2 - 0.5) * 8
        if (v<0) v=0;
        if (v>8*(ARENA_H-1)) v=8*(ARENA_H-1);
        const uint32_t *a=src+v/8*ARENA_W, *b=a+(v/8+1<ARENA_H ? ARENA_W : 0);
        for (int x=0;x<WIDTH;x++) {
            int u=x*6-1;
            if (u<0) u=0;
            if (u>8*(ARENA_W-1)) u=8*(ARENA_W-1);
            int i=u/8,k=i+1<ARENA_W ? i+1 : i;
            uint32_t top=mix(a[i],a[k],8-u%8,u%8);
            uint32_t bottom=mix(b[i],b[k],8-u%8,u%8);
            *dst++=mix(top,bottom,8-v%8,v%8);
        }
    }
}

static void load_image(unsigned i,const uint8_t *b,size_t length,uint32_t *scratch) {
    int arena=i>=COURSES && i<ICONS,icon=i>=ICONS && i<SCENES;
    unsigned w=i<COURSES ? WIDTH : arena ? ARENA_W : icon ? ICON : SCENE_W;
    unsigned h=i<COURSES ? HEIGHT : arena ? ARENA_H : icon ? ICON : SCENE_H;
    unsigned bytes=icon ? 2*w*h : w*h/2;
    if (length!=32+bytes || b[0]!=(icon ? 5 : 14) ||
        be16(b+2)!=w || be16(b+4)!=h || be32(b+28)!=32) return;
    images[i]=malloc((arena ? WIDTH*HEIGHT : w*h)*sizeof(uint32_t));
    if (!images[i]) return;
    if (icon) decode_icon(b+32,images[i]);
    else if (arena) {
        decode(b+32,scratch,w,h);
        expand_arena(scratch,images[i]);
    } else decode(b+32,images[i],w,h);
}

static void archive(const uint8_t *a,size_t length,const Group *g) {
    if (length<64 || memcmp(a,"RARC",4) || be32(a+4)!=length) return;
    size_t data=32ull+be32(a+12),entries=32ull+be32(a+44),strings=32ull+be32(a+52);
    unsigned count=be32(a+40);
    if (data>length || entries>length || strings>length || count>(length-entries)/20) return;
    uint32_t *scratch=NULL;
    if (g->first==COURSES && !(scratch=malloc(ARENA_W*ARENA_H*sizeof *scratch))) return;
    for (unsigned j=0;j<count;j++) {
        const uint8_t *e=a+entries+20*j;
        size_t pos=data+be32(e+8),name=strings+be16(e+6);
        unsigned bytes=be32(e+12);
        if ((e[4]&2) || pos>length || bytes>length-pos ||
            name>=length || !memchr(a+name,0,length-name)) continue;
        for (unsigned i=g->first;i<g->first+g->count;i++) if (!images[i] && !strcmp((const char*)a+name,names[i])) {
            load_image(i,a+pos,bytes,scratch);
            break;
        }
    }
    free(scratch);
}

// Read only the selection archives on demand. Locate them through the disc
// table so trimmed discs and the browser setup layout work identically.
void course_previews_load(const char *iso) {
    for (int i=0;i<TOTAL;i++) { free(images[i]); images[i]=NULL; }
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
    unsigned loaded=0;
    for (unsigned i=1;i<count;i++) {
        const uint8_t *entry=fst+12*i;
        unsigned name=12*count+(be32(entry)&0xffffff),size=be32(entry+8);
        if (entry[0] || name>=length || !size || size>2097152) continue;
        for (unsigned g=0;g<sizeof groups/sizeof *groups;g++) {
            size_t n=strlen(groups[g].file)+1;
            if ((loaded&(1u<<g)) || length-name<n || memcmp(fst+name,groups[g].file,n)) continue;
            loaded|=1u<<g;
            if (fseek(f,be32(entry+4),SEEK_SET)) break;
            uint8_t *a=malloc(size);
            if (a && fread(a,1,size,f)==size) archive(a,size,groups+g);
            free(a);
            break;
        }
    }
done:
    free(fst);
    fclose(f);
}
