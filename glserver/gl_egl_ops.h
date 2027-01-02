#pragma once
#include <stdio.h>
#include "gl_state.h"

#ifndef EGL_PLATFORM_DEVICE_EXT
#define EGL_PLATFORM_DEVICE_EXT 0x313F
#endif
#ifndef EGL_DRM_RENDER_NODE_FILE_EXT
#define EGL_DRM_RENDER_NODE_FILE_EXT 0x3377
#endif

static int drm_node_is_non_nvidia(const char *node) {
    if (!node) return 0;
    const char *base = strrchr(node, '/');
    base = base ? base + 1 : node;
    char path[128], buf[32];
    snprintf(path, sizeof(path), "/sys/class/drm/%s/device/vendor", base);
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    int ok = (fgets(buf, sizeof(buf), f) != NULL && strstr(buf, "10de") == NULL);
    fclose(f);
    return ok;
}

static EGLDisplay pick_hw_egl_display(void) {
    PFNEGLQUERYDEVICESEXTPROC qdevs = (PFNEGLQUERYDEVICESEXTPROC)eglGetProcAddress("eglQueryDevicesEXT");
    PFNEGLQUERYDEVICESTRINGEXTPROC qstr = (PFNEGLQUERYDEVICESTRINGEXTPROC)eglGetProcAddress("eglQueryDeviceStringEXT");
    PFNEGLGETPLATFORMDISPLAYEXTPROC gp = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
    if (qdevs && qstr && gp) {
        EGLDeviceEXT devs[16];
        EGLint nd = 0;
        if (qdevs(16, devs, &nd) && nd > 0) {
            for (EGLint i = 0; i < nd; i++) {
                const char *node = qstr(devs[i], EGL_DRM_RENDER_NODE_FILE_EXT);
                if (drm_node_is_non_nvidia(node)) {
                    EGLDisplay d = gp(EGL_PLATFORM_DEVICE_EXT, devs[i], NULL);
                    if (d != EGL_NO_DISPLAY) return d;
                }
            }
        }
    }
    if (gp) {
        EGLDisplay d = gp(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL);
        if (d != EGL_NO_DISPLAY) return d;
    }
    return eglGetDisplay(EGL_DEFAULT_DISPLAY);
}

