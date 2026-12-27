// SPDX-License-Identifier: GPL-3.0-or-later
#include "gl_display.h"
#include "reports.h"
#include <glad/gl.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#ifdef __PROSPERO__
#include <ps5_opengl_display_modes.h>
#endif
#include <stdlib.h>
#include <string.h>

enum { UI_W=1920, UI_H=1080, TAG_W=320, TAG_H=64, TAG_SEATS=8 };
typedef struct {
    uint32_t copy[TAG_SEATS][TAG_H][TAG_W];
    uint32_t premult[TAG_H][TAG_W];
} TagAtlas;
typedef struct {
    GLuint fbo,color,buffer;
    GLsync fence;
    int width,height,pending;
} GameReadback;

static struct {
    EGLDisplay display;
    EGLSurface surface;
    EGLContext context;
    int width,height,hz,ready,game,wide,aa,sharp;
    GLuint program,vao,ui,scene,linear,read_fbo,read_tex;
    GLuint tag_program,tag_texture;
    GLint tag_rect;
    TagAtlas *tags;
    struct {
        GLuint program,fbo,texture;
        GLint probes,seat;
        int active;
    } visibility;
    void (GLAD_API_PTR *storage)(GLenum,GLsizei,GLenum,GLsizei,GLsizei);
    GLint mode,filter,picture;
    PictureFactors factors;
    int picture_dirty;
    GameReadback readback;
    struct {
        GLuint program;
        int tried;
        void (GLAD_API_PTR *dispatch)(GLuint,GLuint,GLuint);
        void (GLAD_API_PTR *barrier)(GLbitfield);
    } copy;
    uint32_t *scratch,*ui_copy;
    void (*record)(const char *,int);
} g;

static const char vertex[] =
    "#version 330 core\n"
    "out vec2 uv; void main(){"
    "vec2 a=vec2((gl_VertexID<<1)&2,gl_VertexID&2);"
    "uv=a; gl_Position=vec4(2.*a-1.,0.,1.);}";

/* Keep the edge test and sharpness bound in sync with guest/post.h.
 * mode 1 is a top-down BGRA overlay stored as RGBA bytes. mode 2 is
 * a top-down game capture for existing 1080p local diagnostics. */
static const char fragment[] =
    "#version 330 core\n"
    "in vec2 uv; out vec4 color; uniform sampler2D img;"
    "uniform int mode; uniform vec2 filters; uniform vec3 picture;"
    "float delta(vec3 a,vec3 b){return abs(dot(a-b,vec3(1,2,1)));}"
    "void main(){"
    "vec2 p=vec2(uv.x,mode==0?uv.y:1.-uv.y);"
    "vec3 c=texture(img,p).rgb;"
    "if(mode==1){color=vec4(c.bgr,1);return;}"
    "if(filters.x+filters.y>0.){"
    "vec2 d=1./vec2(textureSize(img,0));"
    "vec3 l=texture(img,p-vec2(d.x,0)).rgb,r=texture(img,p+vec2(d.x,0)).rgb;"
    "vec3 b=texture(img,p-vec2(0,d.y)).rgb,t=texture(img,p+vec2(0,d.y)).rgb;"
    "vec3 avg=(l+r+b+t)*0.25;"
    "float edge=min(max(delta(c,l),delta(c,r)),max(delta(c,b),delta(c,t)));"
    "if(filters.x>0. && edge>(filters.x==1.?168.:96.)/255.)"
    "c=mix(c,avg,filters.x*.25);"
    "else c+=clamp(c-avg,-32./255.,32./255.)*(filters.y*.25);"
    "}"
    /* Match src/picture.h. Preserve the original path at neutral and
     * apply the adjustment after edge filtering, before port overlays. */
    "if(any(notEqual(picture,vec3(0.)))){"
    "c=clamp(c,0.,1.);"
    "float y=dot(c,vec3(.2126,.7152,.0722));"
    "c=clamp(c+(c-y)*picture.z,0.,1.);"
    "c+=picture.y*(2.*c-1.)*c*(1.-c);"
    "c+=picture.x*c*(1.-c);"
    "}"
    "color=vec4(mode==2?c.bgr:c,1);}";

/* One fragment per seat, directly from the EFB before the game clears it.
 * Work in texels so the vertical and horizontal samples have equal radii. */
static const char depth_fragment[] =
    "#version 330 core\n"
    "uniform sampler2D img; uniform vec4 probes[16]; out float visible;"
    "int passAt(vec2 pos,ivec2 size,float z){"
    "ivec2 q=ivec2(clamp(pos,vec2(0.),vec2(size)-1.));"
    "return int(texelFetch(img,q,0).r>=z);}"
    "bool exposed(vec4 p){"
    "if(any(isnan(p))||any(isinf(p))||p.z<=0.||p.z>1.||p.w<0.)return false;"
    "ivec2 size=textureSize(img,0);"
    "vec2 center=clamp(p.xy,0.,1.)*vec2(size);"
    "vec2 r=vec2(min(p.w,1.)*float(size.x),0.);"
    "int count=passAt(center,size,p.z)+passAt(center-r,size,p.z)+passAt(center+r,size,p.z)"
    "+passAt(center-r.yx,size,p.z)+passAt(center+r.yx,size,p.z);"
    "return count>=3;}"
    "void main(){int seat=int(gl_FragCoord.x);"
    "visible=float(exposed(probes[seat])||exposed(probes[seat+8]));}";

