// SPDX-License-Identifier: GPL-3.0-or-later
#include "texnames.h"
#include "gx/texture.h"
#include <cassert>
#include <cstring>

int main() {
    // Reference names from seed-zero XXH64 on synthetic GX tiles.
    uint8_t storage[65], palette[32];
    uint8_t *tile = storage + 1;
    for (unsigned i = 0; i < 64; ++i) tile[i] = i;
    for (unsigned i = 0; i < sizeof palette; ++i) palette[i] = 3 * i + 1;
    gx::TexParams p{};
    p.fmt = gx::TF_CMPR;
    p.width = p.height = 8;
    p.levels = 1;
    char name[64];
    assert(hd::texture_name(name, p, tile, 32, nullptr, 0));
    assert(!std::strcmp(name, "tex1_8x8_cbf59c5116ff32b4_14"));
    p.levels = 2;
    tile[32] ^= 255; // Mip data is excluded, only the name prefix changes.
    assert(hd::texture_name(name, p, tile, 32, nullptr, 0));
    assert(!std::strcmp(name, "tex1_8x8_m_cbf59c5116ff32b4_14"));
    assert(!hd::texture_name(name, p, tile, 0, nullptr, 0));

    // Indices 2 and 8 select the entire inclusive interval of TLUT entries.
    p.levels = 1;
    p.fmt = gx::TF_CI4;
    std::memset(tile, 0x28, 32);
    assert(hd::texture_name(name, p, tile, 32, palette, 16));
    assert(!std::strcmp(name, "tex1_8x8_5903925125e273ac_d639de2e469e3a4a_8"));
    palette[3] ^= 255;
    palette[18] ^= 255;
    p.fmt = gx::TF_CI8;
    p.height = 4;
    std::memset(tile, 2, 16);
    std::memset(tile + 16, 8, 16);
    assert(hd::texture_name(name, p, tile, 32, palette, 9));
    assert(!std::strcmp(name, "tex1_8x4_3516fc0fa7961141_d639de2e469e3a4a_9"));
    assert(!hd::texture_name(name, p, tile, 32, palette, 8));
    assert(!hd::texture_name(name, p, tile, 32, nullptr, 9));
    p.fmt = gx::TF_CI14X2;
    p.width = 4;
    for (unsigned i = 0; i < 32; i += 2) tile[i] = 0x80;
    assert(hd::texture_name(name, p, tile, 32, palette, 16));
    assert(!std::strcmp(name, "tex1_4x4_e29100a576177f5d_d639de2e469e3a4a_10"));
    assert(!hd::texture_name(name, p, tile, 31, palette, 16));
}
