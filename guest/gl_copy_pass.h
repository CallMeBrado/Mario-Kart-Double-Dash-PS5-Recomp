// SPDX-License-Identifier: GPL-3.0-or-later
// Included in the private GX backend after its shader and texture helpers.
// The race effects use a half-size alpha mask and two adjacent copies of
// the same rectangle for fog. Keep each texture ID and sampling rule.
#pragma once
namespace race_copy {
struct Pass { GLuint program, fbo; GLint rect; bool disabled; };
static Pass mask, fog;

static void init(GLuint vs) {
    auto setup=[&](Pass &p,const char *source) {
        p.disabled=false;
        p.program=link(vs,compile(GL_FRAGMENT_SHADER,source));
        p.rect=glGetUniformLocation(p.program,"u_rect");
        glGenFramebuffers(1,&p.fbo);
        glUseProgram(p.program);
        glUniform1i(glGetUniformLocation(p.program,"u_src"),0);
    };
    setup(mask,GCN_GLSL_VERSION R"(
in vec2 v_uv;
uniform sampler2D u_src;
out float mask_value;
void main() {
    mask_value=texture(u_src,vec2(v_uv.x,1.0-v_uv.y)).a;
}
)");
    setup(fog,GCN_GLSL_VERSION R"(
in vec2 v_uv;
uniform sampler2D u_src, u_depth;
layout(location=0) out vec4 rgb;
layout(location=1) out vec2 z16;
void main() {
    vec2 uv=vec2(v_uv.x,1.0-v_uv.y);
    rgb=vec4(texture(u_src,uv).rgb,1.0);
    float z=texture(u_depth,uv).r;
    uint zi=min(uint(z*16777215.0+0.5),16777215u);
    z16=vec2(float(zi>>16),float((zi>>8)&255u))/255.0;
}
)");
    glUniform1i(glGetUniformLocation(fog.program,"u_depth"),1);
    glUseProgram(0);
}

static GLuint target(const EfbCopyCmd &c, GLenum storage) {
    auto &t=g_textures[c.tex_id];
    const bool narrow=storage!=GL_RGBA8;
    if (!t.efb || t.w!=c.dst_w || t.h!=c.dst_h || t.narrow!=narrow || t.depth!=c.depth) {
        if (t.tex && !t.borrowed) glDeleteTextures(1,&t.tex);
        t={};
        t.efb=true;
        t.depth=c.depth;
        t.narrow=narrow;
        t.w=c.dst_w;
        t.h=c.dst_h;
        t.levels=1;
        glGenTextures(1,&t.tex);
        glBindTexture(GL_TEXTURE_2D,t.tex);
        glTexImage2D(GL_TEXTURE_2D,0,storage,c.dst_w*g_scale,c.dst_h*g_scale,0,
                     GL_RGBA,GL_UNSIGNED_BYTE,nullptr);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,0);
        if (narrow) {
            // A8 reads AAAA. Z16 reads the top byte as RGB and the next as A.
            const GLint lanes[]={GL_RED,GL_RED,GL_RED,c.depth ? GL_GREEN : GL_RED};
            glTexParameteriv(GL_TEXTURE_2D,GL_TEXTURE_SWIZZLE_RGBA,lanes);
        }
    }
    t.last_used=g_render_frame;
    return t.tex;
}

static bool eligible(const EfbCopyCmd &c) {
    return c.tex_id && !c.to_xfb && !c.writeback && !c.clear && !c.src_x && !c.src_y &&
           c.src_w==608 && c.src_h==448 && c.dst_w==304 && c.dst_h==224;
}

// Called only in the flat pass. The caller restores the viewport and
// invalidates the GL state shadow, as it does after a normal copy.
static bool draw(const Batch &b,size_t &i) {
    const auto &c=b.cmds[i].copy;
    if (!eligible(c) || c.depth) return false;
    const bool pair=c.format==4;
    if (pair) {
        // At lower scales one rounded depth byte can move the fog lookup
        // to another ramp entry. Keep those on the original two passes.
        if (gl_render::h!=2160) return false;
        if (i+1==b.cmds.size() || b.cmds[i+1].type!=CmdType::EfbCopy) return false;
        const auto &z=b.cmds[i+1].copy;
        if (!eligible(z) || !z.depth || z.format!=11 || z.tex_id==c.tex_id) return false;
    } else if (c.format!=7) return false;

    Pass &pass=pair ? fog : mask;
    if (pass.disabled) return false;
    // Keep any exception from an optional pass local to that pass. In
    // particular it must never poison the next frame's HD transfer.
    if (GLenum prior=glGetError()) gl_render::error("GL before copy %u: 0x%x",c.format,prior);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_BLEND);
    // The preceding GX pass can leave dual-source blend factors bound.
    // Reset them before binding two independent draw buffers.
    if (pair) glBlendFunc(GL_ONE,GL_ZERO);
    set_logic_op_off();
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    g_gl_cull=0;
    glColorMask(1,1,1,1);
    glBindFramebuffer(GL_FRAMEBUFFER,pass.fbo);
    glActiveTexture(GL_TEXTURE0);
    glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,
                           target(c,pair ? GL_RGBA8 : GL_R8),0);
    if (pair) {
        glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT1,GL_TEXTURE_2D,
                               target(b.cmds[i+1].copy,GL_RG8),0);
        const GLenum out[]={GL_COLOR_ATTACHMENT0,GL_COLOR_ATTACHMENT1};
        glDrawBuffers(2,out);
    }
    glBindTexture(GL_TEXTURE_2D,g_efb_color);
    glBindSampler(0,0);
    if (pair) {
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D,g_efb_depth);
        glBindSampler(1,0);
    }
    glViewport(0,0,c.dst_w*g_scale,c.dst_h*g_scale);
    glUseProgram(pass.program);
    float rect[4];
    gl_render::copy_rect(c,rect);
    glUniform4fv(pass.rect,1,rect);
    glBindVertexArray(g_copy_vao);
    GLenum status=glCheckFramebufferStatus(GL_FRAMEBUFFER);
    GLenum setup_error=glGetError();
    if (!setup_error && status==GL_FRAMEBUFFER_COMPLETE) glDrawArrays(GL_TRIANGLES,0,3);
    GLenum draw_error=glGetError();
    glBindFramebuffer(GL_FRAMEBUFFER,g_efb_fbo);
    glBindVertexArray(g_vao);
    if (status!=GL_FRAMEBUFFER_COMPLETE || setup_error || draw_error) {
        pass.disabled=true;
        gl_render::error("Fallback copy %u, FBO 0x%x setup 0x%x draw 0x%x",
                         c.format,status,setup_error,draw_error);
        // Narrow targets are replaced by do_efb_copy. Leave the depth
        // command in the stream so both textures are valid this frame.
        return false;
    }
    if (pair) {
        ++i;
        ++gl_render::work.pairs;
    }
    return true;
}
}
