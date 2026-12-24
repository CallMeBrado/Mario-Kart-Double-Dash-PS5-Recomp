// SPDX-License-Identifier: GPL-3.0-or-later
#include "gl_display.h"
#include "gl_hd.h"
#include "guest.h"
#include "hd.h"
#include "hd_image.h"
#include "texnames.h"
#include <glad/gl.h>
#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>

static constexpr char stem[]="tex1_128x128_m_123456789abcdef0_14";
static unsigned expected_id,texture;
static gx::TexData reference;
static unsigned prior_errors;
namespace gl_render {
void error(const char *,...) { ++prior_errors; }
}

namespace gx {
Batch::~Batch()=default;

// Observe the handoff to the GX renderer. The loader, worker, upload code
// and GL context are real. No draw may see an incomplete replacement.
void bind_hd(uint32_t id,uint64_t hash,unsigned name,unsigned w,unsigned h,unsigned levels) {
    assert(id && id==expected_id && hash==id*19 && glIsTexture(name));
    assert(w==reference.width && h==reference.height && levels==reference.levels.size());
    texture=name;
    expected_id=0;
}
}

static void check_image() {
    glBindTexture(GL_TEXTURE_2D,texture);
    for (unsigned level=0;level<reference.levels.size();++level) {
        const auto &expected=reference.levels[level];
        GLint w=0,h=0,compressed=0;
        glGetTexLevelParameteriv(GL_TEXTURE_2D,level,GL_TEXTURE_WIDTH,&w);
        glGetTexLevelParameteriv(GL_TEXTURE_2D,level,GL_TEXTURE_HEIGHT,&h);
        glGetTexLevelParameteriv(GL_TEXTURE_2D,level,GL_TEXTURE_COMPRESSED,&compressed);
        assert(w==std::max(1,int(reference.width>>level)));
        assert(h==std::max(1,int(reference.height>>level)));
        assert(bool(compressed)==hd::compressed(reference));
        std::vector<uint32_t> actual(expected.size());
        if (compressed) {
            GLint size=0;
            glGetTexLevelParameteriv(GL_TEXTURE_2D,level,GL_TEXTURE_COMPRESSED_IMAGE_SIZE,&size);
            assert(size_t(size)==4*actual.size());
            glGetCompressedTexImage(GL_TEXTURE_2D,level,actual.data());
        } else
            glGetTexImage(GL_TEXTURE_2D,level,GL_RGBA,GL_UNSIGNED_BYTE,actual.data());
        assert(glGetError()==GL_NO_ERROR && actual==expected);
    }
}

static void request(gx::Batch &b,unsigned id) {
    auto t=std::make_shared<gx::TexData>();
    t->id=id;
    t->hash=id*19;
    t->width=t->height=128;
    t->levels.emplace_back(128*128,0xff00ffff);
    hd::replace(*t,stem);
    b.new_textures.push_back(t);
}

enum Mode { Preload, Demand, Cancel };

static void exercise(const std::string &dir,bool bc7,Mode mode) {
    using namespace std::chrono;
    assert(guest_texture_pack(dir.c_str(),1)==1);
    hd::start(bc7,true);
    assert(hd::enabled());
    gl_hd::start();
    expected_id=texture=0;
    gx::Batch b;
    const bool race=mode!=Preload;
    if (race) {
        request(b,11);
        request(b,12);
    }
    size_t bytes=0,total=0;
    for (const auto &level:reference.levels) total+=level.size()*4;
    assert(total>1024*1024);
    const auto deadline=steady_clock::now()+seconds(5);
    // Menu preload has no prior request. In a race, retire the first
    // alias during an upload and complete the rest on intermediate ticks.
    gx::Batch *batch=race ? &b : nullptr;
    prior_errors=0;
    while (bytes<total) {
        assert(steady_clock::now()<deadline);
        if (mode==Demand && bytes && !prior_errors) glDrawBuffer(GL_TEXTURE_2D);
        size_t sent=gl_hd::pump(batch,race);
        assert(sent<=(race ? 48u : 96u)*1024 && glGetError()==GL_NO_ERROR);
        bytes+=sent;
        assert(bytes<=total && !texture);
        b.new_textures.clear();
        if (bytes<total) assert(!gl_hd::stats().completed);
        if (!sent) std::this_thread::sleep_for(milliseconds(1));
        if (!bytes) continue;
        if (mode==Cancel) {
            assert(bytes<total);
            gl_hd::stop();
            hd::stop();
            assert(glGetError()==GL_NO_ERROR);
            return;
        }
        if (batch) {
            if (b.dead_textures.empty()) b.dead_textures.push_back(11);
            else batch=nullptr;
        }
    }
    b.dead_textures.clear();
    if (!race) request(b,12);
    expected_id=12;
    assert(!gl_hd::pump(&b,true) && !expected_id);
    auto stats=gl_hd::stats();
    assert(prior_errors==unsigned(mode==Demand));
    assert(stats.completed==1 && stats.binds==1 && !stats.failed);
    if (!race) assert(stats.preloaded==1);
    check_image();

    // A new GX identity should borrow the same GL object without uploading.
    const unsigned original=texture;
    b.new_textures.clear();
    b.dead_textures={12};
    request(b,13);
    expected_id=13;
    assert(!gl_hd::pump(&b,true) && !expected_id && texture==original);
    auto next=gl_hd::stats();
    assert(next.completed==1 && next.binds==2 && next.reused>stats.reused);
    assert(next.resident==stats.resident && next.resident && !next.failed);
    gl_hd::stop();
    hd::stop();
    assert(!glIsTexture(original) && glGetError()==GL_NO_ERROR);
}

int main(int argc,char **argv) {
    assert(argc==2 && gl_display_init(1440,60,[](const char *,int){})==60);
    GLint major=0,minor=0;
    glGetIntegerv(GL_MAJOR_VERSION,&major);
    glGetIntegerv(GL_MINOR_VERSION,&minor);
    const bool bc7=major>4 || (major==4 && minor>=2);
    for (auto folder:{"/dds","/png"}) {
        const std::string dir=std::string(argv[1])+folder;
        auto *pack=texpack_open((dir+"/textures.zip").c_str());
        reference={};
        assert(pack && hd::read_image(pack,stem,reference,bc7));
        texpack_close(pack);
        for (Mode mode:{Cancel,Preload,Demand}) exercise(dir,bc7,mode);
    }
    gl_display_shutdown();
    std::puts("GL texture warmup, sliced uploads, readback, cancellation and reuse passed.");
}
