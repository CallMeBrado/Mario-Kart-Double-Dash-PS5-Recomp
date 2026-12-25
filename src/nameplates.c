/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "nameplates.h"
#ifdef MKDD_OPENGL
#include "gl_display.h"
#endif
#include <stdio.h>
#include <string.h>

/* Straight-alpha tiles. A moving kart only changes the viewport and fade.
 * Leave a transparent gutter around each tile for bilinear sampling. */
enum { WIDTH=320, HEIGHT=54 };
typedef struct {
    uint32_t pixels[HEIGHT][WIDTH];
    int width;
    char name[RACER_NAME_MAX+1];
    unsigned level,color,prestige;
} Plate;
static Plate cache[8];

static void capsule(Plate *plate,int left,int top,int width,int height,uint32_t color)
{
    const int r=height/2;
    for (int y=0;y<height;y++) for (int x=0;x<width;x++) {
        int dx=x<r ? 2*x+1-height : x>=width-r ? 2*(x-width)+1+height : 0;
        int dy=2*y+1-height;
        int coverage=(height+1)*(height+1)-dx*dx-dy*dy;
        if (coverage<=0) continue;
        uint32_t *p=&plate->pixels[top+y][left+x];
        if (coverage>=4*height) *p=color;
        else {
            unsigned a=255*coverage/(4*height);
            uint32_t before=*p;
            if (!(before>>24)) *p=(color&0xffffffu)|(((color>>24)*a/255)<<24);
            else {
                *p=0;
                for (int shift=0;shift<=24;shift+=8)
                    *p|=((((color>>shift)&255)*a+((before>>shift)&255)*(255-a)+127)/255)<<shift;
            }
        }
    }
}

static Plate *tile(unsigned seat,const Racer *player,const Style *style)
{
    Plate *p=&cache[seat];
    if (p->width && p->level==player->level && p->color==style->color &&
        p->prestige==style->prestige && !strcmp(p->name,player->name)) return p;
    memset(p,0,sizeof *p);
    p->level=player->level;
    p->color=style->color;
    p->prestige=style->prestige;
    unsigned tint=plate_color(p->color);
    snprintf(p->name,sizeof p->name,"%s",player->name);
    char level[16];
    snprintf(level,sizeof level,"Lv. %u",p->level);
    if (p->prestige) snprintf(level,sizeof level,"P%u Lv.%u",p->prestige%100,p->level%101);
    int badge=ui_label_width(18,level)+20, size=24;
    while (size>12 && ui_label_width(size,p->name)>WIDTH-badge-42) --size;
    const int name=ui_label_width(size,p->name);
    p->width=name+badge+42;
    if (p->width>WIDTH) { p->width=0; return p; }
    int w=p->width;
    // Frosted edge, dark translucent body and a small inset level badge.
    capsule(p,2,2,w-4,42,p->color ? tint : 0x94d8eeff);
    capsule(p,3,3,w-6,40,0xcb07172e);
    capsule(p,w-10-badge,9,badge,28,0xd3294b69);
    ui_label(p->pixels[0],WIDTH,19,23+size/3,size,p->color ? tint : 0xffffffff,p->name);
    ui_label(p->pixels[0],WIDTH,w-badge,29,18,tint,level);
    for (int y=0;y<8;y++) for (int dx=y-7;dx<=7-y;dx++)
        p->pixels[44+y][w/2+dx]=dx==y-7 || dx==7-y ? 0x81def6ff : 0xe4f4fbff;
    return p;
}

static void composite(uint32_t *dst,int stride,const Plate *p,UiRect r,int opacity)
{
    for (int y=0;y<r.h;y++) for (int x=0;x<r.w;x++) {
        uint32_t fg=p->pixels[y][x];
        unsigned a=(fg>>24)*opacity/255;
        if (!a) continue;
        uint32_t *d=&dst[(r.y+y)*stride+r.x+x], rgb=0xff000000u;
        for (int shift=0;shift<=16;shift+=8)
            rgb|=((((fg>>shift)&255)*a+((*d>>shift)&255)*(255-a)+127)/255)<<shift;
        *d=rgb;
    }
}

void nameplates_draw(const OnlineView *v,const NetTag *tags,uint32_t *pixels,
                     int stride,int wide,int gpu)
{
    if (!tags || v->phase!=NET_RACE || v->count>8 || v->seat>=v->count) return;
    unsigned order[8],n=0;
    int edge=wide ? 0 : 240;
    for (unsigned i=0;i<v->count;i++) {
        NetTag t=tags[i];
        if (i==v->seat || (v->cpu_mask&(1u<<i)) ||
            (v->mode==MODE_BALLOON && v->scores_ready && !v->scores[i]) ||
            !(t.depth>0 && t.depth<6000 && t.x>=edge && t.x<1920-edge &&
              t.y>=HEIGHT && t.y<1080) ||
            !v->players[i].name[0] || !v->players[i].level) continue;
        unsigned j=n++;
        while (j && tags[order[j-1]].depth>t.depth) {
            order[j]=order[j-1];
            --j;
        }
        order[j]=i;
    }

    UiRect placed[8];
    unsigned used=0;
    for (unsigned j=0;j<n;j++) {
        unsigned i=order[j];
        NetTag t=tags[i];
        const Plate *p=tile(i,&v->players[i],&v->careers[i].style);
        UiRect r={(int)(t.x+.5f)-p->width/2,(int)(t.y+.5f)-HEIGHT,p->width,HEIGHT};
        if (!r.w || r.x<edge+4 || r.x+r.w>1916-edge) continue;
        // Give nearby racers priority. Allow at most one row of lift for
        // a distant kart so labels cannot drift far from their drivers.
        int overlap;
        do {
            overlap=0;
            for (unsigned k=0;k<used;k++) {
                UiRect b=placed[k];
                if (r.x<b.x+b.w+4 && r.x+r.w+4>b.x && r.y<b.y+b.h && r.y+r.h>b.y) {
                    r.y=b.y-r.h;
                    overlap=1;
                }
            }
        } while (overlap && r.y>=0);
        if (r.y<12 || t.y-r.y>2*HEIGHT+1 ||
            ((battle_mode(v->mode) || v->finish_seconds) && r.y<105 && r.x<1320 && r.x+r.w>600))
            continue;
        // The native start signal runs on the 60 Hz simulation clock.
        // Keep the central countdown readable, including at 120 Hz output.
        if (v->match_tick<450 && r.y<710 && r.y+r.h>360 && r.x<1090 && r.x+r.w>830)
            continue;
        placed[used++]=r;
        int opacity=t.depth<=3800 ? 255 : (int)((6000.f-t.depth)*(255.f/2200.f));
#ifdef MKDD_OPENGL
        if (gpu) {
            gl_display_tag(p->pixels[0],i,r.x,r.y,r.w,r.h,opacity);
            continue;
        }
#else
        (void)gpu;
#endif
        composite(pixels,stride,p,r,opacity);
    }
}
