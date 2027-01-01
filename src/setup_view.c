/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "setup.h"
#include "ui.h"
#include <stdio.h>

static void fill(uint32_t *dst, int stride, int x, int y, int w, int h, uint32_t c)
{
    for (int j=y; j<y+h; ++j)
        for (int i=x; i<x+w; ++i) dst[j*stride+i]=c;
}

static void centered(uint32_t *dst,int stride,int cx,int y,int size,int width,uint32_t color,const char *s)
{
    while (size>16 && ui_label_width(size,s)>width) --size;
    ui_label(dst,stride,cx-ui_label_width(size,s)/2,y,size,color,s);
}

static const uint32_t ink=0xff192b49, navy=0xff101e3b, blue=0xff205ed5, yellow=0xffffd453,
                      white=0xfffafbff, muted=0xff526582, bar=0xffdce7f7;
#define label(x,y,size,color,str) ui_label(dst,stride,x,y,size,color,str)

static void backdrop(uint32_t *dst,int stride,const char *title)
{
    for (int y=0;y<1080;y++) {
        uint32_t *row=dst+y*stride;
        for (int x=0;x<1920;x++) {
            int d=x+y/2;
            row[x]=d<1660 ? navy : d<1674 ? yellow :
                   (((d/92)^(y/92))&1) ? 0xff1b3664 : 0xff19325d;
        }
    }
    label(264,176,28,yellow,"MARIO KART");
    label(258,270,92,white,"Double Dash!!");
    label(1312,259,32,white,"PS5 setup");
    fill(dst,stride,260,330,1400,584,white);
    fill(dst,stride,260,330,1400,10,blue);
    label(332,448,62,ink,title);
}

void resolution_draw(uint32_t *dst,int stride,int selected,int style)
{
    static const char *const names[]={"2160p (4K)","1440p","1080p","448p"};
    static const char *const notes[]={"The sharpest picture, for 4K TVs.",
        "Recommended. A sharp picture that asks less of the console.",
        "For Full HD TVs.","The original GameCube resolution."};
    backdrop(dst,stride,"Choose your picture quality");
    label(336,500,28,muted,"To change it later, hold the touchpad and open Graphics > Render resolution.");
    for (int i=0;i<RESOLUTION_CHOICES;i++) {
        const int y=530+i*80, on=i==selected;
        fill(dst,stride,334,y,1252,70,on ? blue : bar);
        label(368,y+47,34,on ? white : ink,names[i]);
        label(640,y+45,27,on ? white : muted,notes[i]);
    }
    char guide[80];
    label(336,889,25,ink,pad_hint(guide,sizeof guide,style,"Up / Down  Select          Cross  Start the game"));
}

void setup_draw(uint32_t *dst,int stride,const SetupStatus *s,int style)
{
    int mod=s->pack_only==SETUP_MOD;
    backdrop(dst,stride,mod ? "Import a mod" : s->pack_only ? "Add HD textures" : "Add your game disc");
    label(336,518,30,muted,"Open this address on a phone or computer on the same network as your PS5.");
    fill(dst,stride,334,573,872,164,0xffe7efff);
    fill(dst,stride,1230,573,356,164,yellow);
    label(368,624,24,blue,"BROWSER ADDRESS");
    label(1266,624,24,ink,"TV CODE");
    char address[100], info[160];
    if (s->complete) snprintf(address,sizeof address,"%s",mod ? "Mod installed" : "Texture pack installed");
    else if (s->failed) snprintf(address,sizeof address,"Press %s to retry",pad_label(style,14));
    else if (!s->host[0]) snprintf(address,sizeof address,"Waiting for a network connection");
    else snprintf(address,sizeof address,"http://%s:%u",s->host,s->port);
    centered(dst,stride,770,698,51,820,ink,address);
    centered(dst,stride,1408,698,57,318,ink,s->failed || s->complete ? "------" : s->key);
    if (s->total) {
        snprintf(info,sizeof info,"%s     %llu / %llu MB",s->message,
                 (unsigned long long)s->received/1000000,(unsigned long long)s->total/1000000);
        fill(dst,stride,334,841,1252,12,bar);
        fill(dst,stride,334,841,(int)(1252*s->received/s->total),12,blue);
    } else {
        snprintf(info,sizeof info,"%s",s->message);
    }
    if (s->pack_only) {
        char hint[96];
        label(336,893,24,muted,pad_hint(hint,sizeof hint,style,s->complete ? "Press Circle to go back." :
              mod ? "Choose a mod ZIP for local play. Press Circle to cancel." :
              "Choose one ZIP with DDS or PNG textures. Press Circle to cancel."));
    } else if (!s->total)
        label(336,862,24,muted,"Select your North American ISO (GM4E01). You can also add an optional texture pack.");
    int size=29;
    while (size>12 && ui_label_width(size,info)>1250) --size;
    label(336,808,size,ink,info);
}
