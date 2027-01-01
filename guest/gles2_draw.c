#define _GNU_SOURCE
#include <GLES2/gl2.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "gl_client.h"

#define GL_API __attribute__((visibility("default")))

static void emit_uf(GLint loc, uint32_t comps, GLsizei cnt, const GLfloat *v) {
    if (cnt <= 0 || !v) return;
    size_t n = (size_t)comps * (size_t)cnt * 4;
    uint8_t *b = (uint8_t *)malloc(12 + n); if (!b) return;
    uint32_t hdr[3] = {(uint32_t)loc, comps, (uint32_t)cnt};
    memcpy(b, hdr, 12); memcpy(b + 12, v, n);
    wc_gl_emit(OP_GL_UNIFORM_F, b, (uint32_t)(12 + n)); free(b);
}
static void emit_ui(GLint loc, uint32_t comps, GLsizei cnt, const GLint *v) {
    if (cnt <= 0 || !v) return;
    size_t n = (size_t)comps * (size_t)cnt * 4;
    uint8_t *b = (uint8_t *)malloc(12 + n); if (!b) return;
    uint32_t hdr[3] = {(uint32_t)loc, comps, (uint32_t)cnt};
    memcpy(b, hdr, 12); memcpy(b + 12, v, n);
    wc_gl_emit(OP_GL_UNIFORM_I, b, (uint32_t)(12 + n)); free(b);
}
static void emit_um(GLint loc, uint32_t dim, GLsizei cnt, GLboolean tr, const GLfloat *v) {
    if (cnt <= 0 || !v) return;
    size_t n = (size_t)dim * dim * (size_t)cnt * 4;
    uint8_t *b = (uint8_t *)malloc(16 + n); if (!b) return;
    uint32_t hdr[4] = {(uint32_t)loc, dim, (uint32_t)cnt, tr};
    memcpy(b, hdr, 16); memcpy(b + 16, v, n);
    wc_gl_emit(OP_GL_UNIFORM_MAT, b, (uint32_t)(16 + n)); free(b);
}
GL_API void glUniform1f(GLint l, GLfloat a) { emit_uf(l, 1, 1, &a); }
GL_API void glUniform2f(GLint l, GLfloat a, GLfloat b) { GLfloat v[2]={a,b}; emit_uf(l, 2, 1, v); }
GL_API void glUniform3f(GLint l, GLfloat a, GLfloat b, GLfloat c) { GLfloat v[3]={a,b,c}; emit_uf(l, 3, 1, v); }
GL_API void glUniform4f(GLint l, GLfloat a, GLfloat b, GLfloat c, GLfloat d) { GLfloat v[4]={a,b,c,d}; emit_uf(l, 4, 1, v); }
GL_API void glUniform1fv(GLint l, GLsizei n, const GLfloat *v) { emit_uf(l, 1, n, v); }
GL_API void glUniform2fv(GLint l, GLsizei n, const GLfloat *v) { emit_uf(l, 2, n, v); }
GL_API void glUniform3fv(GLint l, GLsizei n, const GLfloat *v) { emit_uf(l, 3, n, v); }
GL_API void glUniform4fv(GLint l, GLsizei n, const GLfloat *v) { emit_uf(l, 4, n, v); }
GL_API void glUniform1i(GLint l, GLint a) { emit_ui(l, 1, 1, &a); }
GL_API void glUniform2i(GLint l, GLint a, GLint b) { GLint v[2]={a,b}; emit_ui(l, 2, 1, v); }
GL_API void glUniform3i(GLint l, GLint a, GLint b, GLint c) { GLint v[3]={a,b,c}; emit_ui(l, 3, 1, v); }
GL_API void glUniform4i(GLint l, GLint a, GLint b, GLint c, GLint d) { GLint v[4]={a,b,c,d}; emit_ui(l, 4, 1, v); }
GL_API void glUniform1iv(GLint l, GLsizei n, const GLint *v) { emit_ui(l, 1, n, v); }
GL_API void glUniform2iv(GLint l, GLsizei n, const GLint *v) { emit_ui(l, 2, n, v); }
GL_API void glUniform3iv(GLint l, GLsizei n, const GLint *v) { emit_ui(l, 3, n, v); }
GL_API void glUniform4iv(GLint l, GLsizei n, const GLint *v) { emit_ui(l, 4, n, v); }
GL_API void glUniformMatrix2fv(GLint l, GLsizei n, GLboolean t, const GLfloat *v) { emit_um(l, 2, n, t, v); }
GL_API void glUniformMatrix3fv(GLint l, GLsizei n, GLboolean t, const GLfloat *v) { emit_um(l, 3, n, t, v); }
GL_API void glUniformMatrix4fv(GLint l, GLsizei n, GLboolean t, const GLfloat *v) { emit_um(l, 4, n, t, v); }
GL_API void glVertexAttrib4f(GLuint i, GLfloat x, GLfloat y, GLfloat z, GLfloat w) {
    struct { uint32_t i; float v[4]; } p = {i, {x,y,z,w}}; wc_gl_emit(OP_GL_VERTEX_ATTRIB_F, &p, sizeof(p));
}
GL_API void glVertexAttrib1f(GLuint i, GLfloat x) { glVertexAttrib4f(i, x, 0, 0, 1); }
GL_API void glVertexAttrib2f(GLuint i, GLfloat x, GLfloat y) { glVertexAttrib4f(i, x, y, 0, 1); }
GL_API void glVertexAttrib3f(GLuint i, GLfloat x, GLfloat y, GLfloat z) { glVertexAttrib4f(i, x, y, z, 1); }

typedef struct { int enabled, is_client; GLint size; GLenum type; GLboolean norm; GLsizei stride; const void *ptr; } wc_attr_t;
static __thread wc_attr_t g_attrs[16];

