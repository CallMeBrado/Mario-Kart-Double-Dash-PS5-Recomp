// SPDX-License-Identifier: GPL-3.0-or-later
#include "../guest/tev.h"
#include <cassert>
#include <cstdio>

static gx::PixelState single(uint32_t c, uint32_t a) {
    gx::PixelState st{};
    st.bp[0xf6] = 4;
    st.bp[0xf7] = 14; // Identity swap table.
    st.bp[0xf3] = 0x3f0000; // Always pass.
    st.bp[0xc0] = c;
    st.bp[0xc1] = a;
    return st;
}

static bool reference(unsigned f, unsigned value, unsigned threshold) {
    switch (f) {
    case 0: return false;
    case 1: return value < threshold;
    case 2: return value == threshold;
    case 3: return value <= threshold;
    case 4: return value > threshold;
    case 5: return value != threshold;
    case 6: return value >= threshold;
    default: return true;
    }
}

// Replay the programs seen in Double Dash's track and menu captures with
// random inputs. Pointing stage 0's raster swap at a duplicate identity
// table forces the scalar path without changing any shader operation.
static void test_specialized() {
    uint32_t seed = 7;
    auto rnd = [&]() { return seed = 1664525u * seed + 1013904223u; };
    auto check = [&](unsigned order, std::initializer_list<unsigned> program) {
        gx::PixelState st = single(0, 0);
        st.bp[0] = (program.size()/2 - 1) << 10;
        st.bp[0x28] = order;
        st.bp[0x29] = 0x3c0;
        std::copy(program.begin(), program.end(), st.bp + 0xc0);
        for (unsigned iter=0; iter<128; ++iter) {
            constexpr unsigned tests[] = {0x7f0000, 0x640000, 0x1eff80, 0x3f0000};
            st.bp[0xf3] = iter & 4 ? rnd() : tests[iter & 3];
            for (auto &reg : st.tev_reg) for (auto &v : reg) v = rnd();
            for (auto &reg : st.tev_konst) for (auto &v : reg) v = rnd();
            // Vary all constant selections, depth texture swap and inputs.
            st.bp[0xf6] = (rnd() & ~15u) | 4;
            st.bp[0xf7] = (rnd() & ~15u) | 14;
            st.bp[0xf8] = (rnd() & ~15u) | (iter & 15u);
            st.bp[0xf9] = rnd();
            st.bp[0xfa] = 4;
            st.bp[0xfb] = 14;
            Tev fast(st);
            st.bp[0xc1] |= 2;
            Tev scalar(st);
            st.bp[0xc1] &= ~2u;
#if defined(__AVX2__)
            assert(fast.has_wide() == (st.bp[0xc0] != 0x1382cf));
            assert(!scalar.has_wide());
            uint32_t v[8], t[8], u[8], w[8], expected[8];
            auto load = [](const uint32_t *src) {
                return _mm256_loadu_si256(reinterpret_cast<const __m256i *>(src));
            };
#endif
            for (unsigned j=0; j<128; ++j) {
                uint32_t tex[16] = {rnd(), rnd(), rnd()};
                uint32_t raster = rnd(), a, b;
                if (j == 0) raster = tex[0] = 0xffffffff;
                if (j == 1) raster = tex[0] = 0;
                bool ok = fast.shade(raster, 0, tex, a);
                assert(scalar.shade(raster, 0, tex, b) == ok && a == b);
#if defined(__AVX2__)
                assert(ok == fast.passes_alpha(a));
                if (!fast.has_wide()) continue;
                unsigned lane = j & 7;
                v[lane] = raster;
                t[lane] = tex[0];
                u[lane] = tex[1];
                w[lane] = tex[2];
                expected[lane] = b;
                if (lane == 7) {
                    __m256i actual = fast.shade_wide(load(v), load(t), load(u), load(w));
                    auto same = _mm256_cmpeq_epi32(actual, load(expected));
                    assert(_mm256_movemask_epi8(same) == -1);
                }
#endif
            }
        }
    };
    check(0x3c0, {0x08f8c2, 0x08fff0});
    check(0x3c0, {0x08f8c2, 0x08ffc0});
    check(0x3c0, {0x086482, 0x08fff0});
    check(0x3c0, {0x08fec8, 0x08fa70});
    check(0x3c03c0, {0x18fd8f, 0x08ffe0, 0x08fe08, 0x08ffe0});
    check(0x000, {0x08fffa, 0x08ffd0});
    check(0x040, {0x08f8af, 0x08f2f0});
    check(0x040, {0x08fa8f, 0x00fff0});
    check(0x040, {0x08428f, 0x08ff90});
    check(0x040, {0x08f8a2, 0x08f0f0});
    check(0x049040, {0x08f48f, 0x08ea70, 0x08f820, 0x00ff80});
    check(0x049040, {0x08f48f, 0x08ffc0, 0x08f820, 0x00ff80});
    check(0x040, {0x0a8ffe, 0x089ff0});
    check(0x3c0, {0x088fff, 0x089ff0});
    check(0x3c0, {0x088fff, 0x089ff0, 0x08f0af, 0x08e2f0});
    check(0x3c0, {0x08889f, 0x082a70});
    check(0x3c0, {0x08f28f, 0x08f0f0});
    check(0x049040, {0x08248f, 0x08f2f0, 0x08f8e0, 0x00ff80});
    check(0x040, {0x08f8af, 0x08bff0});
    check(0x040, {0x08f8a2, 0x08f2f0});
    check(0x040, {0x08f8a2, 0x08fff0});
    check(0x040, {0x08f8a2, 0x08ffc0});
    check(0x040, {0x08f8a2, 0x08bff0});
    check(0x049040, {0x08f8a2, 0x08fff0, 0x08f380, 0x00fff0});
    check(0x049040, {0x08f8a2, 0x08fff0, 0x08f830, 0x08fff0});
    check(0x040, {0x38fa88, 0x08fff0});
    check(0x040, {0x08fff4, 0x289f90});
    check(0x040, {0x08ca8f, 0x08f670});
    check(0x040, {0x08248f, 0x08ffd0});
    check(0x3c0, {0x08248f, 0x082a70});
    check(0x3c0, {0x08248f, 0x082a70, 0x08fa0f, 0x08f470});
    check(0x3c0, {0x08248f, 0x08ffa0, 0x08fa0f, 0x08f470});
    check(0x0493c0, {0x08248f, 0x08ffc0, 0x08e680, 0x08ff80});
    check(0x040049, {0x082a8f, 0x00fff0, 0x08f80f, 0x00fff0});
    check(0x049040, {0x08f48f, 0x08ffc0, 0x08f280, 0x08f470});
    check(0x040, {0x08248f, 0x08f2f0});
    check(0x040, {0x0828a2, 0x08f0f0});
    check(0x3c0, {0x08f8cf, 0x08f0f0});
    check(0x3c0, {0x08428f, 0x08f0f0});
    check(0x3c0, {0x08248f, 0x08fa70, 0x08fa06, 0x08ec70});
    check(0x3c0, {0x08248f, 0x08fa70, 0x08fa0f, 0x08ec70});
    check(0x3c0, {0x08248f, 0x082a70, 0x08f0af, 0x08e2f0});
    check(0x049040, {0x08fc8f, 0x08ea70, 0x08f20f, 0x00f070});
    check(0x052040, {0x0c428c, 0x08bff0, 0x00083f, 0x00bff0});
    check(0x049040, {0x08f8a2, 0x08f2f0, 0x08f480, 0x00ff80});
    check(0x049040, {0x08f8af, 0x08f2f0, 0x08fe80, 0x00bff0});
    check(0x049040, {0x08f8a2, 0x08f2f0, 0x08f380, 0x00bff0});
    check(0x052040, {0x083c82, 0x08f2f0, 0x086f80, 0x081ff0, 0x0cfe80, 0x00ff80});
    for (unsigned a : {0x13fd74, 0x00ffa4})
        check(0x3c23c2, {0x1382cf, 0x53ff74, 0x1348cf, a, 0x00fff8, 0x00e0f0});
}

