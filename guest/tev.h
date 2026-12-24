// SPDX-License-Identifier: GPL-3.0-or-later
// CPU equivalent of the TEV arithmetic in Ethan Nicholas's gcn-recomp
// runtime/gx/shadergen.cpp (MIT). One decoded program per draw.
#pragma once
#include "gx/render.h"
#include <algorithm>
#include <array>
#include <cstdint>
#if defined(__AVX2__)
#include <immintrin.h>
#elif defined(__SSE2__)
#include <emmintrin.h>
#endif

struct Tev {
private:
    using Color = std::array<int, 4>;
    struct Stage {
        uint32_t color, alpha, konst;
        uint8_t tex_swap, ras_swap, channel;
        bool textured;
        int x, y; // Short form for copy (y < 0) or modulation (x * y).
    };
    Stage stages[16];
    Color initial[4];
    unsigned count, test, ras_mask = 0, tex_mask = 0;
    bool simple, fixed, visible, tinted;
    uint32_t fill, tint_lo, tint_hi;

    static Color unpack(uint32_t p) {
        return {int(p & 255), int(p >> 8 & 255), int(p >> 16 & 255), int(p >> 24)};
    }
    static uint32_t pack(const Color &v) {
        return (v[0] & 255) | ((v[1] & 255) << 8) | ((v[2] & 255) << 16) | (uint32_t(v[3]) << 24);
    }
    static uint32_t swap(uint32_t p, unsigned order) {
        if (order == 0xe4) return p;
        uint32_t q = 0;
        for (int i = 0; i < 4; ++i)
            q |= ((p >> (8 * ((order >> (2*i)) & 3))) & 255) << (8*i);
        return q;
    }
    static int konst(const Color k[4], unsigned sel, int i) {
        static constexpr int fractions[] = {255, 223, 191, 159, 128, 96, 64, 32};
        if (sel < 8) return fractions[sel];
        if (sel >= 16) return k[sel & 3][(sel - 16) >> 2];
        if (sel >= 12 && i < 3) return k[sel & 3][i];
        return 255;
    }
    static Color rgb(const Color *src, unsigned sel) {
        if (sel < 12 && !(sel & 1)) return src[sel >> 1];
        if (sel == 14) return src[6];
        int v = sel < 12 ? src[sel >> 1][3] : sel == 12 ? 255 : sel == 13 ? 128 : 0;
        return {v, v, v, v};
    }
    static int combine(uint32_t env, int a, int b, int c, int d, const Color &ca, const Color &cb) {
        unsigned bias = (env >> 16) & 3, scale = (env >> 20) & 3;
        bool op = env & (1 << 18);
        a &= 255;
        b &= 255;
        c &= 255;
        if (bias == 3) {
            // R8, GR16 and BGR24 compare the colour inputs even for alpha.
            if (scale < 3) {
                unsigned mask = 0xffffffu >> (8 * (2 - scale));
                a = int(pack(ca) & mask);
                b = int(pack(cb) & mask);
            }
            if (op ? a == b : a > b) d += c;
        } else {
            c += c >> 7;
            int factor = scale == 3 ? 1 : 1 << scale;
            int round = scale == 3 ? 0 : op ? 127 : 128;
            int lerp = ((a * (256 - c) + b * c) * factor + round) >> 8;
            d = (d + (bias == 1 ? 128 : bias == 2 ? -128 : 0)) * factor + (op ? -lerp : lerp);
            if (scale == 3) d /= 2;
        }
        return env & (1 << 19) ? std::clamp(d, 0, 255) : std::clamp(d, -1024, 1023);
    }
    static void execute(const Stage &s, Color *r) {
        unsigned c = s.color, a = s.alpha;
        Color ca = rgb(r, (c >> 12) & 15), cb = rgb(r, (c >> 8) & 15);
        Color cc = rgb(r, (c >> 4) & 15), cd = rgb(r, c & 15);
        for (int i = 0; i < 3; ++i)
            r[c >> 22][i] = combine(c, ca[i], cb[i], cc[i], cd[i], ca, cb);
        r[a >> 22][3] = combine(a, r[(a >> 13) & 7][3], r[(a >> 10) & 7][3],
                                r[(a >> 7) & 7][3], r[(a >> 4) & 7][3], ca, cb);
    }
    static bool compare(unsigned f, unsigned a, unsigned ref) {
        // GX_LT, EQ, LE, GT, NE and GE are bit sets over <, =, >.
        return (f & (a < ref ? 1 : a == ref ? 2 : 4)) != 0;
    }
    bool passes(unsigned a) const {
        if ((test >> 16) == 0x3f || (test >> 16) == 0x7f) return true;
        if (test == 0x640000) return a != 0;
        if (test == 0x1eff80) return a >= 128;
        bool p = compare(test >> 16, a, test & 255), q = compare(test >> 19, a, (test >> 8) & 255);
        switch (test >> 22) {
        case 0: return p && q;
        case 1: return p || q;
        case 2: return p != q;
        default: return p == q;
        }
    }
    // Common UI programs read matching RGB and alpha from PREV, TEX, RAS
    // or KONST, then write PREV. Decode both stages once for the entire draw.
    static bool shortcut(Stage &s) {
        auto source = [](unsigned rgb, unsigned a) {
            if (rgb == 0 && a == 0) return 0;
            if (rgb == 8 && a == 4) return 1;
            if (rgb == 10 && a == 5) return 2;
            if (rgb == 14 && a == 6) return 3;
            return -1;
        };
        uint32_t c = s.color, a = s.alpha;
        if ((c & 0xfffff0) == 0x08fff0 && (a & 0xffff80) == 0x08ff80) {
            s.x = source(c & 15, (a >> 4) & 7);
            s.y = -1;
            return s.x > 0; // D = PREV could need signed clamping.
        }
        if ((c & 0xfff00f) != 0x08f00f || (a & 0xffe070) != 0x08e070) return false;
        s.x = source((c >> 8) & 15, (a >> 10) & 7);
        s.y = source((c >> 4) & 15, (a >> 7) & 7);
        return s.x >= 0 && s.y >= 0;
    }
    static uint32_t modulate(uint32_t p, uint32_t q) {
        if (p == 0xffffffff) return q;
        if (q == 0xffffffff) return p;
        uint32_t out = 0;
        for (int i = 0; i < 32; i += 8) {
            unsigned b = (p >> i) & 255, c = (q >> i) & 255;
            out |= ((b * (c + (c >> 7)) + 128) >> 8) << i;
        }
        return out;
    }
    // J2D mixes two material colors with the sampled texel, then modulates
    // the result by the vertex color. Most panels have white vertices, and
    // black-to-white endpoints reduce the first stage to the texel itself.
    uint32_t tint(uint32_t texel) const {
        if (tint_lo == 0 && tint_hi == 0xffffffffu) return texel;
        if ((tint_lo & 0xffffff) == 0 && (tint_hi & 0xffffff) == 0xffffff &&
            (tint_lo >> 24) == (tint_hi >> 24))
            return (texel & 0xffffff) | (tint_hi & 0xff000000);
        uint32_t out = 0;
        for (int i = 0; i < 32; i += 8) {
            unsigned a = (tint_lo >> i) & 255, b = (tint_hi >> i) & 255;
            unsigned c = (texel >> i) & 255;
            c += c >> 7;
            out |= ((a * (256 - c) + b * c + 128) >> 8) << i;
        }
        return out;
    }

#if defined(__SSE2__)
public:
    // Programs observed on the track and in the menus. Only specialize
    // exact register operations, enabled samples and identity swizzles.
    // Other states continue through the scalar interpreter.
    enum class Program {
        General, Raster, Modulate, ModulateBias, ModulateRasterAlpha,
        Road, Sky, Background, Tint, TintRasterAlpha, TintModulate,
        TintOverlay, Fade, Palette, PaletteMask, InverseTint, RasterMix,
        LayeredBias, LayeredBiasReverse, LayeredRasterAlpha,
        BiasTextureAlpha, BiasRasterAlpha,
        TextureAlpha, PaletteAlpha, RaceFlash, PaletteModulate,
        CourseModulate, TextureBias, TextureTint, PaletteAdd,
        Icon, IconLayers, LitIcon, GroundAdd, Glow, GlowLayers,
        Highlight, Shadow, DepthBand, DepthAbove
    };
    Program mode() const { return program; }

private:
    Program program = Program::General;
    __m128i material0{}, material1{}, flash_bias{};
    uint32_t alpha, shadow_rgb, low, high;
    uint32_t overlay_lo, overlay_hi;
    unsigned depth_r_shift, depth_g_shift;

