// SPDX-License-Identifier: GPL-3.0-or-later
// Standalone host test. Uses the platform EGL context and synthetic GX data.
#include "gl_display.h"
#include "gl_render.h"
#include "gl_gx.h"
#include "gl_hd.h"
#include "gl_batch.h"
#include <glad/gl.h>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace gx {
Batch::~Batch()=default;
std::atomic<bool> g_renderer_writes_back;
void copy_writeback_done(uint32_t,std::vector<uint8_t>&&) { assert(false); }
}
uint32_t vi_display_height() { return 448; }
static void note(const char *key,int n) { printf("%s %d\n",key,n); }
static PFNGLDRAWELEMENTSPROC draw_elements;
static unsigned primed;
static void GLAD_API_PTR observe_prime(GLenum mode,GLsizei count,GLenum format,const void *offset) {
    GLint target=0,program=0,viewport[4]={};
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&target);
    glGetIntegerv(GL_CURRENT_PROGRAM,&program);
    glGetIntegerv(GL_VIEWPORT,viewport);
    assert(target && program && viewport[2]==1 && viewport[3]==1);
    assert((mode==GL_TRIANGLES && count==3) || (mode==GL_POINTS && count==1));
    ++primed;
    draw_elements(mode,count,format,offset);
}

static void GLAD_API_PTR reject_pair(GLsizei,const GLenum *) {
    glDrawBuffer(GL_TEXTURE_2D); // deliberately invalid for the fallback test
}

static PFNGLBINDSAMPLERPROC bind_sampler;
static GLuint observed;
static void GLAD_API_PTR observe_sampler(GLuint unit,GLuint sampler) {
    if (!unit && sampler) observed=sampler;
    bind_sampler(unit,sampler);
}

// Two contiguous triangles which extend beyond the 4:3 projection. The
// race viewport should show the extra geometry at both edges.
static gx::Batch frame(bool race,bool full_clear) {
    gx::Batch b;
    gx::PixelState s{};
    s.num_colors=1;
    s.proj[0]=s.proj[2]=1;
    s.proj[5]=-.5f;
    s.viewport[0]=s.viewport[3]=304;
    s.viewport[1]=s.viewport[4]=224;
    s.viewport[2]=s.viewport[5]=16777215.f;
    s.bp[0x21]=(607<<12)|447;
    s.bp[0x40]=0x1f;
    s.bp[0x41]=0x18;
    s.bp[0xc0]=0x08fffa;
    s.bp[0xc1]=0x08ffd0;
    s.bp[0xf3]=0x3f0000;
    s.bp[0xf6]=4;
    s.bp[0xf7]=14;
    b.states.push_back(s);
    b.indices={0,1,2,2,1,3};
    b.verts.resize(4);
    b.packed.resize(4*gx::packed_stride(0));
    for (int i=0;i<4;i++) {
        gx::GpuVertex &v=b.verts[i];
        v.pos[0]=(i&1) ? 1.5f : -1.5f;
        v.pos[1]=(i&2) ? 1.f : -1.f;
        v.pos[2]=-1.f;
        memset(v.col,0,sizeof v.col);
        v.col[0][0]=v.col[0][3]=255;
        memcpy(b.packed.data()+i*gx::packed_stride(0),&v,gx::packed_stride(0));
    }
    gx::Cmd cmd{};
    cmd.type=gx::CmdType::Draw;
    cmd.count=3;
    b.cmds.push_back(cmd);
    cmd.first=3;
    b.cmds.push_back(cmd);
    cmd={};
    if (race) {
        cmd.type=gx::CmdType::EfbCopy;
        auto &c=cmd.copy;
        c.src_w=c.src_h=c.dst_w=c.dst_h=2;
        c.depth=true;
        c.format=6;
        c.tex_id=7;
        b.cmds.push_back(cmd);
    }
    cmd={};
    auto &c=cmd.copy;
    c.src_w=c.dst_w=608;
    c.src_h=c.dst_h=448;
    c.to_xfb=c.clear=c.clear_color=c.clear_z=true;
    c.clear_alpha=full_clear;
    c.clear_z_value=0xffffff;
    cmd.type=gx::CmdType::Present;
    b.cmds.push_back(cmd);
    cmd.type=gx::CmdType::EfbCopy;
    b.cmds.push_back(cmd);
    return b;
}