static size_t type_sz(GLenum t) { return (t == GL_BYTE || t == GL_UNSIGNED_BYTE) ? 1 : ((t == GL_SHORT || t == GL_UNSIGNED_SHORT) ? 2 : 4); }

GL_API void glEnableVertexAttribArray(GLuint idx) {
    if (idx < 16) g_attrs[idx].enabled = 1;
    uint32_t a[2] = {idx, 1}; wc_gl_emit(OP_GL_ATTRIB_ENABLE, a, 8);
}
GL_API void glDisableVertexAttribArray(GLuint idx) {
    if (idx < 16) g_attrs[idx].enabled = 0;
    uint32_t a[2] = {idx, 0}; wc_gl_emit(OP_GL_ATTRIB_ENABLE, a, 8);
}
GL_API void glVertexAttribPointer(GLuint idx, GLint sz, GLenum typ, GLboolean norm, GLsizei stride, const void *ptr) {
    wc_gl_tls_t *t = wc_gl_get_tls();
    if (idx < 16) {
        g_attrs[idx].is_client = (t->cur_vbo == 0 && ptr != NULL);
        g_attrs[idx].size = sz; g_attrs[idx].type = typ; g_attrs[idx].norm = norm; g_attrs[idx].stride = stride; g_attrs[idx].ptr = ptr;
    }
    if (t->cur_vbo != 0) {
        uint32_t a[6] = {idx, (uint32_t)sz, typ, norm, (uint32_t)stride, (uint32_t)(uintptr_t)ptr};
        wc_gl_emit(OP_GL_ATTRIB_PTR, a, 24);
    }
}
static void upload_client_attrs(size_t max_vert) {
    if (!max_vert) return;
    for (uint32_t i = 0; i < 16; i++) {
        wc_attr_t *a = &g_attrs[i];
        if (!a->enabled || !a->is_client || !a->ptr) continue;
        size_t elem = (size_t)a->size * type_sz(a->type);
        size_t st = a->stride > 0 ? (size_t)a->stride : elem;
        size_t bytes = (max_vert - 1) * st + elem;
        uint8_t *b = (uint8_t *)malloc(20 + bytes); if (!b) continue;
        uint32_t hdr[5] = {i, (uint32_t)a->size, a->type, a->norm, (uint32_t)st};
        memcpy(b, hdr, 20); memcpy(b + 20, a->ptr, bytes);
        wc_gl_emit(OP_GL_CLIENT_VBUF, b, (uint32_t)(20 + bytes)); free(b);
    }
}
GL_API void glDrawArrays(GLenum mode, GLint first, GLsizei count) {
    if (count > 0) upload_client_attrs((size_t)(first + count));
    uint32_t a[3] = {mode, (uint32_t)first, (uint32_t)count}; wc_gl_emit(OP_GL_DRAW_ARRAYS, a, 12);
}
extern const uint8_t *wc_ibo_get(GLuint id, size_t *out_sz);

GL_API void glDrawElements(GLenum mode, GLsizei count, GLenum typ, const void *indices) {
    wc_gl_tls_t *t = wc_gl_get_tls();
    int is_cli = (t->cur_ibo == 0 && indices != NULL);
    size_t isz = type_sz(typ), ibytes = (is_cli && count > 0) ? (size_t)count * isz : 0;
    int has_cli_attr = 0;
    for (int i = 0; i < 16; i++) if (g_attrs[i].enabled && g_attrs[i].is_client) { has_cli_attr = 1; break; }
    if (has_cli_attr && count > 0) {
        const uint8_t *ip = NULL; size_t nidx = (size_t)count;
        if (is_cli) {
            ip = (const uint8_t *)indices;
        } else if (t->cur_ibo != 0) {
            size_t ssz = 0, off = (size_t)(uintptr_t)indices;
            const uint8_t *sh = wc_ibo_get(t->cur_ibo, &ssz);
            if (sh && off < ssz) { ip = sh + off; size_t max_i = (ssz - off) / isz; if (nidx > max_i) nidx = max_i; }
        }
        if (ip) {
            size_t mv = 0;
            for (size_t i = 0; i < nidx; i++) {
                size_t v = (isz == 1) ? ip[i] : ((isz == 2) ? ((const uint16_t *)ip)[i] : ((const uint32_t *)ip)[i]);
                if (v + 1 > mv) mv = v + 1;
            }
            upload_client_attrs(mv);
        }
    }
    uint8_t *b = (uint8_t *)malloc(20 + ibytes); if (!b) return;
    uint32_t hdr[5] = {mode, (uint32_t)count, typ, (uint32_t)is_cli, is_cli ? 0u : (uint32_t)(uintptr_t)indices};
    memcpy(b, hdr, 20); if (ibytes) memcpy(b + 20, indices, ibytes);
    wc_gl_emit(OP_GL_DRAW_ELEMENTS, b, (uint32_t)(20 + ibytes)); free(b);
}
GL_API void glReadPixels(GLint x, GLint y, GLsizei w, GLsizei h, GLenum fmt, GLenum typ, void *px) {
    if (!px || w <= 0 || h <= 0) return;
    uint32_t align = wc_gl_get_tls()->pack_align; if (!align) align = 4;
    size_t bpp = (fmt == GL_ALPHA) ? 1 : (fmt == GL_RGB ? 3 : 4);
    size_t row = ((size_t)w * bpp + align - 1) & ~(size_t)(align - 1);
    uint32_t sz = (uint32_t)(row * (size_t)h);
    uint32_t req[7] = {(uint32_t)x,(uint32_t)y,(uint32_t)w,(uint32_t)h,fmt,typ,sz};
    wc_gl_call(OP_GL_READ_PIXELS, req, 28, px, sz, NULL);
}
