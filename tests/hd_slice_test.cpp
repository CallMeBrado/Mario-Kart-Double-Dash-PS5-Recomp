// SPDX-License-Identifier: GPL-3.0-or-later
#include "hd_slice.h"
#include <cassert>
#include <cstdio>
#include <limits>

static void check(unsigned width,unsigned height,bool bc7) {
    const unsigned side=bc7 ? 4 : 1;
    const size_t unit=bc7 ? 16 : 4;
    auto blocks=[side](unsigned pixels) { return (pixels+side-1)/side; };
    gx::TexData t{};
    t.width=width;
    t.height=height;
    for (unsigned w=width,h=height;;w=std::max(1u,w/2),h=std::max(1u,h/2)) {
        t.levels.emplace_back(blocks(w)*blocks(h)*unit/4);
        if (w==1 && h==1) break;
    }

    hd::Cursor cursor;
    hd::Slice s{};
    // Vary the available space, including a single block and a partial row.
    const size_t budgets[]={unit,unit*3+1,16384,65535,128*1024};
    unsigned frame=0;
    for (unsigned level=0;level<t.levels.size();++level) {
        const unsigned w=std::max(1u,width>>level), h=std::max(1u,height>>level);
        const size_t stride=blocks(w)*unit;
        size_t consumed=0;
        while (consumed<t.levels[level].size()*4) {
            assert(!cursor.done(t));
            assert(!cursor.next(t,bc7,unit-1,s));
            size_t budget=budgets[frame++%5];
            assert(cursor.next(t,bc7,budget,s));
            assert(s.level==level && s.offset==consumed);
            assert(s.bytes>0 && s.bytes<=budget && s.w && s.h);
            assert(s.x+s.w<=w && s.y+s.h<=h);
            assert(s.x%side==0 && s.y%side==0);
            assert(s.w%side==0 || s.x+s.w==w);
            assert(s.h%side==0 || s.y+s.h==h);
            assert(s.offset==s.y/side*stride+s.x/side*unit);
            assert(s.bytes==blocks(s.w)*blocks(s.h)*unit);
            if (s.h>side) assert(s.x==0 && s.w==w);
            if (!s.x && budget>=stride)
                assert(s.h==std::min<size_t>(h-s.y,budget/stride*side));
            consumed+=s.bytes;
        }
        assert(consumed==h/side*stride+(h%side ? stride : 0));
    }
    assert(cursor.done(t));
    assert(!cursor.next(t,bc7,std::numeric_limits<size_t>::max(),s));
}

int main() {
    assert(hd::ps5_storage(1,1,1)==16384);
    assert(hd::ps5_storage(64,64,1)==16384);
    assert(hd::ps5_storage(65,64,1)==32768);
    assert(hd::ps5_storage(64,64,2)==32768);
    // 17 rows of 768 bytes, then 9 rows of 512 bytes for the 65-wide mip.
    assert(hd::ps5_storage(129,17,2)==32768);
    assert(hd::ps5_storage(4096,2048,1)==32*1024*1024);
    for (bool bc7:{false,true}) {
        for (unsigned w=1;w<=31;++w)
            for (unsigned h=1;h<=31;++h) check(w,h,bc7);
        check(8192,7,bc7);
        check(3,8191,bc7);
        check(1920,1080,bc7);
    }
    check(4096,2048,true); // 8 MiB at the top level alone.
    std::puts("Contiguous BC7 and RGBA8 upload slices passed.");
}
