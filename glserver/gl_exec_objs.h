#pragma once
#include "gl_exec_shaders.h"

static int handle_gl_objs(gl_client_t *c, uint16_t op, const uint8_t *p, uint32_t len) {
    switch (op) {
    case OP_GL_GEN_IDS: {
        uint32_t kind = u32_at(p, 0), n = u32_at(p, 4);
        if (n > 256) n = 256;
        GLuint ids[256] = {0};
        if (kind == 1) glGenBuffers((GLsizei)n, ids);
        else if (kind == 2) glGenTextures((GLsizei)n, ids);
        else if (kind == 3) glGenFramebuffers((GLsizei)n, ids);
        else if (kind == 4) glGenRenderbuffers((GLsizei)n, ids);
        return send_rep(c->fd, op, ids, n * 4);
    }
    case OP_GL_DEL_IDS: {
        uint32_t kind = u32_at(p, 0), n = (len > 4) ? (len - 4) / 4 : 0;
        const GLuint *ids = (const GLuint *)(p + 4);
        if (kind == 1) glDeleteBuffers((GLsizei)n, ids);
        else if (kind == 2) glDeleteTextures((GLsizei)n, ids);
        else if (kind == 3) glDeleteFramebuffers((GLsizei)n, ids);
        else if (kind == 4) glDeleteRenderbuffers((GLsizei)n, ids);
        return 0;
    }
    case OP_GL_BIND_OBJ: {
        uint32_t kind = u32_at(p, 0), target = u32_at(p, 4), obj = u32_at(p, 8);
        if (kind == 1) { if (target == GL_ARRAY_BUFFER) c->cur_vbo = obj; glBindBuffer(target, obj); }
        else if (kind == 2) glBindTexture(target, obj);
        else if (kind == 3) { c->guest_fbo = obj; GLuint fb = obj ? obj : c->cur_fbo; glBindFramebuffer(target, fb); }
        else if (kind == 4) glBindRenderbuffer(target, obj);
        return 0;
    }
    case OP_GL_BUFFER_DATA:
        glBufferData(u32_at(p, 0), (GLsizeiptr)u32_at(p, 4), u32_at(p, 12) ? (p + 16) : NULL, u32_at(p, 8));
        return 0;
    case OP_GL_BUFFER_SUBDATA:
        glBufferSubData(u32_at(p, 0), (GLintptr)u32_at(p, 4), (GLsizeiptr)(len - 8), p + 8);
        return 0;
    case OP_GL_ACTIVE_TEXTURE: glActiveTexture(u32_at(p, 0)); return 0;
    case OP_GL_TEX_PARAMI: glTexParameteri(u32_at(p, 0), u32_at(p, 4), i32_at(p, 8)); return 0;
    case OP_GL_TEX_IMAGE_2D:
        glTexImage2D(u32_at(p, 0), i32_at(p, 4), i32_at(p, 8), i32_at(p, 12), i32_at(p, 16),
                     i32_at(p, 20), u32_at(p, 24), u32_at(p, 28), u32_at(p, 32) ? (p + 36) : NULL);
        return 0;
    case OP_GL_TEX_SUBIMAGE_2D:
        glTexSubImage2D(u32_at(p, 0), i32_at(p, 4), i32_at(p, 8), i32_at(p, 12), i32_at(p, 16),
                        i32_at(p, 20), u32_at(p, 24), u32_at(p, 28), p + 32);
        return 0;
    case OP_GL_GEN_MIPMAP: glGenerateMipmap(u32_at(p, 0)); return 0;
    case OP_GL_FB_TEX_2D:
        glFramebufferTexture2D(u32_at(p, 0), u32_at(p, 4), u32_at(p, 8), u32_at(p, 12), i32_at(p, 16));
        return 0;
    case OP_GL_FB_RB:
        glFramebufferRenderbuffer(u32_at(p, 0), u32_at(p, 4), u32_at(p, 8), u32_at(p, 12));
        return 0;
    case OP_GL_RB_STORAGE:
        glRenderbufferStorage(u32_at(p, 0), u32_at(p, 4), i32_at(p, 8), i32_at(p, 12));
        return 0;
    case OP_GL_CHECK_FB: return send_i32(c->fd, op, (int32_t)glCheckFramebufferStatus(u32_at(p, 0)));
    default: return 1;
    }
}
