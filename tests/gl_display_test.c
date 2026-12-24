// SPDX-License-Identifier: GPL-3.0-or-later
#include "gl_display.h"
#include "ui.h"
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
        int hz=h==1440 ? 120 : 60;
        assert(gl_display_init(h,hz,note)==hz && surface==h);
        assert(gl_display_refresh()==hz);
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
        // An unchanged panel must still be drawn over a new scene.
        gl_display_game(tex,1,0,0);
        gl_display_overlay(pixels,24,0,100,24);
        glReadPixels(60,h-6,1,1,GL_RGBA,GL_UNSIGNED_BYTE,&pixel);
        assert(pixel==0xff00ff00);
        // Update just the middle rows and check the two unchanged bands.
        for (int i=1920*8;i<1920*16;i++) pixels[i]=0xffffffff;
        gl_display_overlay(pixels,24,0,100,24);
        for (int y=4;y<24;y+=8) {
            glReadPixels(60,h-1-y*h/1080,1,1,GL_RGBA,GL_UNSIGNED_BYTE,&pixel);
            assert(pixel==(y==12 ? 0xffffffff : 0xff00ff00));
        }
        // Read the composited framebuffer. The game's capture texture
        // intentionally excludes the port's HUD.
        gl_display_game(tex,1,0,0);
        Ui ui;
        ui_init(&ui,NULL);
        ui.show_debug=1;
        UiStats stats={.gx_fps=60,.interpolated_fps=60,.layout=FRAME_WIDE};
        UiPanels hud=ui_draw(&ui,pixels,1920,&stats);
        assert(hud.count==2);
        for (int i=0;i<hud.count;++i) {
            UiRect r=hud.rects[i];
            gl_display_overlay(pixels,r.x,r.y,r.w,r.h);
        }
        for (int side=0;side<2;++side) {
            int edge=side ? h*16/9-1 : 0, step=side ? -1 : 1;
            int y=h-1-16*h/1080;
            glReadPixels(edge+step*6*h/1080,y,1,1,GL_RGBA,GL_UNSIGNED_BYTE,&pixel);
            assert(pixel==0xffff0000);
            glReadPixels(edge+step*15*h/1080,y,1,1,GL_RGBA,GL_UNSIGNED_BYTE,&pixel);
            assert(pixel==0xff101010);
            glReadPixels(edge+step*80*h/1080,h-1-36*h/1080,1,1,GL_RGBA,GL_UNSIGNED_BYTE,&pixel);
            assert(pixel==0xffff0000);
        }
        assert(gl_display_swap(pixels)==0);
        gl_display_game(tex,0,2,2);
        assert(gl_display_capture(pixels,1920,1));
        assert(pixels[0]==0xff000000 && pixels[960]==0xff0000ff);
        assert(glGetError()==GL_NO_ERROR);
        gl_display_shutdown();
        assert(!gl_display_active() && !gl_display_refresh());
    }
    free(pixels);
    puts("OpenGL display tests passed");
}
