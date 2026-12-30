#define _GNU_SOURCE
#include <GLES2/gl2.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "gl_client.h"

#define GL_API __attribute__((visibility("default")))

GL_API void glViewport(GLint x, GLint y, GLsizei w, GLsizei h) { int32_t a[4] = {x,y,w,h}; wc_gl_emit(OP_GL_VIEWPORT, a, 16); }
GL_API void glScissor(GLint x, GLint y, GLsizei w, GLsizei h) { int32_t a[4] = {x,y,w,h}; wc_gl_emit(OP_GL_SCISSOR, a, 16); }
GL_API void glClearColor(GLclampf r, GLclampf g, GLclampf b, GLclampf a) { float v[4] = {r,g,b,a}; wc_gl_emit(OP_GL_CLEAR_COLOR, v, 16); }
GL_API void glClear(GLbitfield m) { uint32_t v = m; wc_gl_emit(OP_GL_CLEAR, &v, 4); }
GL_API void glEnable(GLenum cap) { uint32_t v = cap; wc_gl_emit(OP_GL_ENABLE, &v, 4); }
GL_API void glDisable(GLenum cap) { uint32_t v = cap; wc_gl_emit(OP_GL_DISABLE, &v, 4); }
GL_API void glBlendFunc(GLenum s, GLenum d) { uint32_t a[4] = {s,d,s,d}; wc_gl_emit(OP_GL_BLEND_FUNC_SEP, a, 16); }
GL_API void glBlendFuncSeparate(GLenum sr, GLenum dr, GLenum sa, GLenum da) { uint32_t a[4] = {sr,dr,sa,da}; wc_gl_emit(OP_GL_BLEND_FUNC_SEP, a, 16); }
GL_API void glBlendEquation(GLenum m) { uint32_t a[2] = {m,m}; wc_gl_emit(OP_GL_BLEND_EQ_SEP, a, 8); }
GL_API void glBlendEquationSeparate(GLenum mr, GLenum ma) { uint32_t a[2] = {mr,ma}; wc_gl_emit(OP_GL_BLEND_EQ_SEP, a, 8); }
GL_API void glColorMask(GLboolean r, GLboolean g, GLboolean b, GLboolean a) { uint8_t v[4] = {r,g,b,a}; wc_gl_emit(OP_GL_COLOR_MASK, v, 4); }
GL_API void glDepthMask(GLboolean f) { uint8_t v = f; wc_gl_emit(OP_GL_DEPTH_MASK, &v, 1); }
GL_API void glDepthFunc(GLenum f) { uint32_t v = f; wc_gl_emit(OP_GL_DEPTH_FUNC, &v, 4); }
GL_API void glCullFace(GLenum m) { uint32_t v = m; wc_gl_emit(OP_GL_CULL_FACE, &v, 4); }
GL_API void glFrontFace(GLenum m) { uint32_t v = m; wc_gl_emit(OP_GL_FRONT_FACE, &v, 4); }
GL_API void glStencilFunc(GLenum f, GLint r, GLuint m) { uint32_t a[3] = {f,(uint32_t)r,m}; wc_gl_emit(OP_GL_STENCIL_FUNC, a, 12); }
GL_API void glStencilOp(GLenum s, GLenum d, GLenum p) { uint32_t a[3] = {s,d,p}; wc_gl_emit(OP_GL_STENCIL_OP, a, 12); }
GL_API void glStencilMask(GLuint m) { uint32_t v = m; wc_gl_emit(OP_GL_STENCIL_MASK, &v, 4); }
GL_API void glPixelStorei(GLenum p, GLint v) {
    wc_gl_tls_t *t = wc_gl_get_tls();
    if (p == GL_PACK_ALIGNMENT) t->pack_align = (uint32_t)v;
    if (p == GL_UNPACK_ALIGNMENT) t->unpack_align = (uint32_t)v;
    uint32_t a[2] = {p, (uint32_t)v}; wc_gl_emit(OP_GL_PIXEL_STOREI, a, 8);
}
GL_API void glFlush(void) { uint32_t z = 0; wc_gl_emit(OP_GL_FLUSH_FINISH, &z, 4); wc_gl_flush(wc_gl_get_tls()); }
GL_API void glFinish(void) { uint32_t o = 1; int32_t r = 0; wc_gl_call(OP_GL_FLUSH_FINISH, &o, 4, &r, 4, NULL); }
GL_API GLenum glGetError(void) { int32_t e = 0; wc_gl_call(OP_GL_GET_ERROR, NULL, 0, &e, 4, NULL); return (GLenum)e; }
GL_API void glGetIntegerv(GLenum pname, GLint *params) {
    if (!params) return;
    uint32_t p = pname; GLint v[4] = {0,0,0,0};
    if (wc_gl_call(OP_GL_GET_INTEGERV, &p, 4, v, 16, NULL) == 0) {
        int n = (pname == GL_VIEWPORT || pname == GL_SCISSOR_BOX) ? 4 : (pname == GL_MAX_VIEWPORT_DIMS ? 2 : 1);
        for (int i = 0; i < n; i++) params[i] = v[i];
    }
}
GL_API void glGetBooleanv(GLenum pname, GLboolean *p) { if (p) { GLint v = 0; glGetIntegerv(pname, &v); *p = v ? 1 : 0; } }
GL_API void glGetFloatv(GLenum pname, GLfloat *p) { if (p) { GLint v = 0; glGetIntegerv(pname, &v); *p = (GLfloat)v; } }
GL_API const GLubyte *glGetString(GLenum name) {
    static char s_ver[128], s_ren[128], s_ven[128], s_ext[2048], s_sl[128];
    char *dst = (name == GL_VERSION) ? s_ver : (name == GL_RENDERER) ? s_ren : (name == GL_VENDOR) ? s_ven : (name == GL_EXTENSIONS) ? s_ext : s_sl;
    size_t cap = (name == GL_EXTENSIONS) ? sizeof(s_ext) : 128;
    if (!dst[0]) {
        uint32_t k = name, got = 0;
        if (wc_gl_call(OP_GL_GET_STRING, &k, 4, dst, (uint32_t)(cap - 1), &got) == 0) dst[got] = 0;
        else strcpy(dst, name == GL_VERSION ? "OpenGL ES 2.0 wayclassic" : "wayclassic");
    }
    return (const GLubyte *)dst;
}
