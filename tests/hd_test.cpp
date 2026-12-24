// SPDX-License-Identifier: GPL-3.0-or-later
#include "guest.h"
#include "hd.h"
#include "hd_image.h"
#include "texnames.h"
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <utility>

namespace gx { Batch::~Batch()=default; }

constexpr char png[]="tex1_2x2_m_0123456789abcdef_14";
constexpr char dds[]="tex1_4x2_m_fedcba9876543210_14";

static void check_png(const gx::TexData &t) {
    assert(t.width==4 && t.height==4 && !hd::compressed(t) && t.levels.size()==3);
    for (unsigned level=0;level<3;++level) {
        assert(t.levels[level].size()==(16u>>(level*2)));
        for (auto pixel:t.levels[level]) assert(pixel==0x80030201u+level);
    }
}

static void check_dds(const gx::TexData &t,bool native,const unsigned char *blocks) {
    assert(t.width==8 && t.height==4 && hd::compressed(t)==native && t.levels.size()==4);
    for (unsigned level=0;level<4;++level) {
        const auto &data=t.levels[level];
        if (native) {
            assert(data.size()==(level ? 4 : 8));
            assert(!std::memcmp(data.data(),blocks,data.size()*4));
            blocks+=data.size()*4;
        } else {
            constexpr size_t pixels[]={32,8,2,1};
            assert(data.size()==pixels[level]);
            for (size_t i=0;i<data.size();++i) {
                unsigned red=level ? 18+level*2 : (i%8<4 ? 16 : 18);
                assert(data[i]==0xfe302000u+red);
            }
        }
    }
}

static void exercise(const char *dir,bool native,const unsigned char *blocks) {
    using namespace std::chrono;
    assert(guest_texture_pack(dir,1)==2);
    hd::start(native);
    assert(hd::enabled());
    gx::Batch batch;
    auto add=[&](uint32_t id,const char *stem,unsigned w,unsigned h,uint64_t hash) {
        auto t=std::make_shared<gx::TexData>();
        t->id=id; t->hash=hash; t->width=w; t->height=h;
        t->levels.emplace_back(w*h,0xffff00ffu);
        hd::replace(*t,stem);
        batch.new_textures.push_back(t);
    };
    add(1,"missing",2,2,1);
    add(2,png,32,32,0xd9bf097d38c295b5ULL); // Cross prompt
    add(3,png,80,56,0x6933dcd797b31557ULL); // DualSense player icon
    add(4,png,2,2,4); // retired before first upload
    add(5,dds,4,2,5); // retired while queued or ready
    add(6,png,2,2,66);
    add(7,dds,4,2,77);
    batch.dead_textures={4};
    hd::apply(batch);
    assert(batch.new_textures.size()==7);
    auto originals=std::move(batch.new_textures);
    batch.new_textures.clear();
    batch.dead_textures={5};
    // The last job acts as a fence. No early match, retired ID or reserved
    // prompt should have been uploaded by the time it comes through.
    unsigned seen=0;
    auto deadline=steady_clock::now()+seconds(5);
    while (seen<2 && steady_clock::now()<deadline) {
        size_t uploaded=hd::apply(batch,true);
        size_t bytes=0;
        for (const auto &t:batch.new_textures) {
            for (const auto &level:t->levels) bytes+=4*level.size();
            if (!seen) {
                assert(t->id==6 && t->hash==66);
                check_png(*t);
            } else {
                assert(t->id==7 && t->hash==77);
                check_dds(*t,native,blocks);
            }
            ++seen;
        }
        assert(bytes==uploaded && batch.new_textures.size()<=2);
        batch.dead_textures.clear();
        batch.new_textures.clear();
        if (seen<2) std::this_thread::sleep_for(milliseconds(1));
    }
    assert(seen==2);
    for (auto &t:originals) assert(t->levels.size()==1 && t->levels[0][0]==0xffff00ffu);
    batch.dead_textures={6,7};
    hd::apply(batch);
    assert(batch.new_textures.empty());
    hd::stop();
    assert(!hd::enabled());
}

int main(int argc,char **argv) {
    assert(argc==2);
    std::string dir=argv[1], path=dir+"/textures.zip";
    assert(!guest_texture_pack((dir+"/missing").c_str(),1));
    hd::start(true);
    assert(!hd::enabled());
    hd::stop();
    assert(texpack_validate(path.c_str())==2);
    assert(guest_texture_pack(dir.c_str(),0)==2); // installed but switched off
    hd::start(true);
    assert(!hd::enabled());
    hd::stop();
    auto *pack=texpack_open(path.c_str());
    size_t bytes;
    int is_dds;
    auto *file=texpack_read(pack,dds,&bytes,&is_dds);
    assert(file && is_dds && bytes==148+5*16);
    texpack_close(pack);
    for (bool native:{false,true}) exercise(dir.c_str(),native,file+148);
    std::free(file);
    std::puts("HD PNG mips, BC7 uploads, RGBA decode, reserved UI and async texture lifetime passed.");
}
