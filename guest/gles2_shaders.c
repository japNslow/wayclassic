#define _GNU_SOURCE
#include <GLES2/gl2.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "gl_client.h"

#define GL_API __attribute__((visibility("default")))

GL_API GLuint glCreateShader(GLenum type) {
    uint32_t t = type; int32_t id = 0;
    wc_gl_call(OP_GL_CREATE_SHADER, &t, 4, &id, 4, NULL);
    return (GLuint)id;
}
GL_API void glShaderSource(GLuint sh, GLsizei count, const GLchar *const *str, const GLint *lens) {
    size_t tot = 4;
    for (GLsizei i = 0; i < count; i++) tot += (lens && lens[i] >= 0) ? (size_t)lens[i] : strlen(str[i] ? str[i] : "");
    uint8_t *buf = (uint8_t *)malloc(tot);
    if (!buf) return;
    memcpy(buf, &sh, 4); size_t off = 4;
    for (GLsizei i = 0; i < count; i++) {
        const char *s = str[i] ? str[i] : "";
        size_t n = (lens && lens[i] >= 0) ? (size_t)lens[i] : strlen(s);
        memcpy(buf + off, s, n); off += n;
    }
    wc_gl_emit(OP_GL_SHADER_SOURCE, buf, (uint32_t)off);
    free(buf);
}
GL_API void glCompileShader(GLuint sh) { wc_gl_emit(OP_GL_COMPILE_SHADER, &sh, 4); }
GL_API void glDeleteShader(GLuint sh) { wc_gl_emit(OP_GL_DELETE_SHADER, &sh, 4); }
GL_API void glGetShaderiv(GLuint sh, GLenum p, GLint *out) {
    uint32_t a[2] = {sh, p}; int32_t v = 0;
    if (out && wc_gl_call(OP_GL_GET_SHADERIV, a, 8, &v, 4, NULL) == 0) *out = v;
}
GL_API void glGetShaderInfoLog(GLuint sh, GLsizei cap, GLsizei *len, GLchar *log) {
    uint32_t got = 0;
    if (log && cap > 0 && wc_gl_call(OP_GL_GET_SHADER_LOG, &sh, 4, log, (uint32_t)(cap - 1), &got) == 0) log[got] = 0;
    if (len) *len = (GLsizei)got;
}
GL_API GLuint glCreateProgram(void) { int32_t id = 0; wc_gl_call(OP_GL_CREATE_PROGRAM, NULL, 0, &id, 4, NULL); return (GLuint)id; }
GL_API void glAttachShader(GLuint p, GLuint s) { uint32_t a[2] = {p, s}; wc_gl_emit(OP_GL_ATTACH_SHADER, a, 8); }
GL_API void glDetachShader(GLuint p, GLuint s) { (void)p; (void)s; }
GL_API void glBindAttribLocation(GLuint p, GLuint idx, const GLchar *name) {
    size_t nl = name ? strlen(name) : 0;
    uint8_t *b = (uint8_t *)malloc(8 + nl); if (!b) return;
    memcpy(b, &p, 4); memcpy(b + 4, &idx, 4); if (nl) memcpy(b + 8, name, nl);
    wc_gl_emit(OP_GL_BIND_ATTRIB_LOC, b, (uint32_t)(8 + nl)); free(b);
}
GL_API void glLinkProgram(GLuint p) { wc_gl_emit(OP_GL_LINK_PROGRAM, &p, 4); }
GL_API void glUseProgram(GLuint p) { wc_gl_emit(OP_GL_USE_PROGRAM, &p, 4); }
GL_API void glDeleteProgram(GLuint p) { wc_gl_emit(OP_GL_DELETE_PROGRAM, &p, 4); }
GL_API void glGetProgramiv(GLuint pr, GLenum p, GLint *out) {
    uint32_t a[2] = {pr, p}; int32_t v = 0;
    if (out && wc_gl_call(OP_GL_GET_PROGRAMIV, a, 8, &v, 4, NULL) == 0) *out = v;
}
GL_API void glGetProgramInfoLog(GLuint pr, GLsizei cap, GLsizei *len, GLchar *log) {
    uint32_t got = 0;
    if (log && cap > 0 && wc_gl_call(OP_GL_GET_PROGRAM_LOG, &pr, 4, log, (uint32_t)(cap - 1), &got) == 0) log[got] = 0;
    if (len) *len = (GLsizei)got;
}
static GLint get_loc(uint16_t op, GLuint p, const GLchar *name) {
    size_t nl = name ? strlen(name) : 0;
    uint8_t *b = (uint8_t *)malloc(4 + nl); if (!b) return -1;
    memcpy(b, &p, 4); if (nl) memcpy(b + 4, name, nl);
    int32_t r = -1; wc_gl_call(op, b, (uint32_t)(4 + nl), &r, 4, NULL); free(b); return r;
}
GL_API GLint glGetUniformLocation(GLuint p, const GLchar *n) { return get_loc(OP_GL_GET_UNIFORM_LOC, p, n); }
GL_API GLint glGetAttribLocation(GLuint p, const GLchar *n) { return get_loc(OP_GL_GET_ATTRIB_LOC, p, n); }
