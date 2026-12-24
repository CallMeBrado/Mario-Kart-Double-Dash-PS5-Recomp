// SPDX-License-Identifier: GPL-3.0-or-later
#include "../guest/raster.cpp"
#include <cassert>
#include <cstdio>
#include <random>

gx::Batch::~Batch()=default;
using namespace raster;

#ifdef __AVX2__
static void test_blending() {
    std::mt19937 rng(41);
    for (unsigned mode=0;mode<4096;++mode) {
        if (!wide::supports_blend(mode)) continue;
        unsigned mask=((mode&8)?0xffffffu:0)|((mode&16)?0xff000000u:0);
        for (int j=0;j<16;++j) {
            alignas(32) uint32_t src[8],dst[8],out[8];
            for (int i=0;i<8;++i) {
                src[i]=i<2 ? (i ? ~0u : 0) : rng();
                dst[i]=rng();
            }
            auto result=wide::blend8(_mm256_load_si256((const __m256i*)src),
                                   _mm256_load_si256((const __m256i*)dst),mode,mask);
            _mm256_store_si256((__m256i*)out,result);
            for (int i=0;i<8;++i) assert(out[i]==blend(src[i],dst[i],mode));
        }
    }
}
#endif

static void check_axis(int source,int target) {
    Axis axis;
    axis.configure(source,target);
    for (int i=0;i<target;++i) {
        int p=(2*i+1)*source/(2*target);
        assert(axis.center[i]==p+.5f);
        assert(axis.lower[p]==i && axis.lower[p+1]==i+1);
    }
    assert(axis.lower.front()==0 && axis.lower.back()==target);
}

static void test_readback() {
    configure(1440);
    Batch screen;
    screen.cmds.resize(3);
    screen.cmds[0].type=CmdType::Draw; // Empty draw, no pixel state.
    screen.cmds[1].type=CmdType::Present;
    screen.cmds[2].type=CmdType::EfbCopy;
    auto &cc=screen.cmds[2].copy;
    cc.to_xfb=cc.clear=cc.clear_color=cc.clear_z=true;
    cc.src_w=W; cc.src_h=H;
    cc.clear_rgba=0x11223344;
    cc.clear_z_value=65537;
    screen.cmds[1].copy=cc;
    assert(display_only(screen));
    cc.clear_z=false;
    assert(!display_only(screen));
    cc.clear_z=true;
    assert(submit(screen,true) && front_visible);
    assert(submit(screen,true) && front_visible);
    std::vector<uint32_t> out(1920*1080);
    present(out.data(),1920);
    // Scanout forces opaque alpha, while EFB readback retains all channels.
    assert(out[240]==0xff112233 && out[1079*1920+1679]==0xff112233);

    // A texture copy must see the full EFB, including its bottom right
    // sample, even after compact rendering, empty and skipped batches.
    cc.clear_rgba=0x010203ff;
    assert(!submit(screen,false));
    Batch empty;
    assert(!submit(empty,true));
    Batch read;
    read.cmds.resize(1);
    read.cmds[0].type=CmdType::EfbCopy;
    auto &copy=read.cmds[0].copy;
    copy.src_x=W-1; copy.src_y=H-1;
    copy.src_w=copy.src_h=copy.dst_w=copy.dst_h=1;
    copy.tex_id=12;
    assert(!submit(read,true));
    assert(textures.at(12)->levels[0][0]==0x44332211);
    assert(depth.back()==65537);
    assert(!display_only(screen));
    assert(submit(screen,true) && !front_visible);
    assert(submit(screen,true) && front_visible);
    shutdown();
}

int main() {
    for (int h : {1080,1296,1440}) {
        check_axis(h,1080);
        check_axis(h*4/3,1440);
    }
#ifdef __AVX2__
    test_blending();
#endif
    test_readback();
    puts("Raster sampling, blending and full readback after compact output passed");
}
