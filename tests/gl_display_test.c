// SPDX-License-Identifier: GPL-3.0-or-later
#include "gl_display.h"
#include <glad/gl.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
static int surface;
static void note(const char *key,int value)
{
    printf("%s %d\n",key,value);
    if (key[0]=='E' && key[1]=='G' && value>0) surface=value;
}
int main(void)
{
    uint32_t *pixels=calloc(1920*1080,4);
    assert(pixels);
    for (int h=1440;h<=2160;h+=720) {
        assert(gl_display_init(h,60,note)==60 && surface==h);
        GLuint tex=0;
        glGenTextures(1,&tex);
        glBindTexture(GL_TEXTURE_2D,tex);
        const uint32_t rows[]={0xff0000ff,0xff0000ff,0xffff0000,0xffff0000};
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,2,2,0,GL_RGBA,GL_UNSIGNED_BYTE,rows);
        gl_display_game(tex,1,0,0);
        assert(gl_display_capture(pixels,1920,0));
        assert(pixels[0]==0xff0000ff && pixels[1920*1080-1]==0xffff0000);
        for (int i=0;i<1920*24;i++) pixels[i]=0xff00ff00;
        gl_display_overlay(pixels,24,0,100,24);
        uint32_t pixel=0;
        glReadPixels(60,h-6,1,1,GL_RGBA,GL_UNSIGNED_BYTE,&pixel);
        assert(pixel==0xff00ff00);
        assert(gl_display_swap(pixels)==0);
        gl_display_game(tex,0,2,2);
        assert(gl_display_capture(pixels,1920,1));
        assert(pixels[0]==0xff000000 && pixels[960]==0xff0000ff);
        assert(glGetError()==GL_NO_ERROR);
        gl_display_shutdown();
        assert(!gl_display_active());
    }
    free(pixels);
    puts("OpenGL display tests passed");
}
