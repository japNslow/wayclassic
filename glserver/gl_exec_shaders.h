#pragma once
#include "gl_state.h"

static uint32_t u32_at(const uint8_t *p, size_t off) { uint32_t v; memcpy(&v, p + off, 4); return v; }
static int32_t i32_at(const uint8_t *p, size_t off) { int32_t v; memcpy(&v, p + off, 4); return v; }
static float f32_at(const uint8_t *p, size_t off) { float v; memcpy(&v, p + off, 4); return v; }

static int handle_gl_shaders(gl_client_t *c, uint16_t op, const uint8_t *p, uint32_t len) {
    switch (op) {
    case OP_GL_CREATE_SHADER: return send_i32(c->fd, op, (int32_t)glCreateShader(u32_at(p, 0)));
    case OP_GL_SHADER_SOURCE: {
        GLuint sh = u32_at(p, 0);
        GLint slen = (GLint)(len - 4);
        const GLchar *src = (const GLchar *)(p + 4);
        glShaderSource(sh, 1, &src, &slen);
        return 0;
    }
    case OP_GL_COMPILE_SHADER: glCompileShader(u32_at(p, 0)); return 0;
    case OP_GL_DELETE_SHADER: glDeleteShader(u32_at(p, 0)); return 0;
    case OP_GL_GET_SHADERIV: {
        GLint v = 0; glGetShaderiv(u32_at(p, 0), u32_at(p, 4), &v);
        return send_i32(c->fd, op, v);
    }
    case OP_GL_GET_SHADER_LOG: {
        GLchar log[2048]; GLsizei n = 0;
        glGetShaderInfoLog(u32_at(p, 0), (GLsizei)sizeof(log), &n, log);
        return send_rep(c->fd, op, log, (uint32_t)n);
    }
    case OP_GL_CREATE_PROGRAM: return send_i32(c->fd, op, (int32_t)glCreateProgram());
    case OP_GL_ATTACH_SHADER: glAttachShader(u32_at(p, 0), u32_at(p, 4)); return 0;
    case OP_GL_BIND_ATTRIB_LOC: {
        char name[256]; size_t nl = len > 8 ? len - 8 : 0; if (nl >= sizeof(name)) nl = sizeof(name) - 1;
        memcpy(name, p + 8, nl); name[nl] = 0;
        glBindAttribLocation(u32_at(p, 0), u32_at(p, 4), name);
        return 0;
    }
    case OP_GL_LINK_PROGRAM: glLinkProgram(u32_at(p, 0)); return 0;
    case OP_GL_USE_PROGRAM: glUseProgram(u32_at(p, 0)); return 0;
    case OP_GL_DELETE_PROGRAM: glDeleteProgram(u32_at(p, 0)); return 0;
    case OP_GL_GET_PROGRAMIV: {
        GLint v = 0; glGetProgramiv(u32_at(p, 0), u32_at(p, 4), &v);
        return send_i32(c->fd, op, v);
    }
    case OP_GL_GET_PROGRAM_LOG: {
        GLchar log[2048]; GLsizei n = 0;
        glGetProgramInfoLog(u32_at(p, 0), (GLsizei)sizeof(log), &n, log);
        return send_rep(c->fd, op, log, (uint32_t)n);
    }
    case OP_GL_GET_UNIFORM_LOC:
    case OP_GL_GET_ATTRIB_LOC: {
        char name[256]; size_t nl = len > 4 ? len - 4 : 0; if (nl >= sizeof(name)) nl = sizeof(name) - 1;
        memcpy(name, p + 4, nl); name[nl] = 0;
        GLint r = (op == OP_GL_GET_UNIFORM_LOC) ? glGetUniformLocation(u32_at(p, 0), name)
                                                : glGetAttribLocation(u32_at(p, 0), name);
        return send_i32(c->fd, op, r);
    }
    default: return 1;
    }
}
