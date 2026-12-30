#pragma once
#include "gl_exec_state.h"

static int handle_gl_draw(gl_client_t *c, uint16_t op, const uint8_t *p, uint32_t len) {
    switch (op) {
    case OP_GL_UNIFORM_F: {
        GLint loc = i32_at(p, 0); uint32_t comps = u32_at(p, 4), cnt = u32_at(p, 8);
        const GLfloat *v = (const GLfloat *)(p + 12);
        if (comps == 1) glUniform1fv(loc, (GLsizei)cnt, v);
        else if (comps == 2) glUniform2fv(loc, (GLsizei)cnt, v);
        else if (comps == 3) glUniform3fv(loc, (GLsizei)cnt, v);
        else if (comps == 4) glUniform4fv(loc, (GLsizei)cnt, v);
        return 0;
    }
    case OP_GL_UNIFORM_I: {
        GLint loc = i32_at(p, 0); uint32_t comps = u32_at(p, 4), cnt = u32_at(p, 8);
        const GLint *v = (const GLint *)(p + 12);
        if (comps == 1) glUniform1iv(loc, (GLsizei)cnt, v);
        else if (comps == 2) glUniform2iv(loc, (GLsizei)cnt, v);
        else if (comps == 3) glUniform3iv(loc, (GLsizei)cnt, v);
        else if (comps == 4) glUniform4iv(loc, (GLsizei)cnt, v);
        return 0;
    }
    case OP_GL_UNIFORM_MAT: {
        GLint loc = i32_at(p, 0); uint32_t dim = u32_at(p, 4), cnt = u32_at(p, 8), tr = u32_at(p, 12);
        const GLfloat *v = (const GLfloat *)(p + 16);
        if (dim == 2) glUniformMatrix2fv(loc, (GLsizei)cnt, (GLboolean)tr, v);
        else if (dim == 3) glUniformMatrix3fv(loc, (GLsizei)cnt, (GLboolean)tr, v);
        else if (dim == 4) glUniformMatrix4fv(loc, (GLsizei)cnt, (GLboolean)tr, v);
        return 0;
    }
    case OP_GL_ATTRIB_ENABLE:
        if (u32_at(p, 4)) glEnableVertexAttribArray(u32_at(p, 0));
        else glDisableVertexAttribArray(u32_at(p, 0));
        return 0;
    case OP_GL_ATTRIB_PTR:
        glVertexAttribPointer(u32_at(p, 0), i32_at(p, 4), u32_at(p, 8), (GLboolean)u32_at(p, 12),
                              i32_at(p, 16), (const void *)(uintptr_t)u32_at(p, 20));
        return 0;
    case OP_GL_CLIENT_VBUF: {
        uint32_t idx = u32_at(p, 0);
        if (idx < MAX_ATTRS) {
            glBindBuffer(GL_ARRAY_BUFFER, c->client_vbo[idx]);
            glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(len - 20), p + 20, GL_STREAM_DRAW);
            glVertexAttribPointer(idx, i32_at(p, 4), u32_at(p, 8), (GLboolean)u32_at(p, 12), i32_at(p, 16), 0);
            glBindBuffer(GL_ARRAY_BUFFER, c->cur_vbo);
        }
        return 0;
    }
    case OP_GL_VERTEX_ATTRIB_F:
        glVertexAttrib4f(u32_at(p, 0), f32_at(p, 4), f32_at(p, 8), f32_at(p, 12), f32_at(p, 16));
        return 0;
    case OP_GL_DRAW_ARRAYS:
        glDrawArrays(u32_at(p, 0), i32_at(p, 4), i32_at(p, 8)); return 0;
    case OP_GL_DRAW_ELEMENTS: {
        GLenum mode = u32_at(p, 0), type = u32_at(p, 8);
        GLsizei cnt = i32_at(p, 4);
        uint32_t has_inline = u32_at(p, 12), off = u32_at(p, 16);
        glDrawElements(mode, cnt, type, has_inline ? (const void *)(p + 20) : (const void *)(uintptr_t)off);
        return 0;
    }
    case OP_GL_READ_PIXELS: {
        GLint x = i32_at(p, 0), y = i32_at(p, 4); GLsizei w = i32_at(p, 8), h = i32_at(p, 12);
        GLenum fmt = u32_at(p, 16), typ = u32_at(p, 20);
        uint32_t sz = u32_at(p, 24);
        uint8_t *px = (uint8_t *)malloc(sz ? sz : 1);
        if (!px) return send_rep(c->fd, op, NULL, 0);
        glReadPixels(x, y, w, h, fmt, typ, px);
        int rc = send_rep(c->fd, op, px, sz);
        free(px); return rc;
    }
    default: return 1;
    }
}
