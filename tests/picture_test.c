/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "picture.h"
#include <assert.h>
#include <stdio.h>

enum { STRIDE=1936 };
static uint32_t pixels[1082][STRIDE];

static unsigned gray(int level, Picture p)
{
    float x=level/255.f;
    return picture_channel(x,x,picture_factors(p));
}

int main(void)
{
    const Picture neutral={100,100,100},bright={150,100,100},high={100,150,100};
    for (int light=50;light<=150;light+=10) {
        for (int contrast=50;contrast<=150;contrast+=10) {
            Picture set={light,contrast,100};
            assert(gray(0,set)==0 && gray(255,set)==255);
            for (int c=1;c<256;c++) assert(gray(c-1,set)<=gray(c,set));
        }
    }
    assert(gray(128,bright)==176);
    assert(gray(128,(Picture){50,100,100})==80);
    assert(gray(128,high)==128 && gray(64,high)<64 && gray(192,high)>192);
    assert(gray(128,(Picture){200,100,100})==gray(128,bright));
    for (int y=0;y<1082;y++) for (int x=0;x<STRIDE;x++) pixels[y][x]=0x7f808080u;
    picture_apply(neutral,pixels[1],STRIDE,1);
    for (int y=0;y<1082;y++) for (int x=0;x<STRIDE;x++) assert(pixels[y][x]==0x7f808080u);
    picture_apply(bright,pixels[1],STRIDE,0);
    for (int y=0;y<1082;y++) for (int x=0;x<STRIDE;x++) {
        int inside=y>0 && y<=1080 && x>=240 && x<1680;
        assert(pixels[y][x]==(inside ? 0x7fb0b0b0u : 0x7f808080u));
    }
    pixels[1][0]=0xffff0000u;
    pixels[1080][1919]=0xff0000ffu;
    picture_apply((Picture){100,100,50},pixels[1],STRIDE,1);
    assert(pixels[1][0]==0xff9b1b1bu && pixels[1080][1919]==0xff090989u);
    assert(pixels[1][240]==0x7fb0b0b0u);
    pixels[1][0]=0xffc88040u;
    picture_apply((Picture){100,100,150},pixels[1],STRIDE,1);
    assert((pixels[1][0]>>16&255)>200 && (pixels[1][0]&255)<64);
    puts("Picture controls, neutral output and 4:3 boundaries passed");
}
