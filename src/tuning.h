/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdint.h>
#include <string.h>
enum { BIND_COUNT=12, PAD_COUNT=4 };
enum { LAYOUT_CLASSIC, LAYOUT_MODERN, LAYOUT_CUSTOM };
enum { STYLE_PS, STYLE_XBOX, STYLE_GC };
enum { CLASSIC_TRIGGER=234, MODERN_TRIGGER=64, DEFAULT_RUMBLE=70 };
/* DualSense bit positions. The port controls themselves remain on raw input. */
static const unsigned char default_keys[BIND_COUNT]={14,13,15,12,11,8,9,3,4,5,6,7};
static const unsigned char modern_keys[BIND_COUNT]={9,8,15,12,11,10,14,3,4,5,6,7};
static inline const char *pad_label(int style,int key) {
    static const char *const labels[3][16]={
        {"","L3","R3","Options","Up","Right","Down","Left","L2","R2","L1","R1","Triangle","Circle","Cross","Square"},
        {"","LS","RS","Menu","Up","Right","Down","Left","LT","RT","LB","RB","Y","B","A","X"},
        {"","L3","R3","Start","Up","Right","Down","Left","L","R","L1","Z","Y","B","A","X"}
    };
    return labels[(unsigned)style<=STYLE_GC ? style : 0][(unsigned)key<16 ? key : 0];
}
static inline uint32_t pad_color(int style,unsigned key) {
    static const uint32_t xbox[]={0xffffd350,0xffff7777,0xff7be89d,0xff78caff};
    static const uint32_t cube[]={0xffe2e6f0,0xffff7777,0xff52ebb3,0xffe2e6f0};
    return key>=12 && key<=15 ? (style==STYLE_XBOX ? xbox : cube)[key-12] : 0xffffffff;
}
/* Use only for port-authored instructions. Player names, errors from the
 * service and user content must never be rewritten. Labels only shrink. */
static inline const char *pad_hint(char *out,size_t size,int style,const char *s) {
    if (!style || !size) return s;
    size_t n=0;
    const char *start=s;
    while (*s && n+1<size) {
        int found=0;
        if (s==start || !((s[-1]>='a' && s[-1]<='z') || (s[-1]>='A' && s[-1]<='Z'))) {
            for (int k=3;k<=15;k++) {
                if (k>=4 && k<=7) continue;
                const char *label=pad_label(STYLE_PS,k);
                size_t len=strlen(label);
                if (strncmp(s,label,len) || (s[len]>='a' && s[len]<='z')) continue;
                const char *mapped=pad_label(style,k);
                if (n+strlen(mapped)>=size) break;
                while (*mapped) out[n++]=*mapped++;
                s+=len;
                found=1;
                break;
            }
        }
        if (!found) out[n++]=*s++;
    }
    out[n]=0;
    return out;
}
static inline unsigned bound_key(uint64_t word,unsigned action) {
    unsigned key=(word>>(4*action))&15;
    return key ? key : default_keys[action];
}
typedef struct {
    unsigned char keys[BIND_COUNT], custom[BIND_COUNT];
    int layout,swap_sticks,right_dead,trigger,custom_trigger,rumble;
} PadConfig;

static inline void pad_defaults(PadConfig *p) {
    memset(p,0,sizeof *p);
    memcpy(p->keys,default_keys,BIND_COUNT);
    memcpy(p->custom,default_keys,BIND_COUNT);
    p->trigger=p->custom_trigger=CLASSIC_TRIGGER;
    p->right_dead=15;
    p->rumble=DEFAULT_RUMBLE;
}
static inline void pad_layout(PadConfig *p,int layout) {
    p->layout=layout;
    memcpy(p->keys,layout==LAYOUT_CUSTOM ? p->custom :
                   layout==LAYOUT_MODERN ? modern_keys : default_keys,BIND_COUNT);
    p->trigger=layout==LAYOUT_CUSTOM ? p->custom_trigger :
               layout==LAYOUT_MODERN ? MODERN_TRIGGER : CLASSIC_TRIGGER;
}
static inline void pad_rebind(PadConfig *p,int action,unsigned key) {
    if ((unsigned)action>=BIND_COUNT || !key || key>15 || p->keys[action]==key) return;
    for (int i=0;i<BIND_COUNT;i++) if (p->keys[i]==key) p->keys[i]=p->keys[action];
    p->keys[action]=(unsigned char)key;
    p->layout=LAYOUT_CUSTOM;
    memcpy(p->custom,p->keys,BIND_COUNT);
    p->custom_trigger=p->trigger;
}
typedef struct {
    PadConfig pad[PAD_COUNT];
    int glyphs,wide_menus;
    int music,engine,effects;
    int fov,distance,hud_scale,hud_x,hud_y;
} Tuning;
static inline uint64_t control_word(const PadConfig *t) {
    uint64_t word=((uint64_t)t->right_dead<<48)|((uint64_t)t->trigger<<54)|((uint64_t)t->swap_sticks<<62);
    for (int i=0;i<BIND_COUNT;i++) word|=(uint64_t)t->keys[i]<<(4*i);
    return word;
}