static PFNGLCREATEPROGRAMPROC create_program;
static unsigned late_programs;
static GLuint GLAD_API_PTR observe_link() {
    ++late_programs;
    return create_program();
}

// A pair of alpha layers can change tint and scale together on first use.
// Every combination below should already be linked, even on an empty cache.
static void check_effects() {
    auto b=frame(true,true);
    auto &s=b.states[0];
    s.num_texgens=2;
    b.packed.resize(b.verts.size()*gx::packed_stride(2));
    for (size_t i=0;i<b.verts.size();++i)
        memcpy(b.packed.data()+i*gx::packed_stride(2),&b.verts[i],gx::packed_stride(2));
    s.bp[0]=0x402;
    s.bp[0x28]=0x49040;
    s.bp[0x41]=0x419;
    s.bp[0x42]=0x180;
    s.bp[0x43]=1;
    create_program=glCreateProgram;
    glCreateProgram=observe_link;
    for (unsigned pass=0;pass<4;++pass) {
        s.bp[0xc0]=pass ? 0x8ffff : 0x8428f;
        s.bp[0xc1]=pass==0 ? 0xae670 : pass==1 ? 0x18e670 : 0x8e670;
        s.bp[0xc2]=pass==0 ? 0xfff0 : pass==3 ? 0x8248f : 0x82fff;
        s.bp[0xc3]=pass==0 ? 0x18e600 : pass==1 ? 0xcea00 : 0x1cea00;
        s.bp[0xf3]=pass ? 0x3e0000 : 0x3f0000;
        assert(gl_render::submit(b));
    }
    glCreateProgram=create_program;
    assert(!late_programs && glGetError()==GL_NO_ERROR);
}

// Read the 2x2 probe back through a textured GX pass. A constant 0.5
// depth gives a 24-bit value of 0x800000, copied into R, G and B.
static void sample_depth(gx::Batch &b) {
    auto s=b.states[0];
    s.num_texgens=1;
    s.tex_id[0]=7;
    s.tex_is_efb[0]=1;
    s.tex_efb_fmt[0]=6;
    s.bp[0x28]=0x40;
    s.bp[0x88]=1|(1<<10);
    s.bp[0xc0]=0x08fff8;
    s.bp[0xc1]=0x08ffc0;
    b.states.push_back(s);
    const int stride=gx::packed_stride(1);
    gx::Cmd sample{};
    sample.type=gx::CmdType::Draw;
    sample.count=6;
    sample.state=1;
    sample.base_vertex=(b.packed.size()+stride-1)/stride;
    b.packed.resize((sample.base_vertex+4)*stride);
    for (int i=0;i<4;i++) {
        auto &v=b.verts[i];
        v.tex[0][0]=v.tex[0][1]=.5f;
        v.tex[0][2]=1.f;
        memcpy(b.packed.data()+(sample.base_vertex+i)*stride,&v,stride);
    }
    b.cmds.insert(b.cmds.begin()+3,sample);
}

