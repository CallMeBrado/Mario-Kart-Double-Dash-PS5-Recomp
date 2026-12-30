// SPDX-License-Identifier: GPL-3.0-or-later
#include "gl_display.h"
#include "ui.h"
#include <glad/gl.h>
#include <assert.h>
#include <math.h>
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

static PFNGLTEXSUBIMAGE2DPROC upload;
static unsigned uploads;
static void GLAD_API_PTR count_uploads(GLenum target,GLint level,GLint x,GLint y,
    GLsizei w,GLsizei h,GLenum format,GLenum type,const void *pixels)
{
    ++uploads;
    upload(target,level,x,y,w,h,format,type,pixels);
}

static void check_tags(GLuint tex,uint32_t *pixels,int h)
{
    gl_display_game(tex,1,0,0); // Solid blue across the top quarter.
    upload=glTexSubImage2D;
    uploads=0;
    glTexSubImage2D=count_uploads;
    for (int i=0;i<320*64;i++) pixels[i]=0xff00ff00;
    // Fill the neighboring slot and the unused part of the test slot.
    gl_display_tag(pixels,6,450,90,320,64,255);
    gl_display_tag(pixels,7,810,90,320,64,255);
    assert(uploads==2);
    for (int y=0;y<12;y++) for (int x=0;x<18;x++)
        pixels[y*320+x]=y<3 ? 0xffff0000 : y<9 ? 0x00ff00ff : 0x8000ff00;
    glPixelStorei(GL_UNPACK_ROW_LENGTH,11);
    glPixelStorei(GL_UNPACK_SKIP_ROWS,3);
    glBlendEquationSeparate(GL_FUNC_REVERSE_SUBTRACT,GL_FUNC_SUBTRACT);
    glBlendFuncSeparate(GL_ZERO,GL_ONE,GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
    gl_display_tag(pixels,7,21,51,18,12,128);
    gl_display_tag(pixels,7,90,51,18,12,255);
    gl_display_tag(pixels,7,90,51,18,12,0);
    gl_display_tag(pixels,8,90,51,18,12,255);
    assert(uploads==3);
    GLint v[4];
    glGetIntegerv(GL_VIEWPORT,v);
    assert(!v[0] && !v[1] && v[2]==h*16/9 && v[3]==h && !glIsEnabled(GL_BLEND));
    glGetIntegerv(GL_BLEND_EQUATION_RGB,v);
    assert(v[0]==GL_FUNC_REVERSE_SUBTRACT);
    glGetIntegerv(GL_BLEND_SRC_ALPHA,v);
    assert(v[0]==GL_SRC_ALPHA);
    glGetIntegerv(GL_UNPACK_ROW_LENGTH,v);
    assert(v[0]==11);
    glGetIntegerv(GL_UNPACK_SKIP_ROWS,v);
    assert(v[0]==3);
    glBlendEquation(GL_FUNC_ADD);
    glBlendFunc(GL_ONE,GL_ZERO);
    glPixelStorei(GL_UNPACK_ROW_LENGTH,0);
    glPixelStorei(GL_UNPACK_SKIP_ROWS,0);
    glTexSubImage2D=upload;
    // The four corners border unused green texels on the right and bottom.
    // Check top-down orientation, channel order and both sources of alpha.
    uint32_t pixel;
    for (int side=0;side<2;side++) {
        int x=side ? 39*h/1080-1 : 21*h/1080;
        glReadPixels(x,h-1-51*h/1080,1,1,GL_RGBA,GL_UNSIGNED_BYTE,&pixel);
        assert(pixel==0xff7f0080);
        glReadPixels(x,h-1-57*h/1080,1,1,GL_RGBA,GL_UNSIGNED_BYTE,&pixel);
        assert(pixel==0xffff0000);
        glReadPixels(x,h-63*h/1080,1,1,GL_RGBA,GL_UNSIGNED_BYTE,&pixel);
        assert(pixel==0xffbf4000);
    }
    glReadPixels(90*h/1080,h-1-51*h/1080,1,1,GL_RGBA,GL_UNSIGNED_BYTE,&pixel);
    assert(pixel==0xff0000ff && glGetError()==GL_NO_ERROR);
}

static void check_tag_depth(GLuint tex,uint32_t *pixels,int h)
{
    const float depth[8][16]={[1][3]=.75f,[3][1]=.875f,[3][3]=.5f,[7][15]=1.f};
    const float probes[16][4]={
        {3.5f/16,3.5f/8,.5f,2.f/16}, // Center, left and down pass.
        {3.5f/16,3.5f/8,.7f,2.f/16}, // Only left and down pass.
        {3.5f/16,3.5f/8,.5f,0},
        {1,1,0,0}, {0,0,.5f,0}, {NAN,1,.5f,0}, {1,1,.5f,INFINITY},
        {1,1,1,2.f/16}, // Exactly three samples clamp to the top-right corner.
        [8+4]={3.5f/16,3.5f/8,.5f,0} // Only the head clears the wall.
    };
    GLuint z,fbo,vao,sampler;
    glGenTextures(1,&z);
    glBindTexture(GL_TEXTURE_2D,z);
    glTexImage2D(GL_TEXTURE_2D,0,GL_DEPTH_COMPONENT32F,16,8,0,GL_DEPTH_COMPONENT,GL_FLOAT,depth);
    glGenFramebuffers(1,&fbo);
    glBindFramebuffer(GL_FRAMEBUFFER,fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,z,0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    assert(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE);
    glGenVertexArrays(1,&vao);
    glBindVertexArray(vao);
    glGenSamplers(1,&sampler);
    glBindSampler(0,sampler);
    glBindTexture(GL_TEXTURE_2D,tex);
    glActiveTexture(GL_TEXTURE1);
    glEnable(GL_CLIP_DISTANCE4);
    glEnable(GL_CLIP_DISTANCE5);
    glColorMask(GL_FALSE,GL_FALSE,GL_FALSE,GL_TRUE);
    PFNGLREADPIXELSPROC read=glReadPixels;
    glReadPixels=NULL; // No readback in the normal draw path.
    gl_display_tag_depth(z,probes);
    GLint v;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&v);
    assert((GLuint)v==fbo);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING,&v);
    assert((GLuint)v==vao);
    glGetIntegerv(GL_ACTIVE_TEXTURE,&v);
    assert(v==GL_TEXTURE1 && glIsEnabled(GL_CLIP_DISTANCE4) && glIsEnabled(GL_CLIP_DISTANCE5));
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_SAMPLER_BINDING,&v);
    assert((GLuint)v==sampler);
    glGetIntegerv(GL_TEXTURE_BINDING_2D,&v);
    assert((GLuint)v==tex);
    glClearDepth(0.);
    glClear(GL_DEPTH_BUFFER_BIT); // The visibility result must survive this.
    glClearDepth(1.);
    gl_display_game(tex,1,0,0);
    for (int i=0;i<320*16;i++) pixels[i]=0xffff0000;
    gl_display_tag(pixels,0,60,30,16,16,255);
    gl_display_tag(pixels,1,90,30,16,16,255);
    glReadPixels=read;
    glPixelStorei(GL_PACK_SKIP_ROWS,5);
    assert(gl_display_tag_mask()==0x95);
    glGetIntegerv(GL_PACK_SKIP_ROWS,&v);
    assert(v==5);
    glPixelStorei(GL_PACK_SKIP_ROWS,0);
    uint32_t pixel;
    glReadPixels(66*h/1080,h-1-36*h/1080,1,1,GL_RGBA,GL_UNSIGNED_BYTE,&pixel);
    assert(pixel==0xff0000ff);
    glReadPixels(96*h/1080,h-1-36*h/1080,1,1,GL_RGBA,GL_UNSIGNED_BYTE,&pixel);
    assert(pixel==0xffff0000);
    gl_display_tag_depth(z,probes);
    assert(!gl_display_tag_mask());
    gl_display_tag_depth(0,NULL);
    assert(gl_display_tag_mask()==255 && glGetError()==GL_NO_ERROR);
    glDeleteSamplers(1,&sampler);
    glDeleteVertexArrays(1,&vao);
    glDeleteFramebuffers(1,&fbo);
    glDeleteTextures(1,&z);
}

