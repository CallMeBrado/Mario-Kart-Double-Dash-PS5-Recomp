// SPDX-License-Identifier: GPL-3.0-or-later
#include "hd_image.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include "third_party/stb_image.h"
#define BCDECDEF static inline
#define BCDEC_IMPLEMENTATION
#include "third_party/bcdec.h"

namespace hd {
namespace {
using Buffer=std::unique_ptr<unsigned char, decltype(&std::free)>;
uint32_t word(const unsigned char *src) {
    uint32_t n;
    std::memcpy(&n,src,sizeof n);
    return n;
}

// texpack_read verifies the full DDS payload, dimensions and block count.
// The software renderer needs RGBA8 even for partial 4x4 tiles at small mips.
void dds(gx::TexData &out,const unsigned char *data,bool native) {
    unsigned w=out.width=word(data+16), h=out.height=word(data+12);
    const unsigned levels=word(data+28);
    native=native && w>=4 && h>=4;
    const unsigned char *src=data+148;
    for (unsigned l=0;l<levels;++l) {
        size_t bytes=((w+3)/4)*((h+3)/4)*16;
        if (native) {
            auto &blocks=out.levels.emplace_back(bytes/4);
            std::memcpy(blocks.data(),src,bytes);
            src+=bytes;
        } else {
            auto &pixels=out.levels.emplace_back(w*h);
            for (unsigned y=0;y<h;y+=4) for (unsigned x=0;x<w;x+=4) {
                uint64_t block[2];
                uint32_t tile[16];
                std::memcpy(block,src,16);
                bcdec_bc7(block,tile,16);
                for (unsigned j=0;j<std::min(4u,h-y);++j)
                    std::memcpy(&pixels[(y+j)*w+x],tile+j*4,std::min(4u,w-x)*4);
                src+=16;
            }
        }
        w=std::max(1u,w/2);
        h=std::max(1u,h/2);
    }
}
}

bool read_image(TexPack *pack,const char *stem,gx::TexData &out,bool native_bc7) {
    char name[80];
    for (int level=0;level<14;++level) {
        int is_dds=0;
        size_t size=0;
        if (level) std::snprintf(name,sizeof name,"%s_mip%d",stem,level);
        Buffer file(texpack_read(pack,level ? name : stem,&size,&is_dds),std::free);
        if (!file) break;
        if (is_dds) {
            if (!level) dds(out,file.get(),native_bc7);
            break;
        }
        int w,h,channels;
        Buffer rgba(stbi_load_from_memory(file.get(),int(size),&w,&h,&channels,4),std::free);
        if (!rgba) break;
        if (!level) {
            out.width=w;
            out.height=h;
        } else if (unsigned(w)!=std::max(1u,out.width>>level) ||
                   unsigned(h)!=std::max(1u,out.height>>level)) break;
        auto &pixels=out.levels.emplace_back(size_t(w)*h);
        std::memcpy(pixels.data(),rgba.get(),pixels.size()*4);
        if (w==1 && h==1) break;
    }
    return !out.levels.empty();
}
}
