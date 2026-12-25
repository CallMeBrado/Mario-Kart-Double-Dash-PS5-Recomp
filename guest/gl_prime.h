// SPDX-License-Identifier: GPL-3.0-or-later
// Included inside namespace gx after the shader and VAO definitions.

// Two-layer alpha effects can switch several TEV programs in one frame.
// Build the material combinations through the normal GX canonicalizer.
// This only populates the warmup queue. Actual draws still use game state.
static void prime_alpha_effects(auto enqueue) {
    if (!g_dual_source) return;
    PixelState s{};
    s.num_texgens=2;
    auto *bp=s.bp;
    bp[0]=1u<<10; // Two stages, map 0 on UV0 followed by map 1 on UV1.
    bp[0x28]=0x40 | (0x49<<12);
    bp[0x41]=(4u<<8) | (1u<<4) | 1; // Blend with source alpha.
    bp[0x42]=1u<<8;
    bp[0x43]=1;
    bp[0xf6]=4;
    bp[0xf7]=14; // Identity RGBA swap table.
    constexpr unsigned clamp=1u<<19, twice=1u<<20, subtract=1u<<18, minus_half=2u<<16;
    constexpr unsigned zero=15, c0=2, c1=4, tex=8;
    auto rgb=[](unsigned a,unsigned b,unsigned factor,unsigned add) {
        return (a<<12) | (b<<8) | (factor<<4) | add;
    };
    // Alpha stage 0 multiplies register 0 by texture alpha. Stage 1
    // combines the previous alpha with the second texture's contribution.
    constexpr unsigned first=(7u<<13) | (1u<<10) | (4u<<7) | (7u<<4) | clamp;
    constexpr unsigned second=(7u<<13) | (4u<<7) | clamp;
    bp[0xf3]=0x3fu<<16;
    bp[0xc1]=first | minus_half;
    bp[0xc2]=rgb(zero,zero,zero,0);
    bp[0xc3]=second | (1u<<10) | twice;
    for (unsigned base:{zero,c1}) {
        bp[0xc0]=rgb(base,c0,tex,zero) | clamp;
        enqueue(make_shader_key(s));
    }
    bp[0xf3]=0x3eu<<16;
    bp[0xc0]=rgb(zero,zero,zero,zero) | clamp;
    for (bool scale_first:{false,true}) {
        bp[0xc1]=first | (scale_first ? twice : 0);
        bp[0xc3]=second | (2u<<10) | subtract | (scale_first ? 0 : twice);
        for (bool tint:{false,true}) {
            bp[0xc2]=rgb(c0,tint ? c1 : zero,tint ? tex : zero,zero) | clamp;
            enqueue(make_shader_key(s));
        }
    }
}

// Linking GLSL does not select a native vertex layout or fragment export.
// Draw into the newly cleared EFB before the guest starts, so these variants
// are ready when the first kart or effect using them appears.
void prime_programs() {
    if (g_programs.empty()) return;
    // Supply valid, non-attachment images on all map and palette units.
    GLuint pixel=0;
    glGenTextures(1,&pixel);
    const uint32_t white=0xffffffffu;
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D,pixel);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,1,1,0,GL_RGBA,GL_UNSIGNED_BYTE,&white);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,0);
    for (unsigned i=1;i<16;++i) {
        glActiveTexture(GL_TEXTURE0+i);
        glBindTexture(GL_TEXTURE_2D,pixel);
    }
    glActiveTexture(GL_TEXTURE0);
    glBindFramebuffer(GL_FRAMEBUFFER,g_efb_fbo);
    glViewport(0,0,1,1);
    glBindVertexArray(g_vao);
    glBindBuffer(GL_ARRAY_BUFFER,g_vbo);
    // All three vertices coincide. Keep any point output in one pixel
    // and clear the target again before the guest can use it.
    const GpuVertex vertices[3]={};
    glBufferData(GL_ARRAY_BUFFER,sizeof(vertices),vertices,GL_STREAM_DRAW);
    const GLuint indices[]={0,1,2};
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,g_ebo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER,sizeof(indices),indices,GL_STREAM_DRAW);
    for (const auto &[key,program]:g_programs) {
        const bool point=key.fog==point_variant;
        glUseProgram(program.prog);
        bind_vertex_format(key.num_texgens>8 ? 8 : key.num_texgens);
        glDrawElements(point ? GL_POINTS : GL_TRIANGLES,point ? 1 : 3,GL_UNSIGNED_INT,nullptr);
    }
    glUseProgram(0);
    glDeleteTextures(1,&pixel);
    glViewport(0,0,gl_render::w,gl_render::h);
    glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
}