// Inspect the sampler actually bound to a GX draw. Changing the setting
// must also affect an existing texture without forcing another upload.
static void test_anisotropy() {
    auto f=frame(true,true);
    sample_depth(f);
    auto &s=f.states.back();
    s.tex_id[0]=41;
    s.tex_is_efb[0]=s.tex_efb_fmt[0]=0;
    s.bp[0x80]=0xd0; // linear magnification and trilinear minification
    s.bp[0x84]=0x2000;
    s.bp[0x88]=3|(3<<10);
    auto t=std::make_shared<gx::TexData>();
    t->id=41;
    t->width=t->height=4;
    for (auto n:{16,4,1}) t->levels.emplace_back(n,0xffffffff);
    f.new_textures.push_back(t);
    const int limit=gl_render::anisotropy_limit();
    assert(limit==1 || limit==2 || limit==4 || limit==8 || limit==16);
    bind_sampler=glBindSampler;
    glBindSampler=observe_sampler;
    auto draw=[&](int expected) {
        observed=0;
        assert(gl_render::submit(f) && observed);
        if (limit>1) {
            GLfloat factor=0;
            glGetSamplerParameterfv(observed,gl_render::texture_anisotropy,&factor);
            assert(factor==expected);
        }
        assert(glGetError()==GL_NO_ERROR);
        return observed;
    };
    const GLuint normal=draw(1);
    // Four more levels must not share the short chain's sampler.
    auto deep=std::make_shared<gx::TexData>();
    deep->id=42;
    deep->width=deep->height=64;
    for (auto n:{4096,1024,256,64,16,4,1}) deep->levels.emplace_back(n,0xffffffff);
    f.new_textures={deep};
    s.tex_id[0]=42;
    s.bp[0x84]=0x6000;
    s.bp[0x88]=63|(63<<10);
    GLfloat lod=0;
    glGetSamplerParameterfv(draw(1),GL_TEXTURE_MAX_LOD,&lod);
    assert(lod==6);
    s.tex_id[0]=41;
    s.bp[0x84]=0x2000;
    s.bp[0x88]=3|(3<<10);
    f.new_textures.clear();
    gl_render::set_anisotropy(32);
    const GLuint filtered=draw(limit);
    assert((normal==filtered)==(limit==1));
    assert(draw(limit)==filtered);
    s.proj[6]=1;
    assert(draw(1)==normal);
    s.proj[6]=0;
    s.view_space=1;
    assert(draw(1)==normal);
    s.view_space=0;
    s.tex_is_efb[0]=1;
    assert(draw(1)==normal);
    s.tex_is_efb[0]=0;
    for (unsigned mode:{0x90,0xc0,0x50}) { // no mip, nearest mag or nearest min
        s.bp[0x80]=mode;
        draw(1);
    }
    s.bp[0x80]=0xd0;
    gl_render::set_anisotropy(1);
    assert(draw(1)==normal);
    gl_render::set_anisotropy(limit);
    assert(draw(limit)==filtered);
    // One uploaded level cannot use anisotropy. A pack replacement
    // for the same GX texture can introduce a real mip chain later.
    t->levels.resize(1);
    f.new_textures={t};
    draw(1);
    f.new_textures.clear();
    GLuint hd=0;
    glGenTextures(1,&hd);
    glBindTexture(GL_TEXTURE_2D,hd);
    for (unsigned i=0;i<3;i++)
        glTexImage2D(GL_TEXTURE_2D,i,GL_RGBA8,4>>i,4>>i,0,GL_RGBA,GL_UNSIGNED_BYTE,t->levels[0].data());
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,2);
    gx::bind_hd(41,1,hd,4,4,3);
    assert(draw(limit)==filtered);
    gl_render::set_anisotropy(1);
    glBindSampler=bind_sampler;
    glDeleteTextures(1,&hd);
}