static int egl_init_client(gl_client_t *c) {
    if (c->dpy != EGL_NO_DISPLAY) return 0;
    c->dpy = pick_hw_egl_display();
    if (c->dpy == EGL_NO_DISPLAY || !eglInitialize(c->dpy, NULL, NULL)) return -1;
    eglBindAPI(EGL_OPENGL_ES_API);
    const EGLint ca[] = { EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
                          EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE };
    EGLint nc = 0;
    if (!eglChooseConfig(c->dpy, ca, &c->cfg, 1, &nc) || nc == 0) {
        const EGLint fb[] = { EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_NONE };
        if (!eglChooseConfig(c->dpy, fb, &c->cfg, 1, &nc) || nc == 0) return -1;
    }
    const EGLint xa[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
    c->ctx = eglCreateContext(c->dpy, c->cfg, EGL_NO_CONTEXT, xa);
    if (c->ctx == EGL_NO_CONTEXT) return -1;
    if (!eglMakeCurrent(c->dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, c->ctx)) return -1;
    glGenBuffers(MAX_ATTRS, c->client_vbo);
    static int logged = 0;
    if (!__atomic_exchange_n(&logged, 1, __ATOMIC_RELAXED)) {
        fprintf(stderr, "wayclassic-gl: active EGL renderer = %s (%s)\n",
                (const char *)glGetString(GL_RENDERER), (const char *)glGetString(GL_VENDOR));
    }
    return 0;
}

static void surf_destroy(gl_client_t *c, uint32_t id) {
    gl_surf_t *s = find_surf(c, id);
    if (!s) return;
    if (c->cur_surf == id) { c->cur_surf = 0; c->cur_fbo = 0; glBindFramebuffer(GL_FRAMEBUFFER, 0); }
    glDeleteFramebuffers(1, &s->fbo); glDeleteTextures(1, &s->color_tex); glDeleteRenderbuffers(1, &s->ds_rb);
    memset(s, 0, sizeof(*s));
}

static int handle_egl_op(gl_client_t *c, uint16_t op, const uint8_t *p, uint32_t len, int rx_fd) {
    if (op == OP_EGL_INIT) return send_i32(c->fd, op, egl_init_client(c) == 0 ? 1 : 0);
    if (op == OP_EGL_CREATE_CTX) return send_i32(c->fd, op, egl_init_client(c) == 0 ? 1 : 0);
    if (op == OP_EGL_DESTROY_CTX) return 0;
    if (op == OP_EGL_CREATE_SURF && len >= 8) {
        if (egl_init_client(c) < 0) return send_i32(c->fd, op, 0);
        uint32_t w, h; memcpy(&w, p, 4); memcpy(&h, p + 4, 4);
        return send_i32(c->fd, op, (int32_t)surf_create(c, w, h));
    }
    if (op == OP_EGL_DESTROY_SURF && len >= 4) {
        uint32_t id; memcpy(&id, p, 4); surf_destroy(c, id); return 0;
    }
    if (op == OP_EGL_RESIZE_SURF && len >= 12) {
        uint32_t id, w, h; memcpy(&id, p, 4); memcpy(&w, p + 4, 4); memcpy(&h, p + 8, 4);
        gl_surf_t *s = find_surf(c, id);
        if (s && w > 0 && h > 0 && (s->w != w || s->h != h)) {
            s->w = w; s->h = h;
            GLint prev_tex = 0, prev_rb = 0;
            glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev_tex);
            glGetIntegerv(GL_RENDERBUFFER_BINDING, &prev_rb);
            glBindTexture(GL_TEXTURE_2D, s->color_tex);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, (GLsizei)w, (GLsizei)h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
            glBindRenderbuffer(GL_RENDERBUFFER, s->ds_rb);
            glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8_OES, (GLsizei)w, (GLsizei)h);
            glBindTexture(GL_TEXTURE_2D, (GLuint)prev_tex);
            glBindRenderbuffer(GL_RENDERBUFFER, (GLuint)prev_rb);
        }
        return 0;
    }
    if (op == OP_EGL_MAKE_CURRENT && len >= 4) {
        uint32_t id; memcpy(&id, p, 4);
        gl_surf_t *s = find_surf(c, id);
        c->cur_surf = s ? s->id : 0;
        c->cur_fbo = s ? s->fbo : 0;
        c->guest_fbo = 0;
        glBindFramebuffer(GL_FRAMEBUFFER, c->cur_fbo);
        if (s && !s->vp_init) { glViewport(0, 0, (GLsizei)s->w, (GLsizei)s->h); s->vp_init = 1; }
        return send_i32(c->fd, op, 1);
    }
    if (op == OP_EGL_SWAP_FD && len >= 20) {
        uint32_t id, gbw, gbh, gbst, gbsz;
        memcpy(&id, p, 4); memcpy(&gbw, p + 4, 4); memcpy(&gbh, p + 8, 4); memcpy(&gbst, p + 12, 4); memcpy(&gbsz, p + 16, 4);
        gl_surf_t *s = find_surf(c, id);
        int32_t ok = 0;
        if (s && rx_fd >= 0 && gbsz > 0) {
            size_t sz = (size_t)s->w * s->h * 4;
            if (sz > c->swap_cap) {
                uint8_t *nb = (uint8_t *)realloc(c->swap_buf, sz);
                if (nb) { c->swap_buf = nb; c->swap_cap = sz; }
            }
            uint8_t *dst = (uint8_t *)mmap(NULL, gbsz, PROT_READ | PROT_WRITE, MAP_SHARED, rx_fd, 0);
            if (c->swap_buf && c->swap_cap >= sz && dst != MAP_FAILED) {
                GLint prev_fb = 0, prev_pa = 4;
                glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prev_fb);
                glGetIntegerv(GL_PACK_ALIGNMENT, &prev_pa);
                glBindFramebuffer(GL_FRAMEBUFFER, s->fbo);
                glPixelStorei(GL_PACK_ALIGNMENT, 4);
                glReadPixels(0, 0, (GLsizei)s->w, (GLsizei)s->h, GL_RGBA, GL_UNSIGNED_BYTE, c->swap_buf);
                glPixelStorei(GL_PACK_ALIGNMENT, prev_pa);
                glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)prev_fb);
                uint32_t ch = s->h < gbh ? s->h : gbh, cw = s->w < gbw ? s->w : gbw;
                if (cw < gbw || ch < gbh) memset(dst, 0, gbsz);
                for (uint32_t y = 0; y < ch; y++) {
                    memcpy(dst + (size_t)y * gbst * 4, c->swap_buf + (size_t)(s->h - 1 - y) * s->w * 4, cw * 4);
                }
                munmap(dst, gbsz);
                ok = 1;
            } else if (dst != MAP_FAILED) {
                munmap(dst, gbsz);
            }
        }
        if (rx_fd >= 0) close(rx_fd);
        return send_i32(c->fd, op, ok);
    }
    if (rx_fd >= 0) close(rx_fd);
    if (op == OP_EGL_SWAP_READ && len >= 4) {
        uint32_t id; memcpy(&id, p, 4);
        gl_surf_t *s = find_surf(c, id);
        if (!s) return send_rep(c->fd, op, NULL, 0);
        size_t sz = (size_t)s->w * s->h * 4;
        uint8_t *px = (uint8_t *)malloc(sz);
        if (!px) return send_rep(c->fd, op, NULL, 0);
        glBindFramebuffer(GL_FRAMEBUFFER, s->fbo);
        glPixelStorei(GL_PACK_ALIGNMENT, 4);
        glReadPixels(0, 0, (GLsizei)s->w, (GLsizei)s->h, GL_RGBA, GL_UNSIGNED_BYTE, px);
        glBindFramebuffer(GL_FRAMEBUFFER, c->cur_fbo);
        int rc = send_rep(c->fd, op, px, (uint32_t)sz);
        free(px);
        return rc;
    }
    return 0;
}