/* Collapse an occluded label before rasterization. No frame readback. */
static const char tag_vertex[] =
    "#version 330 core\n"
    "uniform sampler2D visibility; uniform int seat; out vec2 uv;"
    "void main(){"
    "uv=vec2((gl_VertexID<<1)&2,gl_VertexID&2);"
    "gl_Position=vec4(2.*uv-1.,0.,1.);"
    "if(seat>=0 && texelFetch(visibility,ivec2(seat,0),0).r<.5)"
    "gl_Position=vec4(2.,2.,0.,1.);}";

/* Restrict linear filtering to texel centers inside the occupied portion
 * of this seat's slot. Adjacent slots and stale text must never bleed in. */
static const char tag_fragment[] =
    "#version 330 core\n"
    "in vec2 uv; out vec4 color; uniform sampler2D img; uniform vec4 tag;"
    "void main(){"
    "vec2 p=clamp(vec2(uv.x,1.-uv.y)*tag.xy,vec2(.5),tag.xy-.5);"
    "p.y+=tag.z;"
    "color=texture(img,p/vec2(textureSize(img,0))).bgra*tag.w;}";

static int link_program(GLuint *out,const char *vs,const char *fs)
{
    *out=glCreateProgram();
    const char *code[]={vs,fs};
    GLint ok=0;
    for (int i=0;i<2;++i) {
        GLuint sh=glCreateShader(i ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER);
        glShaderSource(sh,1,&code[i],NULL);
        glCompileShader(sh);
        glGetShaderiv(sh,GL_COMPILE_STATUS,&ok);
        if (!ok) {
            char info[512]={0};
            glGetShaderInfoLog(sh,sizeof info,NULL,info);
            g.record(info,i);
            glDeleteShader(sh);
            return 0;
        }
        glAttachShader(*out,sh);
        glDeleteShader(sh);
    }
    glLinkProgram(*out);
    glGetProgramiv(*out,GL_LINK_STATUS,&ok);
    return ok;
}

static void panel_storage(int width,int height,const uint32_t *initial)
{
    if (gl_display_sample_storage(1,width,height,0)) {
        if (initial)
            glTexSubImage2D(GL_TEXTURE_2D,0,0,0,width,height,GL_RGBA,GL_UNSIGNED_BYTE,initial);
    } else glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,width,height,0,GL_RGBA,GL_UNSIGNED_BYTE,initial);
}