int main() {
    test_specialized();
    uint32_t tex[16]{}, out = 0;
    auto st = single(0x08fff2, 0x08ff90); // C0/A0 fill, signed 11-bit and clamped.
    st.tev_reg[1][0] = (127 << 12) | 0x7ff;
    st.tev_reg[1][1] = (17 << 12) | 512;
    assert(Tev(st).constant(out) && out == 0x7fff1100);
    assert(Tev(st).rasters() == 0 && Tev(st).textures() == 0);
    st.bp[0xf3] = 0;
    assert(!Tev(st).shade(0, 0, tex, out));
    st = single(0x08fffe, 0x08ffe0);
    st.bp[0xf6] |= (12 << 4) | (28 << 9);
    st.tev_konst[0][0] = (44 << 12) | 11;
    st.tev_konst[0][1] = (22 << 12) | 33;
    assert(Tev(st).constant(out) && out == 0x2c21160b);

    st = single(0x08fff8, 0x08ffc4);
    st.bp[0x28] = 64;
    st.bp[0xf8] = 6;
    st.bp[0xf9] = 12;
    tex[0] = 0x44332211;
    assert(Tev(st).shade(0, 0, tex, out) && out == 0x44112233);
    st.bp[0x28] = 0;
    assert(Tev(st).constant(out) && out == 0xffffffff);

    st = single(0x08f8af, 0x08f2f0); // TEX * RAS.
    st.bp[0x28] = 64;
    Tev quick(st);
    st.bp[0xc0] &= ~(1 << 19); // Equivalent result without clamping, generic path.
    Tev full(st);
    for (unsigned a = 0; a < 256; ++a) {
        for (unsigned b = 0; b < 256; ++b) {
            tex[0] = a * 0x01010101u;
            uint32_t raster = b * 0x01010101u;
            uint32_t expected = ((a * (b + (b >> 7)) + 128) >> 8) * 0x01010101u;
            assert(quick.shade(raster, 0, tex, out) && out == expected);
            assert(full.shade(raster, 0, tex, out) && out == expected);
        }
    }
    st = single(0x08fff8, 0x08ffc0); // PREV * second texture.
    st.bp[0] = 1 << 10;
    st.bp[0x28] = 64 | (64 << 12);
    st.bp[0xc2] = 0x08f08f;
    st.bp[0xc3] = 0x08e270;
    tex[0] = 0x401020ff;
    tex[1] = 0x8000ff80;
    assert(Tev(st).shade(0, 0, tex, out) && out == 0x20002080);

    // Two opening-screen variants. Compare the shortcut to a generic
    // equivalent with an unnecessary clamp removed from the second stage.
    uint32_t seq = 0;
    auto rnd = [&]() { return seq = 1664525u * seq + 1013904223u; };
    for (auto alpha : {0x08ffa0, 0x082a70}) {
        st = single(0x08248f, alpha);
        st.bp[0] = 1 << 10;
        st.bp[0x28] = 0x3c0;
        st.bp[0xc3] = 0x08f470;
        for (int j = 0; j < 32; ++j) {
            st.tev_reg[1][0] = j ? rnd() : 0;
            st.tev_reg[1][1] = j ? rnd() : 0;
            st.tev_reg[2][0] = j ? rnd() : 0xff0ff;
            st.tev_reg[2][1] = j ? rnd() : 0xff0ff;
            st.bp[0xc2] = 0x08fa0f;
            Tev fast(st);
            assert(fast.textures() == 1 && fast.rasters() == 1);
            st.bp[0xc2] = 0x00fa0f;
            Tev ref(st);
            for (int trial = 0; trial < 256; ++trial) {
                tex[0] = rnd();
                uint32_t col = trial & 1 ? rnd() : 0xffffffffu, other;
                assert(fast.shade(col, 0, tex, out));
                assert(ref.shade(col, 0, tex, other) && out == other);
            }
        }
    }

    st = single(0x0b8acf, 0x0bff70); // R8 comparison gates RGB and alpha.
    st.bp[0x28] = 64;
    tex[0] = 9;
    assert(Tev(st).shade(0xffffff08, 0, tex, out) && out == 0xffffffff);
    assert(Tev(st).shade(9, 0, tex, out) && out == 0);
    st = single(0x08fffa, 0x08ffd0); // RAS1, every pair of alpha tests and operator.
    st.bp[0x28] = 1 << 7;
    for (unsigned mode = 0; mode < 256; ++mode) {
        st.bp[0xf3] = (mode << 16) | (155 << 8) | 127;
        Tev shader(st);
        for (unsigned a = 0; a < 256; ++a) {
            bool p = reference(mode & 7, a, 127);
            bool q = reference((mode >> 3) & 7, a, 155);
            bool result[] = {p && q, p || q, p != q, p == q};
            assert(shader.shade(0, a << 24, tex, out) == result[mode >> 6]);
        }
    }
    puts("TEV tests passed");
}