    unsigned depth_value(uint32_t texel) const {
        return ((texel >> depth_r_shift) & 255) | (((texel >> depth_g_shift) & 255) << 8);
    }

    static __m128i lanes(uint32_t rgba) {
        return _mm_unpacklo_epi8(_mm_cvtsi32_si128(rgba), _mm_setzero_si128());
    }
    static uint32_t rgba8(__m128i v) {
        return uint32_t(_mm_cvtsi128_si32(_mm_packus_epi16(v, v)));
    }
    static __m128i weight(__m128i v) {
        return _mm_add_epi16(v, _mm_srli_epi16(v, 7));
    }
    static __m128i rounded(__m128i v) {
        return _mm_srli_epi16(_mm_add_epi16(v, _mm_set1_epi16(128)), 8);
    }
    static __m128i mul(__m128i b, __m128i c) {
        return rounded(_mm_mullo_epi16(b, weight(c)));
    }
    static __m128i mix(__m128i a, __m128i b, __m128i c) {
        // a*256 + (b-a)*weight always lands in [0, 65280]. The
        // intermediate signed product may wrap, the final sum cannot.
        auto delta = _mm_mullo_epi16(_mm_sub_epi16(b, a), weight(c));
        return rounded(_mm_add_epi16(_mm_slli_epi16(a, 8), delta));
    }
    static __m128i add(__m128i a, __m128i b) { return _mm_add_epi16(a, b); }
    static __m128i clip(__m128i a) {
        return _mm_min_epi16(_mm_max_epi16(a, _mm_setzero_si128()), _mm_set1_epi16(255));
    }
    static __m128i with_alpha(__m128i rgb, __m128i alpha) {
        const auto mask = _mm_set_epi16(-1,0,0,0,-1,0,0,0);
        return _mm_or_si128(_mm_andnot_si128(mask, rgb), _mm_and_si128(mask, alpha));
    }
    static __m128i subtract_modulation(__m128i a, __m128i b, __m128i c) {
        auto p = _mm_add_epi16(_mm_mullo_epi16(b, weight(c)), _mm_set1_epi16(127));
        return _mm_sub_epi16(a, _mm_srli_epi16(p, 8));
    }
#if defined(__AVX2__)
    static __m256i weight(__m256i v) {
        return _mm256_add_epi16(v, _mm256_srli_epi16(v, 7));
    }
    static __m256i rounded(__m256i v) {
        return _mm256_srli_epi16(_mm256_add_epi16(v, _mm256_set1_epi16(128)), 8);
    }
    static __m256i mul(__m256i b, __m256i c) {
        return rounded(_mm256_mullo_epi16(b, weight(c)));
    }
    static __m256i mix(__m256i a, __m256i b, __m256i c) {
        auto delta = _mm256_mullo_epi16(_mm256_sub_epi16(b, a), weight(c));
        return rounded(_mm256_add_epi16(_mm256_slli_epi16(a, 8), delta));
    }
    static __m256i add(__m256i a, __m256i b) { return _mm256_add_epi16(a, b); }
    static __m256i clip(__m256i a) {
        return _mm256_min_epi16(_mm256_max_epi16(a, _mm256_setzero_si256()), _mm256_set1_epi16(255));
    }
    static __m256i with_alpha(__m256i rgb, __m256i alpha) {
        return _mm256_blend_epi16(rgb, alpha, 0x88);
    }
    static __m256i subtract_modulation(__m256i a, __m256i b, __m256i c) {
        auto p = _mm256_add_epi16(_mm256_mullo_epi16(b, weight(c)), _mm256_set1_epi16(127));
        return _mm256_sub_epi16(a, _mm256_srli_epi16(p, 8));
    }
#endif
    // Share the exact stage boundaries and signed arithmetic between the
    // one-pixel and wide paths for the character and player selection panels.
    template<Program P=Program::General, class V> V menu(V raster, V t0, V t1, V t2) const {
        auto repeat = [](__m128i p) -> V {
#if defined(__AVX2__)
            if constexpr (sizeof(V)==32) return _mm256_broadcastq_epi64(p);
            else
#endif
                return p;
        };
        auto a = repeat(material0), b = repeat(material1);
        switch (P==Program::General ? program : P) {
        case Program::Palette:
            return with_alpha(mix(a, b, t0), mul(t0, raster));
        case Program::Icon:
            return mix(a,b,t0);
        case Program::GroundAdd:
            return add(mix(a,b,t0),repeat(flash_bias));
        case Program::Glow:
            return with_alpha(add(a,t0),mul(a,t0));
        case Program::GlowLayers:
            return with_alpha(add(t1,mul(a,clip(weight(t0)))),a);
        case Program::IconLayers:
            return add(mul(a,t0),mul(t1,b));
        case Program::LitIcon:
            return with_alpha(add(mul(t0,raster),a),mul(t0,b));
        case Program::PaletteAdd: {
            auto layer = mul(t1, repeat(lanes(overlay_hi)));
            return with_alpha(add(mix(a, b, t0), layer), mul(t0, raster));
        }
        case Program::TextureTint:
            return with_alpha(mul(a, t0), mul(t0, a));
        case Program::TextureAlpha:
            return mul(t0,a);
        case Program::PaletteAlpha:
            return with_alpha(mix(a,b,t0),mul(t0,b));
        case Program::PaletteModulate:
            return mul(mix(a,b,t0),raster);
        case Program::RaceFlash: {
            // The START flash multiplies RGB by the vertex colour and
            // alpha by A2. Its optional C2 offset is signed.
            auto weight = mix(a,b,t0);
            auto factors = with_alpha(raster,repeat(lanes(overlay_hi)));
            return add(mul(factors,weight),repeat(flash_bias));
        }
        case Program::PaletteMask: {
            auto mask = mul(a, t0);
            return with_alpha(mul(b, t0), mul(t1, mask));
        }
        case Program::InverseTint: {
            auto base = mix(a, b, t0);
            return with_alpha(mix(base, t1, repeat(lanes(overlay_lo))), raster);
        }
        case Program::RasterMix:
            return with_alpha(add(mix(a, t0, raster), b), mul(t0, a));
        case Program::LayeredRasterAlpha:
            return with_alpha(add(clip(add(mul(t0, raster), a)), mul(b, t1)), raster);
        case Program::LayeredBias:
            return add(clip(add(mul(t0, raster), a)), mul(b, t1));
        case Program::LayeredBiasReverse:
            return add(clip(add(mul(t0, raster), a)), mul(t1, b));
        case Program::BiasTextureAlpha:
            return with_alpha(add(mul(t0, raster), a), t0);
        case Program::BiasRasterAlpha:
            return with_alpha(add(mul(t0, raster), a), raster);
        case Program::Highlight: {
            auto first = clip(add(mix(a, repeat(lanes(0xffffffff)), t0), b));
            auto second = clip(add(first, mix(repeat(lanes(overlay_lo)), V{}, t1)));
            auto last = subtract_modulation(second, repeat(lanes(overlay_hi)), t2);
            return with_alpha(last, mul(t0, raster));
        }
        default: return V{};
        }
    }

