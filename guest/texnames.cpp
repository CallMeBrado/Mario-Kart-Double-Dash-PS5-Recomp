// SPDX-License-Identifier: GPL-3.0-or-later
#include "texnames.h"
#include "gx/texture.h"
#include <algorithm>
#include <bit>
#include <cstdio>
#include <cstring>

namespace hd {
namespace {
// XXH64, seed zero, for Dolphin file identifiers. The port and its test
// host are little-endian. The tiled texture and TLUT may be unaligned.
static_assert(std::endian::native == std::endian::little);
constexpr uint64_t p1 = 0x9e3779b185ebca87ULL, p2 = 0xc2b2ae3d27d4eb4fULL,
                   p3 = 0x165667b19e3779f9ULL, p4 = 0x85ebca77c2b2ae63ULL,
                   p5 = 0x27d4eb2f165667c5ULL;

template<typename T>
T read(const uint8_t *&src) {
    T value;
    std::memcpy(&value, src, sizeof value);
    src += sizeof value;
    return value;
}

uint64_t mix(uint64_t acc, uint64_t lane) {
    return std::rotl(acc + lane * p2, 31) * p1;
}

uint64_t xxh64(const uint8_t *src, uint32_t size) {
    const uint8_t *end = src + size;
    uint64_t h = p5;
    if (size >= 32) {
        uint64_t lanes[4] = {p1 + p2, p2, 0, -p1};
        do {
            for (auto &v : lanes) v = mix(v, read<uint64_t>(src));
        } while (end - src >= 32);
        h = std::rotl(lanes[0], 1) + std::rotl(lanes[1], 7) +
            std::rotl(lanes[2], 12) + std::rotl(lanes[3], 18);
        for (auto v : lanes) h = (h ^ mix(0, v)) * p1 + p4;
    }
    h += size;
    while (end - src >= 8)
        h = std::rotl(h ^ mix(0, read<uint64_t>(src)), 27) * p1 + p4;
    if (end - src >= 4)
        h = std::rotl(h ^ (read<uint32_t>(src) * p1), 23) * p2 + p3;
    while (src < end) h = std::rotl(h ^ (*src++ * p5), 11) * p1;
    h = (h ^ (h >> 33)) * p2;
    h = (h ^ (h >> 29)) * p3;
    return h ^ (h >> 32);
}
}

// Match Dolphin's TextureInfo::CalculateTextureName. Unlike the renderer
// cache key this includes only the block-padded base level. Paletted names
// use the complete interval between the lowest and highest referenced index.
bool texture_name(char (&stem)[64], const gx::TexParams &p,
                  const uint8_t *base, uint32_t bytes,
                  const uint8_t *palette, uint32_t entries) {
    if (!base || !bytes) return false;
    char tlut[18] = "";
    if (p.fmt == gx::TF_CI4 || p.fmt == gx::TF_CI8 || p.fmt == gx::TF_CI14X2) {
        if (!palette) return false;
        uint32_t lo = entries, hi = 0;
        auto use = [&](uint32_t i) { lo = std::min(lo, i); hi = std::max(hi, i); };
        if (p.fmt == gx::TF_CI4) {
            for (uint32_t i = 0; i < bytes; ++i) {
                use(base[i] >> 4);
                use(base[i] & 15);
            }
        } else if (p.fmt == gx::TF_CI8) {
            for (uint32_t i = 0; i < bytes; ++i) use(base[i]);
        } else {
            if (bytes % 2) return false;
            for (uint32_t i = 0; i < bytes; i += 2)
                use(((base[i] & 63) << 8) | base[i + 1]);
        }
        if (hi >= entries) return false;
        const auto hash = xxh64(palette + lo * 2, (hi - lo + 1) * 2);
        std::snprintf(tlut, sizeof tlut, "_%016llx", (unsigned long long)hash);
    }
    int n = std::snprintf(stem, sizeof stem, "tex1_%ux%u%s_%016llx%s_%u",
                          p.width, p.height, p.levels > 1 ? "_m" : "",
                          (unsigned long long)xxh64(base, bytes), tlut, p.fmt);
    return n > 0 && n < (int)sizeof stem;
}
}
