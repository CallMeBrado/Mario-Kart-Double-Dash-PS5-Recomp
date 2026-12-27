// SPDX-License-Identifier: GPL-3.0-or-later
#include "gl_render.h"
#include "tuning_runtime.h"
#include "gl_gx.h"
#include "gl_display.h"
#include "tag_depth.h"
#include "gx/render_gl.h"
#include "gx/gl.h"
#include "shader_keys.h"
#include "tev.h"
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <bitset>

namespace gl_render {
using namespace gx;
using std::min;
using std::max;
int w, h;
const uint8_t *mid_vertices;
bool replay;
FrameStats work;
FrameStats stats() { return work; }
static int original_w;
#include "layout.h"

static View camera;
static GLuint front, output;
static GLuint scene_depth;
static const NetTag *frame_tags;
static bool front_wide, front_results;
static bool check_first_frame;
static unsigned errors;
int anisotropy=1;
static int max_anisotropy=1;

int anisotropy_limit() { return max_anisotropy; }
void set_anisotropy(int factor) {
    int selected=1;
    while (selected<max_anisotropy && selected*2<=factor) selected*=2;
    anisotropy=selected;
}

static int query_anisotropy() {
    GLint major=0,minor=0,count=0;
    glGetIntegerv(GL_MAJOR_VERSION,&major);
    glGetIntegerv(GL_MINOR_VERSION,&minor);
    bool supported=major>4 || (major==4 && minor>=6);
    if (!supported && glGetStringi) glGetIntegerv(GL_NUM_EXTENSIONS,&count);
    for (GLint i=0;i<count && !supported;i++) {
        auto ext=reinterpret_cast<const char *>(glGetStringi(GL_EXTENSIONS,i));
        supported=ext && (!std::strcmp(ext,"GL_EXT_texture_filter_anisotropic") ||
                          !std::strcmp(ext,"GL_ARB_texture_filter_anisotropic"));
    }
    if (!supported || !glGetFloatv || !glSamplerParameterf) return 1;
    GLfloat limit=1;
    glGetFloatv(max_texture_anisotropy,&limit);
    int factor=1;
    while (factor<16 && factor*2<=limit) factor*=2;
    return factor;
}

static void log_file(bool reset, const char *message, va_list args) {
#ifdef __PROSPERO__
    FILE *out=fopen("/data/mkdd/gl-gx.log",reset ? "w" : "a");
    if (!out) return;
#else
    FILE *out=stderr;
#endif
    vfprintf(out,message,args);
    fputc('\n',out);
#ifdef __PROSPERO__
    fclose(out);
#endif
}

static void log_start(bool reset, const char *message, ...) {
    va_list args;
    va_start(args,message);
    log_file(reset,message,args);
    va_end(args);
}

void error(const char *message, ...) {
    if (errors++ >= 5) return;
    va_list args;
    va_start(args,message);
    log_file(false,message,args);
    va_end(args);
}

// Select the same geometry projection, HUD placement and clip as the CPU
// renderer. A change invalidates the GX backend's cached viewport uniforms.
bool select_view(const Batch &batch, const Cmd &cmd, unsigned tex_w, unsigned tex_h) {
    const auto &st=batch.states[cmd.state];
    View next=view(st,scene_wide);
    if (scene_wide && st.proj[6]) {
        Tev tev(st);
        uint32_t solid;
        TexData image{};
        image.width=tex_w;
        image.height=tex_h;
        place_overlay(next,batch,cmd,st,tev.textures() && !tev.constant(solid),
                      (tev.textures()&1) && tex_w ? &image : nullptr,
                      size_t(&cmd-batch.cmds.data())>=panel_start);
    }
    if (st.proj[6]) tune_hud(next,batch,cmd,st);
    const auto a=camera.clip, b=next.clip;
    const bool changed=next.offset!=camera.offset || next.span!=camera.span ||
                       next.vertical_scale!=camera.vertical_scale || next.vertical_offset!=camera.vertical_offset ||
                       a.l!=b.l || a.t!=b.t || a.r!=b.r || a.b!=b.b;
    camera=next;
    return changed;
}

float horizontal_center(float x) { return 2.f*camera.x(x)/w-1.f; }
float horizontal_scale(float x) { return 2.f*x*camera.span/(W*w); }
float vertical_center(float y) { return 2.f*camera.y(y)/h-1.f; }
float vertical_scale(float y) { return 2.f*y*camera.vertical_scale/H; }
static void clip(Bounds b) {
    glScissor(b.l,h-b.b,max(0,b.r-b.l),max(0,b.b-b.t));
}
void scissor() { clip(camera.clip); }
void copy_scissor(const EfbCopyCmd &cc) { clip(copy_bounds(cc)); }
void copy_rect(const EfbCopyCmd &cc, float rect[4]) {
    auto [l,t,r,b]=copy_bounds(cc);
    rect[0]=float(l)/w;
    rect[1]=float(t)/h;
    rect[2]=float(r)/w;
    rect[3]=float(b)/h;
}

// GM4E01 refreshes a pool of 2x2 depth probes after the sky pass. These
// are CPU probes, not persistent effect textures. Without a RAM writeback
// or a texture consumer the copy has no output. A hash collision just
// retains an extra copy. All full-frame depth conversions stay on the GPU.
static std::bitset<4096> sampled;
bool unused_probe(const EfbCopyCmd &cc) {
    return !cc.to_xfb && cc.depth && !cc.clear && !cc.writeback && cc.format==6 &&
           cc.src_w==2 && cc.src_h==2 && cc.dst_w==2 && cc.dst_h==2 &&
           !sampled[cc.tex_id % sampled.size()];
}

// Both framebuffer objects share the depth attachment. Only the color
// texture goes to the platform compositor, so depth stays with GX.
void share_depth(unsigned depth) {
    scene_depth=depth;
    glBindFramebuffer(GL_FRAMEBUFFER,output);
    glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_TEXTURE_2D,depth,0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE)
        error("Incomplete shared depth buffer");
}