    void specialize() {
        const auto &s = stages[0];
        if (count == 3 && tex_mask == 7 &&
            s.color == 0x1382cf && s.alpha == 0x53ff74 &&
            stages[1].color == 0x1348cf &&
            (stages[1].alpha == 0x13fd74 || stages[1].alpha == 0x00ffa4) &&
            stages[2].color == 0x00fff8 && stages[2].alpha == 0x00e0f0 &&
            stages[2].tex_swap == 0xe4) {
            // GR16 compares gate alpha. The final texture supplies all RGB.
            // A0 belongs to the first compare. The second either compares
            // the other bound or passes A1 through unchanged.
            low = pack(initial[1]) & 0xffff;
            high = pack(initial[2]) & 0xffff;
            alpha = modulate(pack(initial[2]), s.konst) & 0xff000000;
            // Both compare stages use swap table 1. Only the selected R
            // and G bytes enter the unsigned GR16 compare.
            unsigned r = s.tex_swap & 3, g = (s.tex_swap >> 2) & 3;
            depth_r_shift = r * 8;
            depth_g_shift = g * 8;
            program = stages[1].alpha == 0x13fd74 ? Program::DepthBand : Program::DepthAbove;
            return;
        }
        if (count == 1 && tex_mask == 1 && s.tex_swap == 0xe4 &&
            s.color == 0x08fff4 && s.alpha == 0x289f90) {
            shadow_rgb = 0;
            for (int i=0; i<3; ++i)
                shadow_rgb |= uint32_t(std::clamp(initial[2][i], 0, 255)) << (i*8);
            program = Program::Shadow;
            return;
        }
        if (s.textured && s.tex_swap == 0xe4 && s.ras_swap == 0xe4) {
            // Character and kart icons. The single-texture variant reads
            // A0 as a signed register, then clamps it for the final alpha.
            if (count==1 && s.color==0x08428f && s.alpha==0x08ff90) {
                uint32_t alpha=uint32_t(std::clamp(initial[1][3],0,255))<<24;
                material0=lanes((pack(initial[2])&0xffffff)|alpha);
                material1=lanes((pack(initial[1])&0xffffff)|alpha);
                program=Program::Icon;
                return;
            }
            if (count==1 && s.color==0x08f8a2 && s.alpha==0x08f0f0 && s.channel==0) {
                material0=_mm_set_epi16(0,0,0,0,0,initial[1][2],initial[1][1],initial[1][0]);
                material1=lanes(pack(initial[1]));
                program=Program::LitIcon;
                return;
            }
            // Split-screen course surfaces use RAS*TEX and zero alpha.
            // TEX supplies the rounded weight, so the order matters.
            if (count==1 && s.channel==0 && s.color==0x08fa8f && s.alpha==0x00fff0) {
                program=Program::CourseModulate;
                return;
            }
            if (count==1 && s.alpha==0x089ff0 && (s.color==0x0a8ffe || s.color==0x088fff)) {
                // Add KONST - 128 to RGB, leaving sampled alpha untouched.
                material0=s.color==0x088fff ? _mm_setzero_si128() :
                    _mm_sub_epi16(lanes(s.konst & 0xffffff), lanes(0x808080));
                program=Program::TextureBias;
                return;
            }
            // Results text and icons first copy TEX into PREV. The second
            // stage then computes TEX * RAS, including the vertex alpha.
            if (count==2 && s.color==0x088fff && s.alpha==0x089ff0 &&
                stages[1].color==0x08f0af && stages[1].alpha==0x08e2f0 &&
                stages[1].channel==0 && stages[1].ras_swap==0xe4) {
                program=Program::Modulate;
                return;
            }
            // Lens flare copies texture RGB and blends A0 to A1 by texture
            // alpha. TEV's rounded mix from 0 to 255 reproduces each byte.
            if (count==1 && s.color==0x08889f && s.alpha==0x082a70) {
                material0=lanes(pack(initial[1]) & 0xff000000u);
                material1=lanes(pack(initial[2]) | 0x00ffffffu);
                program=Program::Tint;
                return;
            }
            if (count==1 && s.color==0x08f28f && s.alpha==0x08f0f0) {
                material0=lanes(pack(initial[1]));
                material1=_mm_setzero_si128();
                program=Program::TextureTint;
                return;
            }
            // Race effects take alpha from the texture scaled by A0.
            if (count==1 && s.alpha==0x08f0f0 && (s.color==0x08f8cf || s.color==0x08428f)) {
                if (s.color==0x08f8cf) {
                    material0=lanes(pack(initial[1]) | 0xffffffu);
                    program=Program::TextureAlpha;
                } else {
                    material0=lanes(pack(initial[2]));
                    material1=lanes(pack(initial[1]));
                    program=Program::PaletteAlpha;
                }
                return;
            }
            auto bias = [&](int a = 0) {
                return _mm_set_epi16(0, 0, 0, 0, a, initial[1][2], initial[1][1], initial[1][0]);
            };
            // Course textures add signed C0, then either copy alpha or
            // write zero. Biasing by -255 uses the final clamp for zero.
            if (count==1 && s.color==0x08f8c2 && (s.alpha==0x08fff0 || s.alpha==0x08ffc0)) {
                material0=bias(s.alpha==0x08fff0 ? -255 : 0);
                program=Program::TextureBias;
                return;
            }
            if (count==1 && s.color==0x086482 && s.alpha==0x08fff0) {
                material0=lanes(pack(initial[3])&0xffffff);
                material1=lanes(pack(initial[2])&0xffffff);
                flash_bias=bias();
                program=Program::GroundAdd;
                return;
            }
            if (count==1 && s.color==0x08fec8 && s.alpha==0x08fa70) {
                material0=lanes(s.konst);
                program=Program::Glow;
                return;
            }
            // Stage zero doubles HALF*TEX and saturates the rounded
            // result. The next stage uses that result as a fresh weight.
            if (count==2 && s.color==0x18fd8f && s.alpha==0x08ffe0 &&
                stages[1].textured && stages[1].tex_swap==0xe4 &&
                stages[1].color==0x08fe08 && stages[1].alpha==0x08ffe0) {
                material0=lanes(stages[1].konst);
                program=Program::GlowLayers;
                return;
            }
            // Lit course materials add C0 to TEX*RAS. Subtracting 255
            // before saturation gives an exact zero for GX_CA_ZERO.
            if (s.color == 0x08f8a2 && s.channel == 0 && count == 1) {
                if (s.alpha == 0x08fff0 || s.alpha == 0x08f2f0) program = Program::ModulateBias;
                else if (s.alpha == 0x08ffc0) program = Program::BiasTextureAlpha;
                else if (s.alpha == 0x08bff0) program = Program::BiasRasterAlpha;
                else return;
                material0 = bias(s.alpha == 0x08fff0 ? -255 : 0);
                material1 = _mm_setzero_si128();
                return;
            }
            if (count == 1 && s.channel == 0 && s.color == 0x0828a2 && s.alpha == 0x08f0f0) {
                material0 = lanes(pack(initial[1]));
                material1 = bias();
                program = Program::RasterMix;
                return;
            }
            if (count >= 2 && stages[1].textured && stages[1].tex_swap == 0xe4) {
                const auto &b = stages[1];
                if (count==2 && s.color==0x08f48f && (s.alpha==0x08ea70 || s.alpha==0x08ffc0) &&
                    b.color==0x08f820 && b.alpha==0x00ff80) {
                    uint32_t base=pack(initial[2]);
                    if (s.alpha==0x08ffc0) base|=0xff000000;
                    material0=lanes(base);
                    material1=lanes(pack(initial[1])&0xffffff);
                    program=Program::IconLayers;
                    return;
                }
                if (count==2 && s.channel==0 && s.color==0x08248f && s.alpha==0x08f2f0 &&
                    b.color==0x08f8e0 && b.alpha==0x00ff80) {
                    material0=lanes(pack(initial[1]));
                    material1=lanes(pack(initial[2]));
                    overlay_hi=b.konst;
                    program=Program::PaletteAdd;
                    return;
                }
                if (count == 2 && s.color == 0x08fc8f && s.alpha == 0x08ea70 &&
                    b.color == 0x08f20f && b.alpha == 0x00f070) {
                    material0 = lanes(pack(initial[2]));
                    material1 = lanes(pack(initial[1]));
                    program = Program::PaletteMask;
                    return;
                }
                if (count == 2 && s.color == 0x0c428c && s.alpha == 0x08bff0 &&
                    b.color == 0x00083f && b.alpha == 0x00bff0 &&
                    s.channel == 0 && b.channel == 0 && b.ras_swap == 0xe4) {
                    // Invert endpoints instead of subtracting a rounded mix.
                    // Subtract uses +127, so an inverted mix with +128 is exact.
                    material0 = lanes(~pack(initial[2]));
                    material1 = lanes(~pack(initial[1]));
                    overlay_lo = (pack(initial[1]) >> 24) * 0x01010101u;
                    program = Program::InverseTint;
                    return;
                }
                // Close-up race models use the vertex alpha after adding
                // a texture highlight weighted by KONST or register A0.
                if (count == 2 && s.channel == 0 && s.alpha == 0x08f2f0 &&
                    b.channel == 0 && b.ras_swap == 0xe4 && b.alpha == 0x00bff0 &&
                    ((s.color == 0x08f8af && b.color == 0x08fe80) ||
                     (s.color == 0x08f8a2 && b.color == 0x08f380))) {
                    material0 = s.color == 0x08f8af ? _mm_setzero_si128() : bias();
                    material1 = lanes(b.color == 0x08fe80 ? b.konst :
                                      (pack(initial[1]) >> 24) * 0x010101u);
                    program = Program::LayeredRasterAlpha;
                    return;
                }
                if (count == 2 && s.color == 0x08f8a2 && s.alpha == 0x08f2f0 &&
                    s.channel == 0 && b.color == 0x08f480 && b.alpha == 0x00ff80) {
                    material0 = bias();
                    material1 = lanes(pack(initial[2]) & 0xffffff);
                    program = Program::LayeredBias;
                    return;
                }
                if (count == 2 && s.color == 0x08f8a2 && s.alpha == 0x08fff0 &&
                    s.channel == 0 && ((b.color == 0x08f380 && b.alpha == 0x00fff0) ||
                                      (b.color == 0x08f830 && b.alpha == 0x08fff0))) {
                    // The highlight uses A0 as a uniform weight. The
                    // rounding of GX's multiplier depends on input order.
                    material0 = bias(-255);
                    material1 = lanes((pack(initial[1]) >> 24) * 0x010101u);
                    program = b.color == 0x08f380 ? Program::LayeredBias : Program::LayeredBiasReverse;
                    return;
                }
                if (count == 3 && s.color == 0x083c82 && s.alpha == 0x08f2f0 &&
                    s.channel == 0 && b.color == 0x086f80 && b.alpha == 0x081ff0 &&
                    stages[2].color == 0x0cfe80 && stages[2].alpha == 0x00ff80 &&
                    stages[2].textured && stages[2].tex_swap == 0xe4) {
                    material0 = lanes((pack(initial[1]) >> 24) * 0x01010101u);
                    material1 = bias();
                    overlay_lo = pack(initial[3]);
                    overlay_hi = stages[2].konst;
                    program = Program::Highlight;
                    return;
                }
            }
        }
        // J2D panels use the sampled texel as four independent weights
        // between two material colours. Some add a second animated layer.
        if (s.color == 0x08248f && s.textured && s.tex_swap == 0xe4) {
            if (count == 2 && s.ras_swap == 0xe4 && stages[1].channel == 0 &&
                stages[1].ras_swap == 0xe4) {
                const auto &b = stages[1];
                if (s.alpha == 0x08fa70 && b.alpha == 0x08ec70 &&
                    (b.color == 0x08fa06 || b.color == 0x08fa0f)) {
                    material0 = lanes(pack(initial[1]) & 0xffffff);
                    material1 = lanes((pack(initial[2]) & 0xffffff) | (s.konst & 0xff000000));
                    overlay_hi = pack(initial[3]) & 0xff000000;
                    if (b.color == 0x08fa06)
                        flash_bias = _mm_set_epi16(0,0,0,0,0,initial[3][2],initial[3][1],initial[3][0]);
                    program = Program::RaceFlash;
                    return;
                }
                if (s.alpha == 0x082a70 && b.color == 0x08f0af && b.alpha == 0x08e2f0) {
                    material0 = lanes(pack(initial[1]));
                    material1 = lanes(pack(initial[2]));
                    program = Program::PaletteModulate;
                    return;
                }
            }
            if (count == 1 && s.alpha == 0x082a70) {
                program = Program::Tint;
            } else if (count == 1 && s.alpha == 0x08f2f0 &&
                       s.channel == 0 && s.ras_swap == 0xe4) {
                program = Program::Palette;
            } else if (count == 1 && s.alpha == 0x08ffd0 &&
                       s.channel == 0 && s.ras_swap == 0xe4) {
                program = Program::TintRasterAlpha;
            } else if (tinted && stages[1].channel == 0 && stages[1].ras_swap == 0xe4 &&
                       (s.alpha == 0x082a70 || s.alpha == 0x08ffa0)) {
                program = Program::TintModulate;
                material0 = lanes(tint_lo);
                material1 = lanes(tint_hi);
                return;
            } else if (count == 2 && s.alpha == 0x08ffc0 && stages[1].textured &&
                       stages[1].tex_swap == 0xe4 && stages[1].color == 0x08e680 &&
                       stages[1].alpha == 0x08ff80) {
                program = Program::TintOverlay;
                overlay_lo = stages[1].konst;
                overlay_hi = pack(initial[3]);
            } else {
                return;
            }
            material0 = lanes(pack(initial[1]));
            material1 = lanes(pack(initial[2]));
            return;
        }
        if (ras_mask != 1 || s.ras_swap != 0xe4) return;
        if (count == 1 && s.color == 0x08fffa && s.alpha == 0x08ffd0) {
            program = Program::Raster;
            return;
        }
        if (!s.textured || s.tex_swap != 0xe4) return;
        if (count == 1) {
            if (s.color == 0x08f8af && s.alpha == 0x08f2f0) {
                program = Program::Modulate;
            } else if (s.color == 0x08f8af && s.alpha == 0x08bff0) {
                program = Program::ModulateRasterAlpha;
            } else if (s.color == 0x38fa88 && s.alpha == 0x08fff0) {
                program = Program::Sky;
            } else if (s.color == 0x08ca8f && s.alpha == 0x08f670) {
                program = Program::Fade;
            }
        } else if (count == 2 && stages[1].textured && stages[1].tex_swap == 0xe4) {
            const auto &b = stages[1];
            if (s.color == 0x082a8f && s.alpha == 0x00fff0 &&
                b.color == 0x08f80f && b.alpha == 0x00fff0) {
                material0 = lanes(pack(initial[1]));
                program = Program::Road;
            } else if (s.color == 0x08f48f && s.alpha == 0x08ffc0 &&
                       b.color == 0x08f280 && b.alpha == 0x08f470 && b.ras_swap == 0xe4) {
                material0 = lanes(pack(initial[2]));
                material1 = lanes(pack(initial[1]));
                program = Program::Background;
            }
        }
    }
#endif

public:
    explicit Tev(const gx::PixelState &st) {
        const auto *bp = st.bp;
        auto sx = [](unsigned v) { return int((v & 2047) ^ 1024) - 1024; };
        Color k[4];
        for (int i = 0; i < 4; ++i) {
            const auto *r = st.tev_reg[i], *v = st.tev_konst[i];
            initial[i] = {sx(r[0]), sx(r[1] >> 12), sx(r[1]), sx(r[0] >> 12)};
            k[i] = {int(v[0] & 255), int(v[1] >> 12 & 255), int(v[1] & 255), int(v[0] >> 12 & 255)};
        }
        auto table = [bp](unsigned id) {
            return uint8_t((bp[0xf6 + 2*id] & 15) | ((bp[0xf7 + 2*id] & 15) << 4));
        };
        count = ((bp[0] >> 10) & 15) + 1;
        test = bp[0xf3] & 0xffffff;
        simple = true;
        for (unsigned i = 0; i < count; ++i) {
            Stage &s = stages[i];
            unsigned order = bp[0x28 + i/2] >> (12 * (i & 1));
            s.color = bp[0xc0 + 2*i] & 0xffffff;
            s.alpha = bp[0xc1 + 2*i] & 0xffffff;
            s.channel = (order >> 7) & 7;
            s.textured = order & 64;
            s.ras_swap = table(s.alpha & 3);
            s.tex_swap = table((s.alpha >> 2) & 3);
            unsigned ks = bp[0xf6 + i/2] >> (10 * (i & 1));
            unsigned kc = (ks >> 4) & 31, ka = (ks >> 9) & 31;
            s.konst = pack({konst(k,kc,0), konst(k,kc,1), konst(k,kc,2), konst(k,ka,3)});
            simple = simple && shortcut(s);
            bool uses_tex = false, uses_ras = false;
            for (int j = 0; j < 4; ++j) {
                unsigned c = (s.color >> (4*j + 1)) & 7, a = (s.alpha >> (3*j + 4)) & 7;
                uses_tex |= c == 4 || a == 4;
                uses_ras |= c == 5 || a == 5;
            }
            s.textured &= uses_tex;
            if (!uses_ras) s.channel = 7;
            if (s.textured) tex_mask |= 1u << i;
            if (s.channel < 2) ras_mask |= 1u << s.channel;
        }
        const auto &s = stages[0];
        tinted = count == 2 && s.textured && s.color == 0x08248f &&
                 ((s.alpha & 0xfffff0) == 0x082a70 || (s.alpha & 0xfffff0) == 0x08ffa0) &&
                 stages[1].color == 0x08fa0f && (stages[1].alpha & 0xfffff0) == 0x08f470 &&
                 stages[1].channel < 2;
        if (tinted) {
            tint_lo = pack(initial[1]);
            tint_hi = pack(initial[2]);
            if ((s.alpha & 0xfffff0) == 0x08ffa0) {
                uint32_t a = uint32_t(std::clamp(initial[2][3], 0, 255)) << 24;
                tint_lo = (tint_lo & 0xffffff) | a;
                tint_hi = (tint_hi & 0xffffff) | a;
            }
        }
        fixed = false;
#if defined(__SSE2__)
        specialize();
#endif
        if (!tex_mask && !ras_mask) {
            uint32_t white[16]{};
            visible = shade(0, 0, white, fill);
            fixed = true;
        }
    }
    unsigned rasters() const { return ras_mask; }
    unsigned textures() const { return tex_mask; }
#if defined(__AVX2__)
    // Eight native RGBA8 pixels per vector. Widening the low and high
    // halves separately lets packus restore pixel order without a shuffle.
    bool has_wide() const {
        return program >= Program::Raster && program <= Program::Shadow;
    }
    bool passes_alpha(uint32_t pixel) const { return passes(pixel >> 24); }
    // Known passes can select the same operations at compile time.
    // General uses the program decoded from the current pixel state.
    template<Program P=Program::General>
    __m256i shade_wide(__m256i raster0, __m256i tex0, __m256i tex1,
                       __m256i tex2 = _mm256_setzero_si256()) const {
        const auto zero = _mm256_setzero_si256();
        const auto rgb = _mm256_set1_epi32(0xffffff);
        auto lo = [zero](__m256i p) { return _mm256_unpacklo_epi8(p, zero); };
        auto hi = [zero](__m256i p) { return _mm256_unpackhi_epi8(p, zero); };
        switch (P==Program::General ? program : P) {
        case Program::Raster:
            return raster0;
        case Program::CourseModulate: {
            auto p = _mm256_packus_epi16(mul(lo(raster0), lo(tex0)), mul(hi(raster0), hi(tex0)));
            return _mm256_and_si256(p, rgb);
        }
        case Program::TextureBias: {
            auto bias = _mm256_broadcastq_epi64(material0);
            return _mm256_packus_epi16(add(lo(tex0), bias), add(hi(tex0), bias));
        }
        case Program::Icon:
        case Program::GroundAdd:
        case Program::Glow:
        case Program::GlowLayers:
        case Program::IconLayers:
        case Program::LitIcon:
        case Program::TextureTint:
        case Program::PaletteAdd:
        case Program::RaceFlash:
        case Program::PaletteModulate:
        case Program::TextureAlpha:
        case Program::PaletteAlpha:
        case Program::Palette:
        case Program::PaletteMask:
        case Program::InverseTint:
        case Program::RasterMix:
        case Program::LayeredRasterAlpha:
        case Program::LayeredBias:
        case Program::LayeredBiasReverse:
        case Program::BiasTextureAlpha:
        case Program::BiasRasterAlpha:
        case Program::Highlight: {
            auto a = menu<P>(lo(raster0), lo(tex0), lo(tex1), lo(tex2));
            auto b = menu<P>(hi(raster0), hi(tex0), hi(tex1), hi(tex2));
            return _mm256_packus_epi16(a, b);
        }
        case Program::ModulateRasterAlpha:
            tex0 = _mm256_or_si256(tex0, _mm256_set1_epi32(-16777216));
            [[fallthrough]];
        case Program::Modulate:
            return _mm256_packus_epi16(mul(lo(tex0), lo(raster0)), mul(hi(tex0), hi(raster0)));
        case Program::ModulateBias: {
            auto bias = _mm256_broadcastq_epi64(material0);
            auto a = _mm256_add_epi16(bias, mul(lo(tex0), lo(raster0)));
            auto b = _mm256_add_epi16(bias, mul(hi(tex0), hi(raster0)));
            return _mm256_packus_epi16(a, b);
        }
        case Program::Road: {
            auto base = _mm256_broadcastq_epi64(material0);
            auto a = mul(lo(tex1), mix(base, lo(raster0), lo(tex0)));
            auto b = mul(hi(tex1), mix(base, hi(raster0), hi(tex0)));
            return _mm256_and_si256(_mm256_packus_epi16(a, b), rgb);
        }
        case Program::Sky: {
            auto sky = [](__m256i t, __m256i v) {
                auto lit = _mm256_srli_epi16(_mm256_mullo_epi16(v, weight(t)), 8);
                return _mm256_srli_epi16(_mm256_add_epi16(t, lit), 1);
            };
            auto a = sky(lo(tex0), lo(raster0));
            auto b = sky(hi(tex0), hi(raster0));
            return _mm256_and_si256(_mm256_packus_epi16(a, b), rgb);
        }
        case Program::Background: {
            // Alpha comes from RAS * TEX0, independent of both materials.
            auto base = _mm256_broadcastq_epi64(material0);
            auto add = _mm256_blend_epi16(_mm256_broadcastq_epi64(material1), zero, 0x88);
            auto bg = [base, add](__m256i t, __m256i u, __m256i v) {
                return _mm256_add_epi16(mul(_mm256_blend_epi16(base, v, 0x88), t), mul(add, u));
            };
            auto a = bg(lo(tex0), lo(tex1), lo(raster0));
            auto b = bg(hi(tex0), hi(tex1), hi(raster0));
            return _mm256_packus_epi16(a, b);
        }
        case Program::Fade: {
            auto white = lo(rgb);
            auto a = mix(white, lo(raster0), lo(tex0));
            auto b = mix(white, hi(raster0), hi(tex0));
            return _mm256_packus_epi16(a, b);
        }
        case Program::Tint:
        case Program::TintRasterAlpha:
        case Program::TintModulate:
        case Program::TintOverlay: {
            auto base = _mm256_broadcastq_epi64(material0);
            auto end = _mm256_broadcastq_epi64(material1);
            auto a = mix(base, end, lo(tex0));
            auto b = mix(base, end, hi(tex0));
            if (program == Program::TintModulate) {
                a = mul(lo(raster0), a);
                b = mul(hi(raster0), b);
            } else if (program == Program::TintOverlay) {
                auto x = _mm256_broadcastq_epi64(lanes(overlay_lo));
                auto y = _mm256_broadcastq_epi64(lanes(overlay_hi));
                a = _mm256_add_epi16(a, mix(x, y, lo(tex1)));
                b = _mm256_add_epi16(b, mix(x, y, hi(tex1)));
            }
            auto pixel = _mm256_packus_epi16(a, b);
            if (program == Program::TintRasterAlpha || program == Program::TintOverlay) {
                auto src = program == Program::TintOverlay ? tex0 : raster0;
                return _mm256_or_si256(_mm256_and_si256(pixel, rgb), _mm256_andnot_si256(rgb, src));
            }
            return pixel;
        }
        case Program::Shadow: {
            auto v = _mm256_add_epi32(_mm256_srli_epi32(tex0, 24), _mm256_set1_epi32(initial[1][3]));
            v = _mm256_max_epi32(zero, _mm256_slli_epi32(v, 2));
            v = _mm256_min_epi32(v, _mm256_set1_epi32(255));
            return _mm256_or_si256(_mm256_set1_epi32(shadow_rgb), _mm256_slli_epi32(v, 24));
        }
        default:
            return zero; // Call only when has_wide() is true.
        }
    }
#endif
    bool constant(uint32_t &out) const {
        if (!fixed || !visible) return false;
        out = fill;
        return true;
    }
    bool shade(uint32_t col0, uint32_t col1, const uint32_t tex[16], uint32_t &result) const {
#if defined(__SSE2__)
        switch (program) {
        case Program::Raster:
            result = col0;
            break;
        case Program::CourseModulate:
            result = rgba8(mul(lanes(col0), lanes(tex[0]))) & 0xffffff;
            break;
        case Program::TextureBias:
            result = rgba8(add(lanes(tex[0]), material0));
            break;
        case Program::Icon:
        case Program::GroundAdd:
        case Program::Glow:
        case Program::GlowLayers:
        case Program::IconLayers:
        case Program::LitIcon:
        case Program::TextureTint:
        case Program::PaletteAdd:
        case Program::RaceFlash:
        case Program::PaletteModulate:
        case Program::TextureAlpha:
        case Program::PaletteAlpha:
        case Program::Palette:
        case Program::PaletteMask:
        case Program::InverseTint:
        case Program::RasterMix:
        case Program::LayeredRasterAlpha:
        case Program::LayeredBias:
        case Program::LayeredBiasReverse:
        case Program::BiasTextureAlpha:
        case Program::BiasRasterAlpha:
        case Program::Highlight:
            result = rgba8(menu(lanes(col0), lanes(tex[0]), lanes(tex[1]), lanes(tex[2])));
            break;
        case Program::Modulate:
            result = rgba8(mul(lanes(tex[0]), lanes(col0)));
            break;
        case Program::ModulateRasterAlpha:
            result = rgba8(mul(lanes(tex[0] | 0xff000000), lanes(col0)));
            break;
        case Program::ModulateBias:
            result = rgba8(_mm_add_epi16(material0, mul(lanes(tex[0]), lanes(col0))));
            break;
        case Program::Road: {
            auto lit = mix(material0, lanes(col0), lanes(tex[0]));
            result = rgba8(mul(lanes(tex[1]), lit)) & 0xffffff;
            break;
        }
        case Program::Sky: {
            // Divide-by-two TEV stages truncate the product before averaging.
            auto t = lanes(tex[0]);
            auto v = _mm_srli_epi16(_mm_mullo_epi16(lanes(col0), weight(t)), 8);
            result = rgba8(_mm_srli_epi16(_mm_add_epi16(t, v), 1)) & 0xffffff;
            break;
        }
        case Program::Background: {
            auto a = mul(material0, lanes(tex[0]));
            auto b = mul(material1, lanes(tex[1]));
            unsigned c = tex[0] >> 24;
            unsigned opacity = ((col0 >> 24) * (c + (c >> 7)) + 128) >> 8;
            result = (rgba8(_mm_add_epi16(a,b)) & 0xffffff) | (opacity << 24);
            break;
        }
        case Program::Fade:
            result = rgba8(mix(lanes(0x00ffffff), lanes(col0), lanes(tex[0])));
            break;
        case Program::Tint:
        case Program::TintRasterAlpha:
        case Program::TintModulate:
        case Program::TintOverlay: {
            auto pixel = mix(material0, material1, lanes(tex[0]));
            if (program == Program::TintModulate) {
                pixel = mul(lanes(col0), pixel);
            } else if (program == Program::TintOverlay) {
                auto layer = mix(lanes(overlay_lo), lanes(overlay_hi), lanes(tex[1]));
                pixel = _mm_add_epi16(pixel, layer);
            }
            result = rgba8(pixel);
            if (program == Program::TintRasterAlpha || program == Program::TintOverlay) {
                auto src = program == Program::TintOverlay ? tex[0] : col0;
                result = (result & 0xffffff) | (src & 0xff000000);
            }
            break;
        }
        case Program::Shadow: {
            int value = (int(tex[0] >> 24) + initial[1][3]) * 4;
            result = shadow_rgb | (uint32_t(std::clamp(value, 0, 255)) << 24);
            break;
        }
        case Program::DepthBand:
        case Program::DepthAbove: {
            bool inside = depth_value(tex[0]) > low &&
                (program == Program::DepthAbove || depth_value(tex[1]) < high);
            result = (tex[2] & 0xffffff) | (inside ? alpha : 0);
            break;
        }
        default:
            return interpret(col0, col1, tex, result);
        }
        return passes(result >> 24);
#else
        return interpret(col0, col1, tex, result);
#endif
    }

private:
    bool interpret(uint32_t col0, uint32_t col1, const uint32_t tex[16], uint32_t &result) const {
        if (fixed) {
            result = fill;
            return visible;
        }
        if (tinted) {
            const Stage &s = stages[1];
            uint32_t v = swap(s.channel ? col1 : col0, s.ras_swap);
            result = modulate(v, tint(swap(tex[0], stages[0].tex_swap)));
            return passes(result >> 24);
        }
        Color r[8];
        uint32_t prev = pack(initial[0]);
        if (!simple) {
            std::copy_n(initial, 4, r);
            r[7] = {};
        }
        for (unsigned i = 0; i < count; ++i) {
            const Stage &s = stages[i];
            uint32_t t = s.textured ? swap(tex[i], s.tex_swap) : 0xffffffffu;
            // Indirect bump-alpha channels need a separate indirect sample.
            uint32_t v = s.channel < 2 ? swap(s.channel ? col1 : col0, s.ras_swap) : 0;
            if (simple) {
                uint32_t src[] = {prev, t, v, s.konst};
                prev = s.y < 0 ? src[s.x] : modulate(src[s.x], src[s.y]);
            } else {
                r[4] = unpack(t);
                r[5] = unpack(v);
                r[6] = unpack(s.konst);
                execute(s, r);
            }
        }
        result = simple ? prev : pack(r[0]);
        return passes(result >> 24);
    }
};