static PFNGLREADPIXELSPROC slow_read;
static int slow_reads;
static void GLAD_API_PTR count_read(GLint x,GLint y,GLsizei w,GLsizei h,GLenum f,GLenum t,void *p)
{
    ++slow_reads;
    slow_read(x,y,w,h,f,t,p);
}

static void check_game_readback(GLuint tex,uint32_t *pixels)
{
    GLint major,minor;
    glGetIntegerv(GL_MAJOR_VERSION,&major);
    glGetIntegerv(GL_MINOR_VERSION,&minor);
    const int compute=major*10+minor>=43;
    printf("Game pictures use %s\n",compute ? "a compute shader" : "glReadPixels");
    assert(!gl_display_request_game(1920,1080));
    PFNGLCLIENTWAITSYNCPROC wait=glClientWaitSync;
    glClientWaitSync=NULL;
    assert(!gl_display_request_game(480,270));
    glClientWaitSync=wait;
    for (int pass=0;pass<3;pass++) {
        int width=pass==2 ? 1280 : 480,height=pass==2 ? 720 : 270,wide=pass!=1;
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
        /* glReadPixels stalls the display thread on the PS5. */
        slow_reads=0;
        slow_read=glReadPixels;
        glReadPixels=count_read;
        assert(gl_display_request_game(width,height));
        glReadPixels=slow_read;
        assert(slow_reads==!compute);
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
    assert(!gl_display_request_game(1280,270));
    assert(gl_display_request_game(480,270));
    assert(!gl_display_request_game(1280,720));
    assert(gl_display_take_game(small,479,270)==-1);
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
static void check_sample_storage(void)
{
    GLuint t;
    glGenTextures(1,&t);
    glBindTexture(GL_TEXTURE_2D,t);
    assert(!gl_display_sample_storage(3,3,2,0));
    assert(!gl_display_sample_storage(0,3,2,0));
    assert(!gl_display_sample_storage(1,0,2,0));
    if (gl_display_sample_storage(2,3,2,0)) {
        const uint32_t pixels[]={1,2,3,4,5,6,7};
        uint32_t copy[7]={0};
        glTexSubImage2D(GL_TEXTURE_2D,0,0,0,3,2,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
        glTexSubImage2D(GL_TEXTURE_2D,1,0,0,1,1,GL_RGBA,GL_UNSIGNED_BYTE,pixels+6);
        glGetTexImage(GL_TEXTURE_2D,0,GL_RGBA,GL_UNSIGNED_BYTE,copy);
        glGetTexImage(GL_TEXTURE_2D,1,GL_RGBA,GL_UNSIGNED_BYTE,copy+6);
        assert(!memcmp(pixels,copy,sizeof pixels));
    }
    glDeleteTextures(1,&t);
    assert(glGetError()==GL_NO_ERROR);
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
        check_sample_storage();
        assert(!gl_display_request_game(480,270));
        GLuint tex=0;
        glGenTextures(1,&tex);
        glBindTexture(GL_TEXTURE_2D,tex);
        // GX uses alpha as render data. Zero-alpha game pixels must still
        // show their RGB on the display and in the exported screenshot.
        const uint32_t rows[]={0x000000ff,0xff0000ff,0xffff0000,0x00ff0000};
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,2,2,0,GL_RGBA,GL_UNSIGNED_BYTE,rows);
        check_tag_depth(tex,pixels,h);
        gl_display_game(tex,1,0,0);
        assert(gl_display_capture(pixels,1920,0));
        assert(pixels[0]==0xff0000ff && pixels[1920*1080-1]==0xffff0000);
        assert(pixels[1919]==0xff0000ff && pixels[1920*1079]==0xffff0000);
        for (int j=0;j<1920*1080;j++) assert((pixels[j]>>24)==255);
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
        check_tags(tex,pixels,h);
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
