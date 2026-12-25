// SPDX-License-Identifier: GPL-3.0-or-later
// Included inside namespace gx after the shader and VAO definitions.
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