static int program(void)
{
    if (!link_program(&g.program,vertex,fragment) ||
        !link_program(&g.tag_program,tag_vertex,tag_fragment) ||
        !link_program(&g.visibility.program,vertex,depth_fragment)) return 0;
    g.visibility.probes=glGetUniformLocation(g.visibility.program,"probes[0]");
    g.visibility.seat=glGetUniformLocation(g.tag_program,"seat");
    glUseProgram(g.tag_program);
    glUniform1i(glGetUniformLocation(g.tag_program,"visibility"),1);
    glUseProgram(0);
    glGenTextures(1,&g.visibility.texture);
    glBindTexture(GL_TEXTURE_2D,g.visibility.texture);
    glTexImage2D(GL_TEXTURE_2D,0,GL_R8,TAG_SEATS,1,0,GL_RED,GL_UNSIGNED_BYTE,NULL);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    glGenFramebuffers(1,&g.visibility.fbo);
    glBindFramebuffer(GL_FRAMEBUFFER,g.visibility.fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,g.visibility.texture,0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE) return 0;
    glBindFramebuffer(GL_FRAMEBUFFER,0);
    g.tag_rect=glGetUniformLocation(g.tag_program,"tag");
    g.tags=calloc(1,sizeof *g.tags);
    if (g.tags) {
        glGenTextures(1,&g.tag_texture);
        glBindTexture(GL_TEXTURE_2D,g.tag_texture);
        panel_storage(TAG_W,TAG_H*TAG_SEATS,&g.tags->copy[0][0][0]);
    }
    g.mode=glGetUniformLocation(g.program,"mode");
    g.filter=glGetUniformLocation(g.program,"filters");
    g.picture=glGetUniformLocation(g.program,"picture");
    glGenVertexArrays(1,&g.vao);
    glGenSamplers(1,&g.linear);
    glSamplerParameteri(g.linear,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    glSamplerParameteri(g.linear,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glSamplerParameteri(g.linear,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glSamplerParameteri(g.linear,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    glGenTextures(1,&g.ui);
    glBindTexture(GL_TEXTURE_2D,g.ui);
    g.ui_copy=calloc(UI_W*UI_H,sizeof *g.ui_copy);
    panel_storage(UI_W,UI_H,g.ui_copy);
    return glGetError()==GL_NO_ERROR;
}

void gl_display_shutdown(void)
{
    gl_display_cancel_game();
    if (g.display!=EGL_NO_DISPLAY) {
        eglMakeCurrent(g.display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
        if (g.context!=EGL_NO_CONTEXT) eglDestroyContext(g.display,g.context);
        if (g.surface!=EGL_NO_SURFACE) eglDestroySurface(g.display,g.surface);
        eglTerminate(g.display);
    }
    free(g.scratch);
    free(g.ui_copy);
    free(g.tags);
    memset(&g,0,sizeof g);
}

int gl_display_init(int height,int cap,void (*log)(const char *,int))
{
    EGLint w=height>=2160 ? 3840 : height>=1440 ? 2560 : UI_W;
    EGLint h=w*9/16,hz=cap>=120 ? 120 : 60;
    const EGLint attrs[]={
#ifdef __PROSPERO__
        EGL_SURFACE_TYPE,EGL_WINDOW_BIT,
#else
        EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,
#endif
        EGL_RENDERABLE_TYPE,EGL_OPENGL_BIT,EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,
        EGL_BLUE_SIZE,8,EGL_ALPHA_SIZE,8,EGL_NONE};
    const EGLint profile[]={EGL_CONTEXT_MAJOR_VERSION_KHR,3,EGL_CONTEXT_MINOR_VERSION_KHR,3,
        EGL_CONTEXT_OPENGL_PROFILE_MASK_KHR,EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT_KHR,EGL_NONE};
    EGLConfig config;
    EGLint count=0;
    g.record=log;
    log("OpenGL requested height",h);
    g.display=eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (g.display==EGL_NO_DISPLAY) goto error;
#ifdef __PROSPERO__
    if (!eglSetDisplayModePS5(g.display,w,h) || !eglSetDisplayRefreshPS5(g.display,hz)) goto error;
#endif
    if (!eglInitialize(g.display,NULL,NULL) || !eglBindAPI(EGL_OPENGL_API) ||
        !eglChooseConfig(g.display,attrs,&config,1,&count) || count!=1) goto error;
    log("EGL initialized",0);
#ifdef __PROSPERO__
    g.surface=eglCreateWindowSurface(g.display,config,(EGLNativeWindowType)0,NULL);
#else
    const EGLint size[]={EGL_WIDTH,w,EGL_HEIGHT,h,EGL_NONE};
    g.surface=eglCreatePbufferSurface(g.display,config,size);
#endif
    if (g.surface==EGL_NO_SURFACE) goto error;
    g.context=eglCreateContext(g.display,config,EGL_NO_CONTEXT,profile);
    if (g.context==EGL_NO_CONTEXT || !eglMakeCurrent(g.display,g.surface,g.surface,g.context) ||
        !eglQuerySurface(g.display,g.surface,EGL_WIDTH,&g.width) ||
        !eglQuerySurface(g.display,g.surface,EGL_HEIGHT,&g.height)) goto error;
    log("EGL surface width",g.width);
    log("EGL surface height",g.height);
    if (!gladLoadGL((GLADloadfunc)eglGetProcAddress) || !GLAD_GL_VERSION_3_3) goto error;
    log((const char *)glGetString(GL_RENDERER),0);
    log((const char *)glGetString(GL_VERSION),0);
    GLint major=0,minor=0;
    glGetIntegerv(GL_MAJOR_VERSION,&major);
    glGetIntegerv(GL_MINOR_VERSION,&minor);
    if (major>4 || (major==4 && minor>=2))
        g.storage=(void (GLAD_API_PTR *)(GLenum,GLsizei,GLenum,GLsizei,GLsizei))
                  eglGetProcAddress("glTexStorage2D");
    if (!program()) goto error;
    glClearColor(0,0,0,1);
    glClear(GL_COLOR_BUFFER_BIT);
    if (!eglSwapInterval(g.display,1) || !eglSwapBuffers(g.display,g.surface)) goto error;
#ifdef __PROSPERO__
    if (!eglGetDisplayModePS5(g.display,&w,&h,&hz)) goto error;
#endif
    log("OpenGL scanout width",w);
    log("OpenGL scanout height",h);
    log("OpenGL refresh",hz);
    g.hz=hz;
    g.ready=1;
    return hz;
error:
    log("EGL/GL initialization failed",eglGetError());
    gl_display_shutdown();
    return 0;
}

int gl_display_active(void) { return g.ready; }

#ifdef __PROSPERO__
/* Mesa normally requests renderable storage even for textures that the
 * game only samples. Restrict this hint to the exact immutable allocation
 * on the calling thread. Other GL resources retain the normal layout. */
static _Thread_local struct { unsigned levels, width, height; } sampled;
int mkdd_sampled_image(unsigned levels,unsigned width,unsigned height)
{
    return levels && sampled.levels==levels && sampled.width==width && sampled.height==height;
}
#endif

int gl_display_sample_storage(int levels,int width,int height,int bc7)
{
    if (!g.storage || width<1 || height<1 || levels<1 || levels>31 ||
        !((width|height)>>(levels-1))) return 0;
#ifdef __PROSPERO__
    sampled.width=width;
    sampled.height=height;
    sampled.levels=levels;
#endif
    g.storage(GL_TEXTURE_2D,levels,bc7 ? 0x8e8c /* RGBA BPTC UNORM */ : GL_RGBA8,width,height);
#ifdef __PROSPERO__
    sampled.levels=0;
#endif
    return 1;
}
int gl_display_refresh(void) { return g.ready ? g.hz : 0; }

static void begin(GLuint texture, int mode)
{
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glDisable(GL_COLOR_LOGIC_OP);
    glDisable(GL_CLIP_DISTANCE0+4);
    glDisable(GL_CLIP_DISTANCE0+5);
    glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
    glBindVertexArray(g.vao);
    glUseProgram(g.program);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D,texture);
    glBindSampler(0,g.linear);
    glUniform1i(g.mode,mode);
    glUniform2f(g.filter,(float)g.aa,(float)g.sharp);
}

void gl_display_picture(Picture picture)
{
    PictureFactors f=picture_factors(picture);
    if (f.brightness!=g.factors.brightness || f.contrast!=g.factors.contrast ||
        f.saturation!=g.factors.saturation) {
        g.factors=f;
        g.picture_dirty=1;
    }
}

static void scene(int width,int height,int capture)
{
    begin(g.scene,capture ? 2 : 0);
    if (g.picture_dirty) {
        glUniform3f(g.picture,g.factors.brightness,g.factors.contrast,g.factors.saturation);
        g.picture_dirty=0;
    }
    int dx=g.wide ? 0 : width/8;
    if (dx) {
        glClearColor(0,0,0,1);
        glClear(GL_COLOR_BUFFER_BIT);
    }
    glViewport(dx,0,width-2*dx,height);
    glDrawArrays(GL_TRIANGLES,0,3);
    glBindSampler(0,0);
}

void gl_display_game(unsigned tex,int wide,int aa,int sharp)
{
    g.game=1;
    g.scene=tex;
    g.wide=wide;
    g.aa=aa;
    g.sharp=sharp;
    glBindFramebuffer(GL_FRAMEBUFFER,0);
    scene(g.width,g.height,0);
}

void gl_display_overlay(const uint32_t *pixels,int x,int y,int w,int h)
{
    if (!g.ready || !g.game) return;
    glBindFramebuffer(GL_FRAMEBUFFER,0);
    begin(g.ui,1);
    // Updating the texture after sampling it can serialize the driver.
    // Counters are redrawn every refresh, but usually change only twice
    // per second. Keep a CPU mirror so overlapping panels also stay valid.
    int first=y,last=y+h;
    if (g.ui_copy) {
        while (first<last && !memcmp(g.ui_copy+first*UI_W+x,pixels+first*UI_W+x,w*4)) ++first;
        while (first<last && !memcmp(g.ui_copy+(last-1)*UI_W+x,pixels+(last-1)*UI_W+x,w*4)) --last;
        for (int i=first;i<last;++i) memcpy(g.ui_copy+i*UI_W+x,pixels+i*UI_W+x,w*4);
    }
    if (first<last) {
        glBindBuffer(GL_PIXEL_UNPACK_BUFFER,0);
        glPixelStorei(GL_UNPACK_ROW_LENGTH,UI_W);
        glTexSubImage2D(GL_TEXTURE_2D,0,x,first,w,last-first,GL_RGBA,GL_UNSIGNED_BYTE,pixels+first*UI_W+x);
    }
    glPixelStorei(GL_UNPACK_ROW_LENGTH,0);
    glViewport(0,0,g.width,g.height);
    glEnable(GL_SCISSOR_TEST);
    int x0=x*g.width/UI_W,x1=(x+w)*g.width/UI_W;
    int y0=y*g.height/UI_H,y1=(y+h)*g.height/UI_H;
    glScissor(x0,g.height-y1,x1-x0,y1-y0);
    glDrawArrays(GL_TRIANGLES,0,3);
    glDisable(GL_SCISSOR_TEST);
    glBindSampler(0,0);
}

void gl_display_tag_depth(unsigned depth_tex,const float probes[16][4])
{
    g.visibility.active=0;
    if (!g.ready || !probes || !depth_tex) return;

    /* GX still owns the context at present. In particular its vertex array,
     * clip distances and color mask must survive the visibility pass. */
    static const GLenum caps[]={GL_SCISSOR_TEST,GL_DEPTH_TEST,GL_CULL_FACE,GL_BLEND,
                                GL_COLOR_LOGIC_OP,GL_CLIP_DISTANCE4,GL_CLIP_DISTANCE5};
    enum { N=sizeof caps/sizeof *caps };
    GLboolean enabled[N],color[4];
    GLint fbo,viewport[4],shader,vao,active,texture,sampler;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&fbo);
    glGetIntegerv(GL_VIEWPORT,viewport);
    glGetIntegerv(GL_CURRENT_PROGRAM,&shader);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING,&vao);
    glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D,&texture);
    glGetIntegerv(GL_SAMPLER_BINDING,&sampler);
    glGetBooleanv(GL_COLOR_WRITEMASK,color);
    for (int i=0;i<N;i++) {
        enabled[i]=glIsEnabled(caps[i]);
        if (enabled[i]) glDisable(caps[i]);
    }
    glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER,g.visibility.fbo);
    glViewport(0,0,TAG_SEATS,1);
    glUseProgram(g.visibility.program);
    glBindVertexArray(g.vao);
    glBindTexture(GL_TEXTURE_2D,depth_tex);
    glBindSampler(0,g.linear);
    glUniform4fv(g.visibility.probes,TAG_SEATS*2,probes[0]);
    glDrawArrays(GL_TRIANGLES,0,3);
    g.visibility.active=1;

    glBindSampler(0,sampler);
    glBindTexture(GL_TEXTURE_2D,texture);
    glActiveTexture(active);
    glBindVertexArray(vao);
    glUseProgram(shader);
    glViewport(viewport[0],viewport[1],viewport[2],viewport[3]);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER,fbo);
    glColorMask(color[0],color[1],color[2],color[3]);
    for (int i=0;i<N;i++) if (enabled[i]) glEnable(caps[i]);
}