// Presentation immediately precedes the display copy's clear. When the
// entire color buffer will be replaced, exchange attachments without a
// full-frame blit. A partial clear needs the old contents preserved.
void capture(unsigned &source_fbo, unsigned &source_color, const EfbCopyCmd &cc) {
    glDisable(GL_SCISSOR_TEST);
    // The next EFB copy clears the shared depth texture. Resolve just
    // eight visibility flags here and keep them with the displayed frame.
    if (frame_tags) {
        float probes[16][4]{};
        for (int i=0;i<8;i++) if (frame_tags[i].depth>0) {
            tags::probe(frame_tags[i].body,w,original_w,probes[i]);
            tags::probe(frame_tags[i].head,w,original_w,probes[i+8]);
        }
        gl_display_tag_depth(scene_depth,probes);
    } else gl_display_tag_depth(0,nullptr);
    if (cc.to_xfb && cc.clear && cc.clear_color && cc.clear_alpha &&
        !cc.src_x && !cc.src_y && cc.src_w==W && cc.src_h==H) {
        std::swap(output,source_fbo);
        std::swap(front,source_color);
        return;
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER,source_fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER,output);
    glBlitFramebuffer(0,0,w,h,0,0,w,h,GL_COLOR_BUFFER_BIT,GL_NEAREST);
}

static void end_gx() {
    // The platform's shaders have no GX clip plane outputs.
    glDisable(GL_CLIP_DISTANCE4);
    glDisable(GL_CLIP_DISTANCE5);
    glDisable(GL_DEPTH_CLAMP);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glDisable(GL_COLOR_LOGIC_OP);
    glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
    glActiveTexture(GL_TEXTURE0);
    glBindSampler(0,0);
    glBindSampler(1,0);
    glBindFramebuffer(GL_FRAMEBUFFER,0);
}