int main(int argc,char **argv) {
    assert(argc==3);
    {
        auto batch=frame(true,true);
        assert(gl_render::replayable(batch));
        assert(!gl_render::replayable(frame(false,true)));
        assert(!gl_render::replayable(frame(true,false)));
        batch.cmds[2].copy.writeback=true;
        assert(!gl_render::replayable(batch));
        batch.cmds[2].copy.writeback=false;
        batch.cmds.back().copy.clear_z=false;
        assert(!gl_render::replayable(batch));
        batch.cmds.back().copy.clear_z=true;
        size_t i=0;
        batch.cmds[1].mtx=9;
        assert(gl_render::triangles(batch,i).count==6 && i==1);
        i=0;
        auto &next=batch.cmds[1];
        next.base_vertex=4;
        assert(gl_render::triangles(batch,i).count==3 && i==0);
        next.base_vertex=0;
        next.first=6;
        assert(gl_render::triangles(batch,i).count==3 && i==0);
        next.first=3;
        next.state=1;
        assert(gl_render::triangles(batch,i).count==3 && i==0);
        next.state=0;
        batch.states[0].proj[6]=1;
        assert(gl_render::triangles(batch,i).count==3 && i==0);
        gx::PixelState a{},b{};
        a.bp[0]=0x4010; a.bp[0x41]=0x5935;
        b.bp[0]=0x8010; b.bp[0x41]=0x5135;
        a.bp[0x43]=b.bp[0x43]=0x41;
        assert(gl_render::shadow_switch(a,b) && gl_render::shadow_switch(b,a));
        assert(!gl_render::shadow_switch(a,a));
        a.bp[0x41]=0x5135;
        assert(!gl_render::shadow_switch(a,b));
        b.bp[0x41]=0x5935;
        assert(gl_render::shadow_switch(a,b) && gl_render::shadow_switch(b,a));
        a.bp[0x40]=1;
        assert(!gl_render::shadow_switch(a,b));
        a.bp[0x40]=0;
        b.tex_id[0]=3;
        assert(!gl_render::shadow_switch(a,b));
    }
    const int h=atoi(argv[1]), w=h*16/9;
    assert(gl_display_init(h,60,note)==60);
    draw_elements=glDrawElements;
    glDrawElements=observe_prime;
    assert(gl_render::configure(h,true,argv[2]));
    glDrawElements=draw_elements;
    GLint program=-1,target=-1,active=-1;
    glGetIntegerv(GL_CURRENT_PROGRAM,&program);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING,&target);
    glGetIntegerv(GL_ACTIVE_TEXTURE,&active);
    assert(primed && !program && !target && active==GL_TEXTURE0);
    check_effects();
    test_anisotropy();
    std::vector<uint32_t> pixels(w*h);
    for (int i=0;i<4;++i) {
        bool race=i!=1;
        auto batch=frame(race,i!=2);
        if (i==3) sample_depth(batch);
        unsigned prev=gl_render::texture();
        assert(gl_render::submit(batch));
        assert(gl_render::wide_visible()==race);
        if (race) assert(gl_render::unused_probe(batch.cmds[2].copy)==(i!=3));
        unsigned tex=gl_render::texture();
        assert((tex!=prev)==(i!=2));
        glBindTexture(GL_TEXTURE_2D,tex);
        GLint tw=0,th=0;
        glGetTexLevelParameteriv(GL_TEXTURE_2D,0,GL_TEXTURE_WIDTH,&tw);
        glGetTexLevelParameteriv(GL_TEXTURE_2D,0,GL_TEXTURE_HEIGHT,&th);
        assert(tw==w && th==h);
        glGetTexImage(GL_TEXTURE_2D,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels.data());
        unsigned red=i==3 ? 128 : 255;
        assert((pixels[w*h/2+w/2]&0xffffff)==red);
        assert((pixels.front()&0xffffff)==(race ? red : 0));
        assert((pixels.back()&0xffffff)==(race ? red : 0));
        gl_display_game(tex,1,2,1);
        assert(glGetError()==GL_NO_ERROR);
    }
    // Move a vertical edge in three steps. The endpoint must be identical
    // to a normal draw of the second batch after the extra geometry pass.
    auto b=frame(true,true);
    auto edge=[&](float x) {
        for (auto i : {1,3}) {
            b.verts[i].pos[0]=x;
            memcpy(b.packed.data()+i*gx::packed_stride(0),&x,sizeof x);
        }
    };
    auto read=[&] {
        glBindTexture(GL_TEXTURE_2D,gl_render::texture());
        glGetTexImage(GL_TEXTURE_2D,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels.data());
        assert(glGetError()==GL_NO_ERROR);
        return pixels[w*h/2+w*7/16]&255;
    };
    edge(-.5f);
    assert(gl_render::submit(b) && read()==0);
    edge(0);
    auto halfway=b.packed;
    edge(.5f);
    const auto original=b.packed;
    // The left side is a wall at Z=.5. Put two drivers behind it and
    // one in front. Their elevated labels point elsewhere deliberately.
    NetTag tags[8]{};
    tags[1]={1500,300,800,{840,540,.75f,4},{}};
    tags[3]={1500,300,800,{840,540,.25f,4},{}};
    tags[7]={300,300,800,{840,540,.75f,4},{1080,540,.75f,4}};
    assert(gl_render::submit(b,halfway.data(),false,tags) && read()==255);
    // The midpoint only blocks the left-hand driver. The final EFB clear
    // must leave the result available for all repeats of this image.
    assert(gl_display_tag_mask()==0x88 && gl_display_tag_mask()==0x88);
    assert((pixels[w*h/2+w*9/16]&255)==0);
    assert(gl_render::submit(b,nullptr,true,tags) && read()==255);
    assert(gl_display_tag_mask()==0x08);
    assert((pixels[w*h/2+w*9/16]&255)==255 && b.packed==original);
    auto expected=pixels;
    assert(gl_render::submit(b) && read()==255 && pixels==expected);
    assert(gl_display_tag_mask()==255);
    // Copy red at depth 0.5 into the paired targets, then sample Z16.
    // Change formats on the same IDs and follow a single copy with a pair.
    {
        auto f=frame(true,true);
        sample_depth(f);
        auto &z=f.cmds[2].copy;
        z.src_w=608; z.src_h=448; z.dst_w=304; z.dst_h=224; z.format=11;
        f.states[1].tex_efb_fmt[0]=11;
        f.states[1].bp[0x88]=303|(223<<10);
        auto rgb=f.cmds[2];
        rgb.copy.depth=false;
        rgb.copy.tex_id=8;
        rgb.copy.format=4;
        f.cmds.insert(f.cmds.begin()+2,rgb);
        auto &color=f.cmds[2].copy;
        auto &depth=f.cmds[3].copy;
        assert(gl_render::submit(f) && read()==128);
        assert(gl_render::stats().pairs==unsigned(h==2160));
        assert((pixels[w*h/2+w*7/16]&0xffffff)==0x808080);
        f.states[1].tex_id[0]=8;
        f.states[1].tex_efb_fmt[0]=4;
        assert(gl_render::submit(f) && read()==255);
        assert((pixels[w*h/2+w*7/16]&0xffffff)==0xff);
        color.format=f.states[1].tex_efb_fmt[0]=7;
        assert(gl_render::submit(f) && gl_render::stats().pairs==0);
        read();
        auto mask=pixels;
        color.clear=true; // no bits set, but requires the general copy path
        assert(gl_render::submit(f));
        read();
        assert(mask==pixels);
        color.clear=false;
        color.format=f.states[1].tex_efb_fmt[0]=4;
        depth.clear=true;
        assert(gl_render::submit(f) && read()==255 && !gl_render::stats().pairs);
        depth.clear=false;
        assert(gl_render::submit(f) && read()==255);
        assert(gl_render::stats().pairs==unsigned(h==2160));
        if (h==2160) {
            auto saved=glDrawBuffers;
            glDrawBuffers=reject_pair;
            f.states[1].tex_id[0]=7;
            f.states[1].tex_efb_fmt[0]=11;
            assert(gl_render::submit(f) && read()==128 && !gl_render::stats().pairs);
            glDrawBuffers=saved;
            f.states[1].tex_id[0]=8;
            f.states[1].tex_efb_fmt[0]=4;
            assert(gl_render::submit(f) && read()==255 && !gl_render::stats().pairs);
        }
    }
    // Replace a live RGBA texture ID with a native BC7 block. Ensure draws
    // bind the new GL object even when the GX texture ID never changed.
    GLint major=0,minor=0;
    glGetIntegerv(GL_MAJOR_VERSION,&major);
    glGetIntegerv(GL_MINOR_VERSION,&minor);
    if (major>4 || (major==4 && minor>=2)) {
        auto sample=frame(true,true);
        sample_depth(sample);
        auto &state=sample.states.back();
        state.tex_id[0]=42;
        state.tex_is_efb[0]=0;
        state.tex_efb_fmt[0]=0;
        state.bp[0x88]=3|(3<<10);
        auto t=std::make_shared<gx::TexData>();
        t->id=42;
        t->width=t->height=4;
        t->levels.emplace_back(16,0xffffffff);
        sample.new_textures.push_back(t);
        assert(gl_render::submit(sample) && read()==255);
        t->levels[0]={0x40,0,0,0}; // mode 6, all endpoints black
        assert(gl_render::submit(sample) && read()==0);
        sample.new_textures.clear();
        assert(gl_render::submit(sample) && read()==0);

        // Two GX IDs can borrow a single preloaded texture. Discarding
        // the first ID must not free it or expose the second native upload.
        GLuint cached=0;
        glGenTextures(1,&cached);
        glBindTexture(GL_TEXTURE_2D,cached);
        uint32_t white=0xffffffff;
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,1,1,0,GL_RGBA,GL_UNSIGNED_BYTE,&white);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,0);
        gx::bind_hd(42,1,cached,1,1,1);
        assert(gl_render::submit(sample) && read()==255);
        sample.dead_textures={42};
        state.tex_id[0]=t->id=43;
        sample.new_textures={t};
        gx::bind_hd(43,2,cached,1,1,1);
        assert(gl_render::submit(sample) && read()==255);
        sample.dead_textures={43};
        sample.new_textures.clear();
        assert(gl_render::submit(sample) && read()==255);
        assert(gl_render::submit(b) && glIsTexture(cached));
        glDeleteTextures(1,&cached);
    }
    gl_render::shutdown();
    assert(gl_render::anisotropy_limit()==1);
    // Centered 2D art stays on whole pixels at the original resolution.
    assert(gl_render::configure(448,true,argv[2]));
    assert(gl_render::w>608 && !((gl_render::w-608)&1));
    gl_render::shutdown();
    gl_display_shutdown();
    puts("GX OpenGL tests passed");
}