unsigned gl_display_tag_mask(void)
{
    if (!g.visibility.active) return 255;
    GLint fbo,pack,row,skip_x,skip_y;
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&fbo);
    glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING,&pack);
    glGetIntegerv(GL_PACK_ROW_LENGTH,&row);
    glGetIntegerv(GL_PACK_SKIP_PIXELS,&skip_x);
    glGetIntegerv(GL_PACK_SKIP_ROWS,&skip_y);
    glBindFramebuffer(GL_READ_FRAMEBUFFER,g.visibility.fbo);
    glBindBuffer(GL_PIXEL_PACK_BUFFER,0);
    glPixelStorei(GL_PACK_ROW_LENGTH,0);
    glPixelStorei(GL_PACK_SKIP_PIXELS,0);
    glPixelStorei(GL_PACK_SKIP_ROWS,0);
    uint8_t pixels[TAG_SEATS]={0};
    glReadPixels(0,0,TAG_SEATS,1,GL_RED,GL_UNSIGNED_BYTE,pixels);
    glPixelStorei(GL_PACK_ROW_LENGTH,row);
    glPixelStorei(GL_PACK_SKIP_PIXELS,skip_x);
    glPixelStorei(GL_PACK_SKIP_ROWS,skip_y);
    glBindBuffer(GL_PIXEL_PACK_BUFFER,pack);
    glBindFramebuffer(GL_READ_FRAMEBUFFER,fbo);
    unsigned mask=0;
    for (int i=0;i<TAG_SEATS;i++) if (pixels[i]) mask|=1u<<i;
    return mask;
}

