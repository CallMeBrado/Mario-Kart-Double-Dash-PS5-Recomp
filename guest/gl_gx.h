// SPDX-License-Identifier: GPL-3.0-or-later
// Hooks used by the build's private copy of the pinned GL backend.
#pragma once
#include "gx/render.h"
#include "gl_render.h"

namespace gx {
void prime_programs();
}

namespace gl_render {
extern FrameStats work;
extern int w, h;
// Both the EXT and ARB versions use these same OpenGL constants. The
// pinned GLAD headers only define symbols in core OpenGL 3.3.
constexpr unsigned texture_anisotropy=0x84fe, max_texture_anisotropy=0x84ff;
extern int anisotropy;
extern const uint8_t *mid_vertices;
extern bool replay;
bool select_view(const gx::Batch &, const gx::Cmd &, unsigned tex_w, unsigned tex_h);
float horizontal_center(float x);
float horizontal_scale(float x);
float vertical_center(float y);
float vertical_scale(float y);
void scissor();
void copy_rect(const gx::EfbCopyCmd &, float rect[4]);
void copy_scissor(const gx::EfbCopyCmd &);
bool unused_probe(const gx::EfbCopyCmd &);
void share_depth(unsigned depth);
void capture(unsigned &source_fbo, unsigned &source_color, const gx::EfbCopyCmd &cc);
void error(const char *message, ...);
}
