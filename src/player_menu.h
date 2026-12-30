/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdint.h>

// The moving star pattern and rotating badges are poor indicators of
// response. Check the yellow heading and the four stationary ribbons.
static int menu_yellow(const uint32_t *screen, int stride, int x0, int x1) {
    int count=0;
    for (int y=62;y<121;y+=3) for (int x=x0;x<x1;x+=3) {
        uint32_t p=screen[y*stride+x];
        if (((p>>16)&255)>225 && ((p>>8)&255)>185 && (p&255)<155) ++count;
    }
    return count;
}

static int player_ribbons(const uint32_t *screen,int stride,int start) {
    int selected=0;
    for (int row=1;row<=4;row++) {
        unsigned red=0,blue=0;
        for (int j=0;j<4;j++) for (int i=0;i<4;i++) {
            uint32_t p=screen[(274+208*(row-1)+j*8)*stride+start+i*9];
            red+=(p>>16)&255;
            blue+=p&255;
        }
        if (blue<16*150) return 0;
        if (red>16*100) {
            if (selected) return 0;
            selected=row;
        }
    }
    return selected;
}

static int selected_player(const uint32_t *screen, int stride) {
    if (menu_yellow(screen,stride,445,517)<145 || menu_yellow(screen,stride,1420,1490)<105) return 0;
    // The left lightning bolt follows the screen edge. Wide menus move it
    // out of the old 4:3 inset while keeping the heading centered.
    int row=player_ribbons(screen,stride,27);
    return row ? row : player_ribbons(screen,stride,267);
}
