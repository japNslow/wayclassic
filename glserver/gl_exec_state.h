#pragma once
#include "gl_exec_objs.h"

static int handle_gl_state(gl_client_t *c, uint16_t op, const uint8_t *p, uint32_t len) {
    (void)len;
    switch (op) {
    case OP_GL_VIEWPORT: glViewport(i32_at(p, 0), i32_at(p, 4), i32_at(p, 8), i32_at(p, 12)); return 0;
    case OP_GL_SCISSOR: glScissor(i32_at(p, 0), i32_at(p, 4), i32_at(p, 8), i32_at(p, 12)); return 0;
    case OP_GL_CLEAR_COLOR: glClearColor(f32_at(p, 0), f32_at(p, 4), f32_at(p, 8), f32_at(p, 12)); return 0;
    case OP_GL_CLEAR: glClear(u32_at(p, 0)); return 0;
    case OP_GL_ENABLE: glEnable(u32_at(p, 0)); return 0;
    case OP_GL_DISABLE: glDisable(u32_at(p, 0)); return 0;
    case OP_GL_BLEND_FUNC_SEP: glBlendFuncSeparate(u32_at(p, 0), u32_at(p, 4), u32_at(p, 8), u32_at(p, 12)); return 0;
    case OP_GL_BLEND_EQ_SEP: glBlendEquationSeparate(u32_at(p, 0), u32_at(p, 4)); return 0;
    case OP_GL_COLOR_MASK: glColorMask(p[0], p[1], p[2], p[3]); return 0;
    case OP_GL_DEPTH_MASK: glDepthMask(p[0]); return 0;
    case OP_GL_DEPTH_FUNC: glDepthFunc(u32_at(p, 0)); return 0;
    case OP_GL_CULL_FACE: glCullFace(u32_at(p, 0)); return 0;
    case OP_GL_FRONT_FACE: glFrontFace(u32_at(p, 0)); return 0;
    case OP_GL_PIXEL_STOREI: glPixelStorei(u32_at(p, 0), i32_at(p, 4)); return 0;
    case OP_GL_STENCIL_FUNC: glStencilFunc(u32_at(p, 0), i32_at(p, 4), u32_at(p, 8)); return 0;
    case OP_GL_STENCIL_OP: glStencilOp(u32_at(p, 0), u32_at(p, 4), u32_at(p, 8)); return 0;
    case OP_GL_STENCIL_MASK: glStencilMask(u32_at(p, 0)); return 0;
    case OP_GL_FLUSH_FINISH:
        if (u32_at(p, 0)) { glFinish(); return send_i32(c->fd, op, 1); }
        glFlush(); return 0;
    case OP_GL_GET_ERROR: return send_i32(c->fd, op, (int32_t)glGetError());
    case OP_GL_GET_INTEGERV: {
        GLint vals[4] = {0, 0, 0, 0};
        GLenum pn = u32_at(p, 0);
        if (pn == GL_FRAMEBUFFER_BINDING) vals[0] = (GLint)c->guest_fbo;
        else glGetIntegerv(pn, vals);
        return send_rep(c->fd, op, vals, 16);
    }
    case OP_GL_GET_STRING: {
        uint32_t k = u32_at(p, 0);
        const char *s = NULL;
        if (k == GL_VERSION) s = "OpenGL ES 2.0 wayclassic (Mesa Iris Xe)";
        else if (k == GL_EXTENSIONS) s = "GL_OES_EGL_image GL_OES_EGL_image_external GL_OES_depth24 GL_OES_packed_depth_stencil GL_OES_rgb8_rgba8 GL_OES_vertex_half_float GL_EXT_texture_format_BGRA8888";
        else s = (const char *)glGetString(k);
        if (!s) s = "";
        return send_rep(c->fd, op, s, (uint32_t)strlen(s));
    }
    default: return 1;
    }
}