static void upload_tag(const uint32_t *pixels,unsigned seat,int w,int h)
{
    TagAtlas *a=g.tags;
    int y=0;
    while (y<h && !memcmp(a->copy[seat][y],pixels+y*TAG_W,w*4)) ++y;
    if (y==h) return;

    /* Premultiply once when the name changes, before linear sampling, to
     * keep colored edges clean against fully transparent padding. */
    int first=y;
    for (;y<h;++y) {
        memcpy(a->copy[seat][y],pixels+y*TAG_W,w*4);
        const uint8_t *src=(const uint8_t *)(pixels+y*TAG_W);
        uint8_t *dst=(uint8_t *)a->premult[y];
        for (int i=0;i<w*4;i+=4) {
            unsigned alpha=src[i+3];
            for (int c=0;c<3;++c) dst[i+c]=(src[i+c]*alpha+127)/255;
            dst[i+3]=alpha;
        }
    }
    GLint unpack,row,skip_x,skip_y;
    glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING,&unpack);
    glGetIntegerv(GL_UNPACK_ROW_LENGTH,&row);
    glGetIntegerv(GL_UNPACK_SKIP_PIXELS,&skip_x);
    glGetIntegerv(GL_UNPACK_SKIP_ROWS,&skip_y);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER,0);
    glPixelStorei(GL_UNPACK_ROW_LENGTH,TAG_W);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS,0);
    glPixelStorei(GL_UNPACK_SKIP_ROWS,0);
    glTexSubImage2D(GL_TEXTURE_2D,0,0,seat*TAG_H+first,w,h-first,GL_RGBA,GL_UNSIGNED_BYTE,a->premult[first]);
    glPixelStorei(GL_UNPACK_ROW_LENGTH,row);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS,skip_x);
    glPixelStorei(GL_UNPACK_SKIP_ROWS,skip_y);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER,unpack);
}

