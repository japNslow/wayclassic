#define _GNU_SOURCE
#include <GLES2/gl2.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "gl_client.h"

#define GL_API __attribute__((visibility("default")))

#define MAX_IBOS 32
typedef struct { GLuint id; uint8_t *data; size_t sz; } wc_ibo_t;
static __thread wc_ibo_t g_ibos[MAX_IBOS];

static wc_ibo_t *ibo_slot(GLuint id, int create) {
    if (!id) return NULL;
    for (int i = 0; i < MAX_IBOS; i++) if (g_ibos[i].id == id) return &g_ibos[i];
    if (!create) return NULL;
    for (int i = 0; i < MAX_IBOS; i++) if (g_ibos[i].id == 0) { g_ibos[i].id = id; return &g_ibos[i]; }
    return NULL;
}
const uint8_t *wc_ibo_get(GLuint id, size_t *out_sz) {
    wc_ibo_t *s = ibo_slot(id, 0);
    if (!s || !s->data) return NULL;
    if (out_sz) *out_sz = s->sz;
    return s->data;
}

static size_t tex_bytes(GLsizei w, GLsizei h, GLenum fmt, GLenum typ, uint32_t align) {
    if (w <= 0 || h <= 0) return 0;
    size_t bpp = 4;
    if (typ == GL_UNSIGNED_SHORT_5_6_5 || typ == GL_UNSIGNED_SHORT_4_4_4_4 || typ == GL_UNSIGNED_SHORT_5_5_5_1) bpp = 2;
    else if (fmt == GL_ALPHA || fmt == GL_LUMINANCE) bpp = 1;
    else if (fmt == GL_LUMINANCE_ALPHA) bpp = 2;
    else if (fmt == GL_RGB) bpp = 3;
    size_t row = (size_t)w * bpp;
    if (align > 1) row = (row + align - 1) & ~(size_t)(align - 1);
    return row * (size_t)h;
}
static void gen_ids(uint32_t k, GLsizei n, GLuint *ids) {
    if (n <= 0 || !ids) return;
    uint32_t a[2] = {k, (uint32_t)n}; wc_gl_call(OP_GL_GEN_IDS, a, 8, ids, (uint32_t)n * 4, NULL);
}
static void del_ids(uint32_t k, GLsizei n, const GLuint *ids) {
    if (n <= 0 || !ids) return;
    uint8_t *b = (uint8_t *)malloc(4 + (size_t)n * 4); if (!b) return;
    memcpy(b, &k, 4); memcpy(b + 4, ids, (size_t)n * 4); wc_gl_emit(OP_GL_DEL_IDS, b, (uint32_t)(4 + n * 4)); free(b);
}
GL_API void glGenBuffers(GLsizei n, GLuint *ids) { gen_ids(1, n, ids); }
GL_API void glDeleteBuffers(GLsizei n, const GLuint *ids) {
    for (GLsizei i = 0; ids && i < n; i++) {
        wc_ibo_t *s = ibo_slot(ids[i], 0);
        if (s) { free(s->data); s->data = NULL; s->sz = 0; s->id = 0; }
    }
    del_ids(1, n, ids);
}
GL_API void glGenTextures(GLsizei n, GLuint *ids) { gen_ids(2, n, ids); }
GL_API void glDeleteTextures(GLsizei n, const GLuint *ids) { del_ids(2, n, ids); }
GL_API void glGenFramebuffers(GLsizei n, GLuint *ids) { gen_ids(3, n, ids); }
GL_API void glDeleteFramebuffers(GLsizei n, const GLuint *ids) { del_ids(3, n, ids); }
GL_API void glGenRenderbuffers(GLsizei n, GLuint *ids) { gen_ids(4, n, ids); }
GL_API void glDeleteRenderbuffers(GLsizei n, const GLuint *ids) { del_ids(4, n, ids); }

GL_API void glBindBuffer(GLenum t, GLuint id) {
    wc_gl_tls_t *tls = wc_gl_get_tls();
    if (t == GL_ARRAY_BUFFER) tls->cur_vbo = id;
    if (t == GL_ELEMENT_ARRAY_BUFFER) tls->cur_ibo = id;
    uint32_t a[3] = {1, t, id}; wc_gl_emit(OP_GL_BIND_OBJ, a, 12);
}
GL_API void glBindTexture(GLenum t, GLuint id) { uint32_t a[3] = {2, t, id}; wc_gl_emit(OP_GL_BIND_OBJ, a, 12); }
GL_API void glBindFramebuffer(GLenum t, GLuint id) { uint32_t a[3] = {3, t, id}; wc_gl_emit(OP_GL_BIND_OBJ, a, 12); }
GL_API void glBindRenderbuffer(GLenum t, GLuint id) { uint32_t a[3] = {4, t, id}; wc_gl_emit(OP_GL_BIND_OBJ, a, 12); }

