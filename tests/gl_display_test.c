// SPDX-License-Identifier: GPL-3.0-or-later
#include "gl_display.h"
#include "ui.h"
#include <glad/gl.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
static int surface;
static void note(const char *key,int value)
{
    printf("%s %d\n",key,value);
    if (key[0]=='E' && key[1]=='G' && value>0) surface=value;
}

static GLenum GLAD_API_PTR simulate_busy(GLsync fence, GLbitfield flags, GLuint64 timeout)
{
    assert(fence && !flags && !timeout);
    return GL_TIMEOUT_EXPIRED;
}

static void check_game_readback(GLuint tex,uint32_t *pixels)
{
    assert(!gl_display_request_game(1920,1080));
    PFNGLCLIENTWAITSYNCPROC wait=glClientWaitSync;
    glClientWaitSync=NULL;
    assert(!gl_display_request_game(480,270));
    glClientWaitSync=wait;
    for (int pass=0;pass<3;pass++) {
        int width=pass ? 1280 : 480,height=pass ? 720 : 270,wide=pass!=1;
        size_t bytes=(size_t)width*height*3;
        unsigned char *rgb=malloc(bytes+1);
        assert(rgb);
        memset(rgb,0x5b,bytes+1);
        gl_display_game(tex,wide,0,0);
        /* Cover the screen with the port's own green pixels. Reading the
         * composited framebuffer instead of the game would fail below. */
        for (int i=0;i<1920*1080;i++) pixels[i]=0xff00ff00;
        gl_display_overlay(pixels,0,0,1920,1080);
        glPixelStorei(GL_PACK_ROW_LENGTH,17);
        assert(gl_display_request_game(width,height));
        assert(!gl_display_request_game(width,height));
        GLint value;
        glGetIntegerv(GL_PACK_ROW_LENGTH,&value);
        assert(value==17);
        glPixelStorei(GL_PACK_ROW_LENGTH,0);
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&value);
        assert(value==0);
        glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING,&value);
        assert(value==0);
        glClientWaitSync=simulate_busy;
        assert(!gl_display_take_game(rgb,width,height));
        assert(rgb[0]==0x5b);
        glClientWaitSync=wait;
        int result=0;
        for (int i=0;i<1500 && !result;i++) {
            result=gl_display_take_game(rgb,width,height);
            if (!result) nanosleep(&(struct timespec){0,1000000},NULL);
        }
        assert(result==1 && rgb[bytes]==0x5b);
        assert(gl_display_take_game(rgb,width,height)==-1);
        for (int x=0;x<width;x++) {
            int black=!wide && (x<width/8 || x>=width-width/8);
            unsigned char *upper=rgb+3*x,*lower=upper+3*width*(height-1);
            assert(!upper[0] && !upper[1] && upper[2]==(black ? 0 : 255));
            assert(!lower[2] && !lower[1] && lower[0]==(black ? 0 : 255));
        }
        uint32_t screen;
        glReadPixels(1,1,1,1,GL_RGBA,GL_UNSIGNED_BYTE,&screen);
        assert(screen==0xff00ff00);
        free(rgb);
    }
    unsigned char small[3]={0};
    assert(gl_display_request_game(480,270));
    gl_display_cancel_game();
    gl_display_cancel_game();
    assert(gl_display_take_game(small,480,270)==-1);
    assert(gl_display_request_game(1280,720));
    assert(gl_display_take_game(small,480,270)==-1);
    assert(glGetError()==GL_NO_ERROR);
}

static void check_picture(GLuint tex,uint32_t *pixels,int h)
{
    const uint32_t source=0xff4a82c3; // RGBA texture bytes
    const uint32_t bgra=0xffc3824a;
    const Picture presets[]={
        {150,100,100},{100,150,100},{100,100,50},{60,80,145},{100,100,100}
    };
    glBindTexture(GL_TEXTURE_2D,tex);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,1,1,0,GL_RGBA,GL_UNSIGNED_BYTE,&source);
    for (unsigned i=0;i<sizeof presets/sizeof *presets;i++) {
        gl_display_picture(presets[i]);
        gl_display_game(tex,0,2,2);
        assert(gl_display_capture(pixels,1920,0));
        uint32_t got=pixels[960];
        assert(pixels[0]==0xff000000 && pixels[1919]==0xff000000);
        pixels[960]=bgra;
        picture_apply(presets[i],pixels,1920,0);
        for (int j=0;j<24;j+=8)
            assert(abs((int)((got>>j)&255)-(int)((pixels[960]>>j)&255))<=1);
        if (i==4) assert(got==bgra);
        else assert(got!=bgra);
        // Port UI must keep the same colors while a filter is active.
        for (int y=0;y<12;y++) for (int x=944;x<976;x++) pixels[1920*y+x]=0xff4080c0;
        gl_display_overlay(pixels,944,0,32,12);
        uint32_t overlay;
        glReadPixels(h*8/9,h-5,1,1,GL_RGBA,GL_UNSIGNED_BYTE,&overlay);
        assert(overlay==0xffc08040);
    }
}
int main(void)
{
    uint32_t *pixels=calloc(1920*1080,4);
    assert(pixels);
    assert(!gl_display_request_game(480,270));
    gl_display_cancel_game();
    for (int h=1440;h<=2160;h+=720) {
        int hz=h==1440 ? 120 : 60;
        assert(gl_display_init(h,hz,note)==hz && surface==h);
        assert(gl_display_refresh()==hz);
        assert(!gl_display_request_game(480,270));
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
        check_game_readback(tex,pixels);
        check_picture(tex,pixels,h);
        assert(glGetError()==GL_NO_ERROR);
        assert(gl_display_request_game(480,270));
        gl_display_shutdown();
        assert(!gl_display_active() && !gl_display_refresh());
    }
    free(pixels);
    puts("OpenGL display tests passed");
}