void gl_display_tag(const uint32_t *pixels,unsigned seat,int x,int y,int w,int h,int opacity)
{
    if (!g.ready || !g.game || !g.tags || !pixels || seat>=TAG_SEATS || opacity<=0 ||
        w<=0 || w>TAG_W || h<=0 || h>TAG_H || x<0 || x>UI_W-w || y<0 || y>UI_H-h) return;
    if (opacity>255) opacity=255;

    /* The display pass already owns the default framebuffer and VAO. Keep
     * its bindings, viewport and the GX renderer's blend factors intact. */
    GLint viewport[4],active,texture,sampler,shader,eq_rgb,eq_a,src_rgb,src_a,dst_rgb,dst_a;
    GLboolean blend=glIsEnabled(GL_BLEND);
    glGetIntegerv(GL_VIEWPORT,viewport);
    glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D,&texture);
    glGetIntegerv(GL_SAMPLER_BINDING,&sampler);
    glGetIntegerv(GL_CURRENT_PROGRAM,&shader);
    glGetIntegerv(GL_BLEND_EQUATION_RGB,&eq_rgb);
    glGetIntegerv(GL_BLEND_EQUATION_ALPHA,&eq_a);
    glGetIntegerv(GL_BLEND_SRC_RGB,&src_rgb);
    glGetIntegerv(GL_BLEND_SRC_ALPHA,&src_a);
    glGetIntegerv(GL_BLEND_DST_RGB,&dst_rgb);
    glGetIntegerv(GL_BLEND_DST_ALPHA,&dst_a);

    glBindTexture(GL_TEXTURE_2D,g.tag_texture);
    upload_tag(pixels,seat,w,h);
    glBindSampler(0,g.linear);
    GLint visibility_tex,visibility_sampler;
    glActiveTexture(GL_TEXTURE1);
    glGetIntegerv(GL_TEXTURE_BINDING_2D,&visibility_tex);
    glGetIntegerv(GL_SAMPLER_BINDING,&visibility_sampler);
    glBindTexture(GL_TEXTURE_2D,g.visibility.texture);
    glBindSampler(1,0);
    glUseProgram(g.tag_program);
    glUniform1i(g.visibility.seat,g.visibility.active ? (int)seat : -1);
    glUniform4f(g.tag_rect,w,h,seat*TAG_H,opacity/255.f);
    glEnable(GL_BLEND);
    glBlendEquation(GL_FUNC_ADD);
    glBlendFunc(GL_ONE,GL_ONE_MINUS_SRC_ALPHA);
    int x0=x*g.width/UI_W,x1=(x+w)*g.width/UI_W;
    int y0=y*g.height/UI_H,y1=(y+h)*g.height/UI_H;
    glViewport(x0,g.height-y1,x1-x0,y1-y0);
    glDrawArrays(GL_TRIANGLES,0,3);

    glViewport(viewport[0],viewport[1],viewport[2],viewport[3]);
    glBlendFuncSeparate(src_rgb,dst_rgb,src_a,dst_a);
    glBlendEquationSeparate(eq_rgb,eq_a);
    if (!blend) glDisable(GL_BLEND);
    glUseProgram(shader);
    glBindSampler(1,visibility_sampler);
    glBindTexture(GL_TEXTURE_2D,visibility_tex);
    glActiveTexture(GL_TEXTURE0);
    glBindSampler(0,sampler);
    glBindTexture(GL_TEXTURE_2D,texture);
    glActiveTexture(active);
}

int gl_display_swap(const uint32_t *pixels)
{
    if (!g.game) {
        /* Setup page, boot failures or a software GX fallback. */
        g.game=1;
        gl_display_overlay(pixels,0,0,UI_W,UI_H);
    }
    g.game=0;
    if (!eglSwapBuffers(g.display,g.surface)) {
        g.record("eglSwapBuffers failed",eglGetError());
        return -1;
    }
    return 0;
}

/* The bundled loader stops at OpenGL 3.3. These come from 4.3. */
enum { COMPUTE_SHADER=0x91B9, STORAGE_BUFFER=0x90D2, BUFFER_BARRIER=0x0200, COPY_SLOT=7 };
static const char copy_source[] =
    "#version 430 core\n"
    "layout(local_size_x=8,local_size_y=8) in;"
    "layout(binding=0) uniform sampler2D img;"
    "layout(std430,binding=7) writeonly buffer Copy{uint pixels[];};"
    "void main(){"
    "ivec2 size=textureSize(img,0),p=ivec2(gl_GlobalInvocationID.xy);"
    "if(p.x<size.x && p.y<size.y)"
    "pixels[p.y*size.x+p.x]=packUnorm4x8(texelFetch(img,p,0));}";

/* On the PS5 glReadPixels waits for the GPU even with a pack buffer, which
 * cost 13 ms of a frame. A compute shader only queues the same copy. */