GL_API void glBufferData(GLenum t, GLsizeiptr sz, const void *d, GLenum u) {
    if (t == GL_ELEMENT_ARRAY_BUFFER && sz > 0) {
        wc_ibo_t *s = ibo_slot(wc_gl_get_tls()->cur_ibo, 1);
        if (s) {
            uint8_t *nb = (uint8_t *)realloc(s->data, (size_t)sz);
            if (nb) { s->data = nb; s->sz = (size_t)sz; if (d) memcpy(nb, d, (size_t)sz); else memset(nb, 0, (size_t)sz); }
        }
    }
    size_t pl = (d && sz > 0) ? (size_t)sz : 0;
    uint8_t *b = (uint8_t *)malloc(16 + pl); if (!b) return;
    uint32_t hdr[4] = {t, (uint32_t)sz, u, d ? 1u : 0u};
    memcpy(b, hdr, 16); if (pl) memcpy(b + 16, d, pl);
    wc_gl_emit(OP_GL_BUFFER_DATA, b, (uint32_t)(16 + pl)); free(b);
}
GL_API void glBufferSubData(GLenum t, GLintptr off, GLsizeiptr sz, const void *d) {
    if (!d || sz <= 0) return;
    if (t == GL_ELEMENT_ARRAY_BUFFER && off >= 0) {
        wc_ibo_t *s = ibo_slot(wc_gl_get_tls()->cur_ibo, 0);
        if (s && s->data && (size_t)off + (size_t)sz <= s->sz) memcpy(s->data + off, d, (size_t)sz);
    }
    uint8_t *b = (uint8_t *)malloc(8 + (size_t)sz); if (!b) return;
    uint32_t hdr[2] = {t, (uint32_t)off}; memcpy(b, hdr, 8); memcpy(b + 8, d, (size_t)sz);
    wc_gl_emit(OP_GL_BUFFER_SUBDATA, b, (uint32_t)(8 + sz)); free(b);
}
GL_API void glActiveTexture(GLenum t) { wc_gl_emit(OP_GL_ACTIVE_TEXTURE, &t, 4); }
GL_API void glTexParameteri(GLenum t, GLenum p, GLint v) { uint32_t a[3] = {t, p, (uint32_t)v}; wc_gl_emit(OP_GL_TEX_PARAMI, a, 12); }
GL_API void glTexParameterf(GLenum t, GLenum p, GLfloat v) { glTexParameteri(t, p, (GLint)v); }
GL_API void glGenerateMipmap(GLenum t) { wc_gl_emit(OP_GL_GEN_MIPMAP, &t, 4); }
GL_API void glFramebufferTexture2D(GLenum t, GLenum a, GLenum tt, GLuint tx, GLint lv) { uint32_t p[5] = {t,a,tt,tx,(uint32_t)lv}; wc_gl_emit(OP_GL_FB_TEX_2D, p, 20); }
GL_API void glFramebufferRenderbuffer(GLenum t, GLenum a, GLenum rt, GLuint rb) { uint32_t p[4] = {t,a,rt,rb}; wc_gl_emit(OP_GL_FB_RB, p, 16); }
GL_API void glRenderbufferStorage(GLenum t, GLenum f, GLsizei w, GLsizei h) { uint32_t p[4] = {t,f,(uint32_t)w,(uint32_t)h}; wc_gl_emit(OP_GL_RB_STORAGE, p, 16); }
GL_API GLenum glCheckFramebufferStatus(GLenum t) { int32_t r = 0; wc_gl_call(OP_GL_CHECK_FB, &t, 4, &r, 4, NULL); return (GLenum)r; }

GL_API void glTexImage2D(GLenum t, GLint lv, GLint inf, GLsizei w, GLsizei h, GLint brd, GLenum fmt, GLenum typ, const void *px) {
    size_t pl = px ? tex_bytes(w, h, fmt, typ, wc_gl_get_tls()->unpack_align) : 0;
    uint8_t *b = (uint8_t *)malloc(36 + pl); if (!b) return;
    uint32_t hdr[9] = {t,(uint32_t)lv,(uint32_t)inf,(uint32_t)w,(uint32_t)h,(uint32_t)brd,fmt,typ, px ? 1u : 0u};
    memcpy(b, hdr, 36); if (pl) memcpy(b + 36, px, pl);
    wc_gl_emit(OP_GL_TEX_IMAGE_2D, b, (uint32_t)(36 + pl)); free(b);
}
GL_API void glTexSubImage2D(GLenum t, GLint lv, GLint xo, GLint yo, GLsizei w, GLsizei h, GLenum fmt, GLenum typ, const void *px) {
    if (!px) return;
    size_t pl = tex_bytes(w, h, fmt, typ, wc_gl_get_tls()->unpack_align);
    uint8_t *b = (uint8_t *)malloc(32 + pl); if (!b) return;
    uint32_t hdr[8] = {t,(uint32_t)lv,(uint32_t)xo,(uint32_t)yo,(uint32_t)w,(uint32_t)h,fmt,typ};
    memcpy(b, hdr, 32); if (pl) memcpy(b + 32, px, pl);
    wc_gl_emit(OP_GL_TEX_SUBIMAGE_2D, b, (uint32_t)(32 + pl)); free(b);
}
GL_API void glEGLImageTargetTexture2DOES(GLenum t, void *img) { (void)t; (void)img; }
GL_API void glEGLImageTargetRenderbufferStorageOES(GLenum t, void *img) { (void)t; (void)img; }
