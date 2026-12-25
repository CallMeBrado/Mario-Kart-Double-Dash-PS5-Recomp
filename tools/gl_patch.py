#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Adapt the pinned GX renderer in the build directory without editing upstream."""
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]
DD = ROOT / ".local/dd"


def write_changed(path, text):
    path.parent.mkdir(parents=True, exist_ok=True)
    data = text.encode()
    if not path.exists() or path.read_bytes() != data:
        path.write_bytes(data)


def generate(source, header):
    upstream = DD / "gcn-recomp/runtime/gx/render_gl.cpp"
    code = upstream.read_text(encoding="utf-8")

    def patch(old, new, count=1):
        nonlocal code
        if code.count(old) != count:
            raise SystemExit(f"Unexpected GX source at {old!r}, check the pinned revision")
        code = code.replace(old, new)

    patch('#include "../runtime.h"', '#include "runtime.h"\n#include "gl_gx.h"')
    # The platform provides the presentation counter and does not link the PNG dumper.
    patch('uint32_t present_count() { return g_present_count; }', '')
    patch('bool write_png(const char* path, const uint8_t* rgba, int w, int h);',
          'static bool write_png(const char*, const uint8_t*, int, int) { return false; }')
    # A driver failure while warming the programs should allow the host to fall back.
    patch('fatal("', 'gl_render::error("', 6)
    # GLAD targets desktop GL 3.3. Warm GLSL from the embedded keys even when
    # program binaries are unavailable. Remember new variants for the next boot.
    patch('if (g_shipped_keys && g_binaries_supported)', 'if (g_shipped_keys)')
    patch('if (g_shader_cache_path.empty()) return;\n    L.t0',
          'if (g_shader_cache_path.empty() && !g_shipped_keys) return;\n    L.t0')

    # The engine draws a 608x448 area. Allocate its actual 16:9 or 4:3
    # resolution directly, keeping integer scale only for auxiliary copies.
    patch('EFB_W = 640, EFB_H = 528', 'EFB_W = 608, EFB_H = 448')
    patch('EFB_W * g_scale', 'gl_render::w', 9)
    patch('EFB_H * g_scale', 'gl_render::h', 9)
    # In the flat pass, projection and the depth-freeze plane must see
    # the same view. Its horizontal scale and offset vary for HUD draws
    # even when two consecutive quads share a GX state.
    patch('2.0f * (vp[3] - xoff) / EFB_W - 1.0f, 2.0f * vp[0] / EFB_W',
          'gl_render::horizontal_center(vp[3] - xoff), gl_render::horizontal_scale(vp[0])', 2)
    patch('2.0f * (vp[4] - yoff) / EFB_H - 1.0f, 2.0f * vp[1] / EFB_H',
          'gl_render::vertical_center(vp[4] - yoff), gl_render::vertical_scale(vp[1])', 2)
    patch('if (!zfreeze) zfreeze_plane(b, c, g_zplane);', '''const auto &s = b.states[c.state];
            const GlTex *image = nullptr;
            if (s.proj[6] && (s.bp[0x28] & 64)) {
                const auto found = g_textures.find(s.tex_id[s.bp[0x28] & 7]);
                if (found != g_textures.end()) image = &found->second;
            }
            if (gl_render::select_view(b, c, image ? image->w : 0, image ? image->h : 0)) {
                cur_state = UINT32_MAX;
                gl_state_invalidate();
                uniforms_invalidate();
            }
            if (!zfreeze) zfreeze_plane(b, c, g_zplane);''')
    patch('glScissor(x0 * g_scale, (EFB_H - y1) * g_scale, (x1 - x0) * g_scale, (y1 - y0) * g_scale);',
          'gl_render::scissor();')
    patch('''float rect[4] = {(float)c.src_x / EFB_W, (float)c.src_y / EFB_H,
                         (float)(c.src_x + c.src_w) / EFB_W, (float)(c.src_y + c.src_h) / EFB_H};''',
          'float rect[4];\n        gl_render::copy_rect(c, rect);')
    patch('glScissor(c.src_x * g_scale, (EFB_H - c.src_y - c.src_h) * g_scale, c.src_w * g_scale, c.src_h * g_scale);',
          'gl_render::copy_scissor(c);')
    # PS5 batches triangle lists. A single oversized triangle maps exactly
    # the same source rectangle without the strip's extra submission.
    patch('vec2 p = vec2(gl_VertexID & 1, gl_VertexID >> 1);',
          'vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);')
    patch('glBindVertexArray(g_copy_vao);\n        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);',
          'glBindVertexArray(g_copy_vao);\n        glDrawArrays(GL_TRIANGLES, 0, 3);')
    patch('glUniform4fv(g_blit_u_rect, 1, rect);\n    glBindVertexArray(g_copy_vao);\n    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);',
          'glUniform4fv(g_blit_u_rect, 1, rect);\n    glBindVertexArray(g_copy_vao);\n    glDrawArrays(GL_TRIANGLES, 0, 3);')
    patch('            do_efb_copy(c.copy);\n            if (frametime_on())',
          '''            if (gl_render::unused_probe(c.copy)) break;
            static const bool dump_copies = getenv("GCN_COPYDUMP") != nullptr;
            if (log_copies || dump_copies || !race_copy::draw(b,ci)) do_efb_copy(c.copy);
            if (frametime_on())''')
    patch('void render_init(int internal_scale) {',
          'namespace race_copy { static void init(GLuint); }\nvoid render_init(int internal_scale) {')
    patch('    g_copy_prog = link(cvs, compile(GL_FRAGMENT_SHADER, kCopyFS));',
          '    race_copy::init(cvs);\n    g_copy_prog = link(cvs, compile(GL_FRAGMENT_SHADER, kCopyFS));')
    patch('static void do_efb_copy(const EfbCopyCmd& c) {',
          '#include "gl_copy_pass.h"\nstatic void do_efb_copy(const EfbCopyCmd& c) {')
    patch('old->second.efb &&\n', 'old->second.efb && !old->second.narrow &&\n')
    # Resolve the flat viewport mode before the driver compiles the shader.
    # This renderer never enters VR. The cache hashes the specialized source.
    patch('    const std::string vs_src = gen_vertex_shader();',
          '''    std::string vs_src = gen_vertex_shader();
    const auto vr = vs_src.find("uniform int u_vr;");
    if (vr != std::string::npos)
        vs_src.replace(vr, sizeof("uniform int u_vr;")-1, "const int u_vr=0;");''')
    # gl_PointCoord is undefined for triangles. Even a uniform guard retained
    # point setup in the console driver. Keep point sprites on their original
    # shader and remove that path at compile time for the other primitives.
    # The pinned generator clears the legacy fog key (fog is now a uniform).
    # Use that word only in our cache, without changing the shipped key ABI.
    patch('gen_pixel_shader(', 'primitive_shader(', 6)
    patch('static void shader_cache_open() {', '''static constexpr uint32_t point_variant = 0x504f494e;
static std::string primitive_shader(const ShaderKey &k) {
    auto source = gen_pixel_shader(k);
    if (k.fog != point_variant && k.num_texgens) {
        constexpr char decl[] = "uniform int u_points;";
        const auto pos = source.find(decl);
        if (pos != std::string::npos)
            source.replace(pos, sizeof(decl)-1, "const int u_points=0;");
    }
    return source;
}
#include "gl_prime.h"
static void shader_cache_open() {''')
    patch('            L.total += (int)L.shipped.size();', '''            prime_alpha_effects([&](const ShaderKey &k) {
                if (have.insert(k).second) L.shipped.push_back(k);
            });
            L.total += (int)L.shipped.size();''')
    patch('canonicalize_shader_key(r.k);', '''const bool sprite = r.k.fog == point_variant;
            canonicalize_shader_key(r.k);
            if (sprite) r.k.fog = point_variant;''', 2)
    patch('    ShaderKey key = make_shader_key(st);', '''    ShaderKey key = make_shader_key(st);
    if (prim == 2 && key.num_texgens) key.fog = point_variant;''')
    # GM4E01 always presents the entire visible image. Retain it on the GPU
    # before the game clears the EFB, without upstream's 4:3 window blit.
    patch('    glBindFramebuffer(GL_FRAMEBUFFER, g_efb_fbo);\n    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_efb_color, 0);',
          '''    gl_render::share_depth(g_efb_depth);
    glBindFramebuffer(GL_FRAMEBUFFER, g_efb_fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g_efb_color, 0);''')
    # The midpoint uses the current frame's resources, then the original
    # endpoint uploads its own vertices. Advance each GX lifetime only once.
    patch('        g_render_frame++;', '        if (!gl_render::replay) g_render_frame++;')
    patch('        evict_textures(b);', '        if (!gl_render::replay) evict_textures(b);')
    patch('        upload_textures(b);', '        if (!gl_render::replay) upload_textures(b);')
    # HD textures arrive asynchronously under an existing GX ID. Release the
    # old GL object and avoid expanding native BC7 blocks on the CPU.
    patch('#include "gl_gx.h"', '#include "gl_gx.h"\n#include "hd.h"\n#include "gl_hd.h"\n#include "gl_display.h"')
    patch('uint32_t last_used; uint64_t hash; };', 'uint32_t last_used; uint64_t hash; bool borrowed, narrow; };')
    patch('static std::unordered_map<uint32_t, GlTex> g_textures;',
          '''static std::unordered_map<uint32_t, GlTex> g_textures;
void bind_hd(uint32_t id,uint64_t hash,unsigned name,unsigned w,unsigned h,unsigned levels) {
    auto &t=g_textures[id];
    if (!t.borrowed && t.tex) glDeleteTextures(1,&t.tex);
    t={};
    t.tex=name; t.w=w; t.h=h; t.levels=levels; t.hash=hash; t.borrowed=true;
}''')
    patch('            glDeleteTextures(1, &it->second.tex);',
          '            if (!it->second.borrowed) glDeleteTextures(1, &it->second.tex);')
    patch('if (!reuse && old != g_textures.end()) glDeleteTextures(1, &old->second.tex);',
          'if (!reuse && old != g_textures.end() && !old->second.borrowed) glDeleteTextures(1, &old->second.tex);')
    patch('    GlTex g{};', '''    auto current=g_textures.find(t.id);
    if (current!=g_textures.end() && current->second.borrowed) return;
    GlTex g{};''')
    patch('    g.hash = t.hash;', '''    g.hash = t.hash;
    const bool blocks=hd::compressed(t);
    const bool allocated=gl_display_sample_storage((int)t.levels.size(),t.width,t.height,blocks);''')
    patch('    g_textures[t.id] = g;', '''    auto old=g_textures.find(t.id);
    if (old!=g_textures.end()) glDeleteTextures(1,&old->second.tex);
    g_textures[t.id] = g;''')
    # Keep the original sampler for copy and HUD passes, even when they
    # share the world's GX texture ID. A borrowed HD image supplies its
    # real level count here. Cache each factor instead of mutating bound
    # samplers or invalidating all texture bindings on a menu adjustment.
    patch('std::unordered_map<uint32_t, GLuint> g_samplers;',
          'std::unordered_map<uint64_t, GLuint> g_samplers;')
    patch('''static GLuint get_sampler(uint32_t mode0, uint32_t mode1, uint32_t levels) {
    uint32_t key = (mode0 & 0x3FFFFF) ^ (mode1 << 22) ^ (levels << 30);''',
          '''static GLuint get_sampler(uint32_t mode0, uint32_t mode1, uint32_t levels, bool world) {
    const bool linear_mips=levels>1 && (mode0&0x90)==0x90 && (mode0&0x60);
    const unsigned af=world && linear_mips ? gl_render::anisotropy : 1;
    uint64_t key = (mode0 & 0x3FFFFF) ^ (mode1 << 22) ^ (levels << 30);
    if (af>1) key = (uint64_t(af)<<38) | (uint64_t(mode1 & 0xffff)<<22) | (mode0 & 0x3fffff);''')
    patch('    g_samplers[key] = s;',
          '''    if (af>1) glSamplerParameterf(s,gl_render::texture_anisotropy,GLfloat(af));
    g_samplers[key] = s;''')
    patch('get_sampler(mode0, bp[base + 4], gt->efb ? 1 : gt->levels);',
          '''get_sampler(mode0, bp[base + 4], gt->efb ? 1 : gt->levels,
                                      perspective && !prim && !view_space && !st.tex_is_efb[m]);''')
    patch('        glTexImage2D(GL_TEXTURE_2D, (GLint)l, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, t.levels[l].data());',
          '''        if (allocated && !blocks)
            glTexSubImage2D(GL_TEXTURE_2D,(GLint)l,0,0,w,h,GL_RGBA,GL_UNSIGNED_BYTE,t.levels[l].data());
        else if (allocated)
            glCompressedTexSubImage2D(GL_TEXTURE_2D,(GLint)l,0,0,w,h,0x8e8c,
                                      (GLsizei)(t.levels[l].size()*4),t.levels[l].data());
        else if (blocks)
            glCompressedTexImage2D(GL_TEXTURE_2D,(GLint)l,0x8e8c /* RGBA BPTC UNORM */,w,h,0,
                                   (GLsizei)(t.levels[l].size()*4),t.levels[l].data());
        else
            glTexImage2D(GL_TEXTURE_2D,(GLint)l,GL_RGBA8,w,h,0,GL_RGBA,GL_UNSIGNED_BYTE,t.levels[l].data());''')
    patch('    if (dump) {\n        std::vector<uint8_t> px((size_t)t.width',
          '    if (dump && !hd::compressed(t)) {\n        std::vector<uint8_t> px((size_t)t.width')
    patch('glBufferData(GL_ARRAY_BUFFER, b.packed.size(), b.packed.data(), GL_STREAM_DRAW);',
          '''glBufferData(GL_ARRAY_BUFFER, b.packed.size(),
                     gl_render::mid_vertices ? gl_render::mid_vertices : b.packed.data(), GL_STREAM_DRAW);''')
    # Each interpolated pair has different positions but identical topology.
    # Assign separate vertex buffers and a common index buffer to each pair.
    patch('static constexpr int kVertexRing = 3;', 'static constexpr int kVertexRing = 6;')
    patch('g_ebos[kVertexRing];','g_ebos[kVertexRing/2];')
    patch('glGenBuffers(kVertexRing, g_ebos);','glGenBuffers(kVertexRing/2, g_ebos);')
    patch('g_ebos[r]', 'g_ebos[r/2]')
    patch('g_ebos[g_vertex_set]', 'g_ebos[g_vertex_set/2]')
    patch('        g_vertex_set = (g_vertex_set + 1) % kVertexRing;',
          '''        static const Batch *midpoint_batch = nullptr;
        const bool shared = gl_render::replay && midpoint_batch == &b;
        midpoint_batch = gl_render::mid_vertices ? &b : nullptr;
        g_vertex_set = shared ? g_vertex_set+1 : ((g_vertex_set & ~1)+2) % kVertexRing;''')
    patch('static void upload_indices(const Batch& b) {',
          'static gl_render::ShadowBatch shadows;\nstatic void upload_indices(const Batch& b) {')
    patch('b.indices.data(), GL_STREAM_DRAW);', 'shadows.indices(b), GL_STREAM_DRAW);')
    patch('        upload_indices(b);', '''        if (!shared) {
            shadows.prepare(b, gl_render::mid_vertices, join_triangles && g_base_vertex);
            upload_indices(b);
        }''')
    patch('if (do_present) present(c.copy);',
          '''if (do_present) {
                if (!gl_render::mid_vertices) ++g_present_count;
                gl_render::capture(g_efb_fbo, g_efb_color, c.copy);
            }''')
    patch('#include "gl_gx.h"', '#include "gl_gx.h"\n#include "gl_shadow_batch.h"\n#include "gl_visibility.h"')
    # Keep every original depth plane when z-freeze is used and retain
    # per-command behavior for upstream draw filters and diagnostics.
    patch('    if (!again) {', '''
    bool join_triangles = !leave_out && g_hide.empty() && !getenv("GCN_DRAWLOG") &&
                          !getenv("GCN_DRAW_SKIP") && !getenv("GCN_PIXEL");
    for (const auto &state : b.states)
        if (state.bp[0] & (1u<<19)) { join_triangles=false; break; }
    if (!again) {''')
    patch('            const auto &s = b.states[c.state];', '''            const auto &s = b.states[c.state];
            Cmd run;
            const bool grouped = shadows.draw(b, ci, run);
            if (!grouped) run = join_triangles ? gl_render::triangles(b, ci) : c;
            if (!grouped && join_triangles && gl_render::outside(b,run,gl_render::mid_vertices)) {
                touch_textures(s);
                ++gl_render::work.culled;
                break;
            }''')
    patch('            if (!zfreeze) zfreeze_plane(b, c, g_zplane);',
          '            if (!join_triangles && !zfreeze) zfreeze_plane(b, c, g_zplane);')
    patch('''                apply_state(b.states[c.state], c.prim);
                cur_state = c.state;''',
          '''                if (join_triangles && !c.prim && !cur_prim && cur_state != UINT32_MAX &&
                    g_applied.valid && !g_draw_skip && !g_cull_swap && g_gl_cull > 0 &&
                    gl_render::shadow_switch(b.states[cur_state],s)) {
                    g_gl_cull = (s.bp[0] >> 14) & 3;
                    glCullFace(g_gl_cull == 2 ? GL_BACK : GL_FRONT);
                    glBlendEquation(s.bp[0x41] & 0x800 ? GL_FUNC_REVERSE_SUBTRACT : GL_FUNC_ADD);
                    g_applied.bp[0] = s.bp[0];
                    g_applied.bp[0x41] = s.bp[0x41];
                    ++gl_render::work.shadows;
                } else apply_state(s, c.prim);
                cur_state = c.state;''')
    patch('            draw_cmd(b, c);', '''            draw_cmd(b, run);
            ++gl_render::work.draws;''')
    write_changed(Path(source), code)

    data = (DD / "src/shader_keys.bin").read_bytes()
    rows = [", ".join(map(str, data[i:i+24])) for i in range(0, len(data), 24)]
    write_changed(Path(header), "static constexpr unsigned char shader_keys[] = {\n" +
                  ",\n".join(rows) + "\n};\n")


if __name__ == "__main__":
    if len(sys.argv) != 3:
        raise SystemExit("Usage: gl_patch.py <generated.cpp> <shader_keys.h>")
    generate(sys.argv[1], sys.argv[2])