bool configure(int height, bool widescreen, const char *cache_path) {
    h=height;
    original_w=h==H ? W : h*4/3;
    // An even margin keeps centered 2D art on whole pixels at native size.
    w=widescreen ? (h==H ? W*4/3 : h*16/9) : original_w;
    errors=0;
    log_start(true,"GX OpenGL requested %dx%d",w,h);
    if (!GLAD_GL_VERSION_3_3 || !glDrawElementsBaseVertex) {
        error("OpenGL 3.3 with base vertex support required");
        return false;
    }
    GLint limit=0, dual=0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE,&limit);
    glGetIntegerv(GL_MAX_DUAL_SOURCE_DRAW_BUFFERS,&dual);
    if (limit<w || limit<h || dual<1) {
        error("Unsupported texture size or dual source blend (%d,%d)",limit,dual);
        return false;
    }
    max_anisotropy=query_anisotropy();
    anisotropy=1;
    log_start(false,"Anisotropic filtering limit %dx",max_anisotropy);
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE,GL_TRUE,GL_TRUE,GL_TRUE);
    glDepthMask(GL_TRUE);
    glActiveTexture(GL_TEXTURE0);
    glGenTextures(1,&front);
    glBindTexture(GL_TEXTURE_2D,front);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,w,h,0,GL_RGBA,GL_UNSIGNED_BYTE,nullptr);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    glGenFramebuffers(1,&output);
    glBindFramebuffer(GL_FRAMEBUFFER,output);
    glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,front,0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE) {
        error("Incomplete front buffer");
        shutdown();
        return false;
    }
    glClearColor(0,0,0,1);
    glClear(GL_COLOR_BUFFER_BIT);
    render_set_shader_keys(shader_keys,sizeof(shader_keys));
    render_set_shader_cache(cache_path);
    render_set_async_shaders(false);
    render_set_shader_cache_deferred(true);
    render_init(max(1,(h+H/2)/H));
    int done=0,total=0;
    if (!errors) render_shader_cache_step(1e30,&done,&total);
    if (!errors && done && done==total) prime_programs();
    end_gx();
    GLenum result=glGetError();
    if (result || !done || done!=total) error("GX init error 0x%x, warmed %d/%d",result,done,total);
    if (errors) {
        shutdown();
        return false;
    }
    log_start(false,"GX ready %dx%d, warmed %d shader variants",w,h,done);
    check_first_frame=true;
    return true;
}

// Pure inspection on the receiver thread. A complete display copy with a
// full clear leaves the EFB in the same state for the second pass. Exclude
// batches with any guest side effects, extra presents or trailing draws.
bool replayable(const Batch &batch) {
    const size_t n=batch.cmds.size();
    if (n<3 || batch.cmds[n-2].type!=CmdType::Present ||
        batch.cmds.back().type!=CmdType::EfbCopy) return false;
    for (size_t i=n-2;i<n;++i) {
        const auto &c=batch.cmds[i].copy;
        if (!c.to_xfb || !c.clear || !c.clear_color || !c.clear_alpha || !c.clear_z ||
            c.writeback || c.src_x || c.src_y || c.src_w!=W || c.src_h!=H) return false;
    }
    bool race=false;
    for (size_t i=0;i<n-2;++i) {
        const auto &cmd=batch.cmds[i];
        if (cmd.type==CmdType::Draw) continue;
        const auto &c=cmd.copy;
        if (cmd.type!=CmdType::EfbCopy || c.to_xfb || c.writeback) return false;
        if (c.depth && ((c.src_w==2 && c.src_h==2) || (c.src_w==W && c.src_h==H))) race=true;
    }
    return race;
}

bool submit(Batch &batch, const uint8_t *vertices, bool endpoint, const NetTag *labels) {
    work={};
    scene_wide=wide_scene(batch);
    panel_start=scene_wide ? results_start(batch) : batch.cmds.size();
    sampled.reset();
    for (const auto &s : batch.states)
        for (unsigned id : s.tex_id) if (id) sampled.set(id % sampled.size());
    glEnable(GL_CLIP_DISTANCE4);
    glEnable(GL_CLIP_DISTANCE5);
    glEnable(GL_DEPTH_CLAMP);
    glActiveTexture(GL_TEXTURE0);
    glPixelStorei(GL_UNPACK_ALIGNMENT,4);
    glPixelStorei(GL_UNPACK_ROW_LENGTH,0);
    mid_vertices=vertices;
    replay=endpoint;
    frame_tags=labels;
    const bool presented=render_execute(batch);
    frame_tags=nullptr;
    mid_vertices=nullptr;
    replay=false;
    end_gx();
    if (check_first_frame) {
        check_first_frame=false;
        const GLenum result=glGetError();
        if (result) error("GX frame error 0x%x",result);
    }
    if (presented) {
        front_wide=scene_wide;
        front_results=panel_start<batch.cmds.size();
    }
    return presented;
}

unsigned texture() { return front; }
bool wide_visible() { return front_wide; }
bool results_visible() { return front_results; }
void shutdown() {
    // One renderer per context. The remaining GX-owned GL objects live
    // until the platform destroys its context on quit.
    if (output) glDeleteFramebuffers(1,&output);
    if (front) glDeleteTextures(1,&front);
    output=front=scene_depth=0;
    front_wide=front_results=false;
    max_anisotropy=anisotropy=1;
}
}