static int copy_ready(void)
{
    if (g.copy.tried) return g.copy.program!=0;
    g.copy.tried=1;
    GLint major=0,minor=0,ok=0;
    glGetIntegerv(GL_MAJOR_VERSION,&major);
    glGetIntegerv(GL_MINOR_VERSION,&minor);
    if (major*10+minor<43) return 0;
    g.copy.dispatch=(void (GLAD_API_PTR *)(GLuint,GLuint,GLuint))eglGetProcAddress("glDispatchCompute");
    g.copy.barrier=(void (GLAD_API_PTR *)(GLbitfield))eglGetProcAddress("glMemoryBarrier");
    if (!g.copy.dispatch || !g.copy.barrier) return 0;
    const char *code=copy_source;
    GLuint shader=glCreateShader(COMPUTE_SHADER),program=glCreateProgram();
    glShaderSource(shader,1,&code,NULL);
    glCompileShader(shader);
    glAttachShader(program,shader);
    glLinkProgram(program);
    glDeleteShader(shader);
    glGetProgramiv(program,GL_LINK_STATUS,&ok);
    if (ok) g.copy.program=program;
    else glDeleteProgram(program);
    while (glGetError()!=GL_NO_ERROR) {}
    return ok;
}

static void copy_game(const GameReadback *r)
{
    GLint program,active,texture,sampler,storage;
    glGetIntegerv(GL_CURRENT_PROGRAM,&program);
    glGetIntegerv(STORAGE_BUFFER+1,&storage); /* the general binding */
    glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D,&texture);
    glGetIntegerv(GL_SAMPLER_BINDING,&sampler);
    glBindFramebuffer(GL_FRAMEBUFFER,0);
    glBindSampler(0,0);
    glBindTexture(GL_TEXTURE_2D,r->color);
    glUseProgram(g.copy.program);
    glBindBufferBase(STORAGE_BUFFER,COPY_SLOT,r->buffer);
    g.copy.dispatch((GLuint)(r->width+7)/8,(GLuint)(r->height+7)/8,1);
    g.copy.barrier(BUFFER_BARRIER);
    glBindBufferBase(STORAGE_BUFFER,COPY_SLOT,0);
    glBindBuffer(STORAGE_BUFFER,(GLuint)storage);
    glUseProgram((GLuint)program);
    glBindTexture(GL_TEXTURE_2D,(GLuint)texture);
    glBindSampler(0,(GLuint)sampler);
    glActiveTexture((GLenum)active);
}

void gl_display_cancel_game(void)
{
    GameReadback *r=&g.readback;
    if (r->fence) glDeleteSync(r->fence);
    if (r->fbo) glDeleteFramebuffers(1,&r->fbo);
    if (r->color) glDeleteTextures(1,&r->color);
    if (r->buffer) glDeleteBuffers(1,&r->buffer);
    *r=(GameReadback){0};
}

int gl_display_request_game(int width,int height)
{
    GameReadback *r=&g.readback;
    if (!g.ready || !g.game || !g.scene || r->pending ||
        ((width!=REPORT_SHOT_W || height!=REPORT_SHOT_H) &&
         (width!=REPORT_LIVE_W || height!=REPORT_LIVE_H)) ||
        !glFenceSync || !glClientWaitSync || !glDeleteSync || !glMapBufferRange ||
        !glUnmapBuffer || !glFlush || !glIsTexture || !glIsTexture(g.scene)) return 0;
    if (r->width!=width || r->height!=height) gl_display_cancel_game();

    const int compute=copy_ready();
    GLint draw,read,pack,viewport[4],row,skip_x,skip_y;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&draw);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&read);
    glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING,&pack);
    glGetIntegerv(GL_VIEWPORT,viewport);
    glGetIntegerv(GL_PACK_ROW_LENGTH,&row);
    glGetIntegerv(GL_PACK_SKIP_PIXELS,&skip_x);
    glGetIntegerv(GL_PACK_SKIP_ROWS,&skip_y);
    int ok=0;
    if (!r->fbo) {
        glGenFramebuffers(1,&r->fbo);
        glGenTextures(1,&r->color);
        glGenBuffers(1,&r->buffer);
        if (!r->fbo || !r->color || !r->buffer) goto restore;
        GLint bound,unpack;
        glGetIntegerv(GL_TEXTURE_BINDING_2D,&bound);
        glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING,&unpack);
        glBindBuffer(GL_PIXEL_UNPACK_BUFFER,0);
        glBindTexture(GL_TEXTURE_2D,r->color);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,0);
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,width,height,0,GL_RGBA,GL_UNSIGNED_BYTE,NULL);
        glBindTexture(GL_TEXTURE_2D,(GLuint)bound);
        glBindBuffer(GL_PIXEL_UNPACK_BUFFER,(GLuint)unpack);
        glBindFramebuffer(GL_FRAMEBUFFER,r->fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,r->color,0);
        glBindBuffer(GL_PIXEL_PACK_BUFFER,r->buffer);
        glBufferData(GL_PIXEL_PACK_BUFFER,width*height*4,NULL,GL_STREAM_READ);
        r->width=width;
        r->height=height;
    } else {
        glBindFramebuffer(GL_FRAMEBUFFER,r->fbo);
        glBindBuffer(GL_PIXEL_PACK_BUFFER,r->buffer);
    }
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE ||
        glGetError()!=GL_NO_ERROR) goto restore;

    /* Sample the game texture only. Never copy the composited display,
     * the upload page, port panels or the system framebuffer. */
    scene(width,height,1);
    if (compute) copy_game(r);
    else {
        glPixelStorei(GL_PACK_ROW_LENGTH,0);
        glPixelStorei(GL_PACK_SKIP_PIXELS,0);
        glPixelStorei(GL_PACK_SKIP_ROWS,0);
        glReadPixels(0,0,width,height,GL_RGBA,GL_UNSIGNED_BYTE,NULL);
    }
    r->fence=glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0);
    ok=r->fence && glGetError()==GL_NO_ERROR;
    r->pending=ok;
    if (ok) glFlush();
