/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdint.h>
enum { BIND_COUNT=12 };
/* DualSense bit positions. The port controls themselves remain on raw input. */
static const unsigned char default_keys[BIND_COUNT]={14,13,15,12,11,8,9,3,4,5,6,7};
typedef struct {
    unsigned char keys[BIND_COUNT];
    int swap_sticks,right_dead,trigger;
    int music,engine,effects;
    int fov,distance,hud_scale,hud_x,hud_y;
} Tuning;
static inline uint64_t control_word(const Tuning *t) {
    uint64_t word=((uint64_t)t->right_dead<<48)|((uint64_t)t->trigger<<54)|((uint64_t)t->swap_sticks<<62);
    for (int i=0;i<BIND_COUNT;i++) word|=(uint64_t)t->keys[i]<<(4*i);
    return word;
}