restore:
    glPixelStorei(GL_PACK_ROW_LENGTH,row);
    glPixelStorei(GL_PACK_SKIP_PIXELS,skip_x);
    glPixelStorei(GL_PACK_SKIP_ROWS,skip_y);
    glBindBuffer(GL_PIXEL_PACK_BUFFER,pack);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER,draw);
    glBindFramebuffer(GL_READ_FRAMEBUFFER,read);
    glViewport(viewport[0],viewport[1],viewport[2],viewport[3]);
    if (!ok) gl_display_cancel_game();
    return ok;
}

int gl_display_take_game(unsigned char *rgb,int width,int height)
{
    GameReadback *r=&g.readback;
    if (!r->pending) return -1;
    if (!rgb || width!=r->width || height!=r->height) goto failed;
    if (r->fence) {
        GLenum state=glClientWaitSync(r->fence,0,0);
        if (state==GL_TIMEOUT_EXPIRED) return 0;
        if (state!=GL_ALREADY_SIGNALED && state!=GL_CONDITION_SATISFIED) goto failed;
        glDeleteSync(r->fence);
        r->fence=NULL;
    }
    GLint pack;
    glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING,&pack);
    glBindBuffer(GL_PIXEL_PACK_BUFFER,r->buffer);
    const int count=width*height;
    const unsigned char *src=glMapBufferRange(GL_PIXEL_PACK_BUFFER,0,count*4,GL_MAP_READ_BIT);
    if (src) {
        /* scene(...,1) renders top-down BGRA. Pack straight RGB24. */
        for (int i=0;i<count;i++) {
            rgb[3*i]=src[4*i+2];
            rgb[3*i+1]=src[4*i+1];
            rgb[3*i+2]=src[4*i];
        }
    }
    int ok=src && glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
    glBindBuffer(GL_PIXEL_PACK_BUFFER,pack);
    if (ok) {
        r->pending=0;
        return 1;
    }
failed:
    gl_display_cancel_game();
    return -1;
}

int gl_display_capture(uint32_t *pixels,int stride,int probe)
{
    /* During an automated drive sample the previous image before queuing
     * this frame's GX work. The texture stays valid until the next submit. */
    if (!g.scene || (!g.game && !probe)) return 0;
    int scale=probe ? 3 : 1, w=UI_W/scale,h=UI_H/scale;
    if (!g.read_fbo) {
        g.scratch=malloc(UI_W*UI_H*4);
        if (!g.scratch) return 0;
        glGenFramebuffers(1,&g.read_fbo);
        glGenTextures(1,&g.read_tex);
        glBindTexture(GL_TEXTURE_2D,g.read_tex);
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,UI_W,UI_H,0,GL_RGBA,GL_UNSIGNED_BYTE,NULL);
        glBindFramebuffer(GL_FRAMEBUFFER,g.read_fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,g.read_tex,0);
    } else glBindFramebuffer(GL_FRAMEBUFFER,g.read_fbo);
    int ok=glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE;
    if (ok) {
        scene(w,h,1);
        glBindBuffer(GL_PIXEL_PACK_BUFFER,0);
        glReadPixels(0,0,w,h,GL_RGBA,GL_UNSIGNED_BYTE,g.scratch);
        ok=glGetError()==GL_NO_ERROR;
    }
    glBindFramebuffer(GL_FRAMEBUFFER,0);
    if (!ok) return 0;
    for (int y=0;y<UI_H;y++) {
        const uint32_t *src=g.scratch+(y/scale)*w;
        if (!probe) memcpy(pixels+y*stride,src,UI_W*4);
        else {
            /* Only the heading, road, ribbons and speedometer are read by
             * the test driver. Never expand a full frame in the race loop. */
            if (probe==2 && !((y>=62 && y<=120) || (y>=365 && y<=440) ||
                              (y>=943 && y<1000))) continue;
            uint32_t *dst=pixels+y*stride;
            for (int x=0;x<w;x++) dst[3*x]=dst[3*x+1]=dst[3*x+2]=src[x];
        }
    }
    return 1;
}
