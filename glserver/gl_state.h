#pragma once
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <unistd.h>
#include "glproto.h"

#define MAX_SURFS 32
#define MAX_ATTRS 16
#define MAX_RX_FDS 24

typedef struct { uint32_t id, w, h, vp_init; GLuint fbo, color_tex, ds_rb; } gl_surf_t;
typedef struct {
    int fd;
    EGLDisplay dpy;
    EGLConfig cfg;
    EGLContext ctx;
    gl_surf_t surfs[MAX_SURFS];
    uint32_t next_surf, cur_surf;
    GLuint cur_vbo, cur_fbo, guest_fbo, client_vbo[MAX_ATTRS];
    uint8_t *swap_buf;
    size_t swap_cap;
} gl_client_t;

static int rd_hdr_fds(int fd, wc_gl_hdr_t *h, int *out_fds, int max_fds, int *out_nfds) {
    *out_nfds = 0;
    uint8_t *p = (uint8_t *)h;
    size_t got = 0;
    while (got < sizeof(*h)) {
        struct iovec iov = { p + got, sizeof(*h) - got };
        char cbuf[CMSG_SPACE(sizeof(int) * MAX_RX_FDS)];
        struct msghdr mh; memset(&mh, 0, sizeof(mh));
        mh.msg_iov = &iov; mh.msg_iovlen = 1;
        mh.msg_control = cbuf; mh.msg_controllen = sizeof(cbuf);
        ssize_t r = recvmsg(fd, &mh, 0);
        if (r <= 0) return -1;
        for (struct cmsghdr *cm = CMSG_FIRSTHDR(&mh); cm; cm = CMSG_NXTHDR(&mh, cm)) {
            if (cm->cmsg_level == SOL_SOCKET && cm->cmsg_type == SCM_RIGHTS) {
                int n = (int)((cm->cmsg_len - CMSG_LEN(0)) / sizeof(int));
                const int *rfds = (const int *)CMSG_DATA(cm);
                for (int i = 0; i < n; i++) {
                    if (*out_nfds < max_fds) out_fds[(*out_nfds)++] = rfds[i];
                    else close(rfds[i]);
                }
            }
        }
        got += (size_t)r;
    }
    return 0;
}

static int rd_all(int fd, void *buf, size_t n) {
    uint8_t *p = (uint8_t *)buf;
    while (n > 0) { ssize_t r = read(fd, p, n); if (r <= 0) return -1; p += r; n -= (size_t)r; }
    return 0;
}
static int wr_all(int fd, const void *buf, size_t n) {
    const uint8_t *p = (const uint8_t *)buf;
    while (n > 0) { ssize_t r = write(fd, p, n); if (r <= 0) return -1; p += r; n -= (size_t)r; }
    return 0;
}
static int send_rep(int fd, uint16_t op, const void *data, uint32_t len) {
    wc_gl_hdr_t h = { op, 1, len };
    if (wr_all(fd, &h, sizeof(h)) < 0) return -1;
    return len ? wr_all(fd, data, len) : 0;
}
static int send_i32(int fd, uint16_t op, int32_t v) { return send_rep(fd, op, &v, 4); }

static gl_surf_t *find_surf(gl_client_t *c, uint32_t id) {
    for (int i = 0; i < MAX_SURFS; i++) if (c->surfs[i].id == id && id) return &c->surfs[i];
    return NULL;
}
static uint32_t surf_create(gl_client_t *c, uint32_t w, uint32_t h) {
    if (!w) w = 1;
    if (!h) h = 1;
    for (int i = 0; i < MAX_SURFS; i++) {
        if (c->surfs[i].id == 0) {
            gl_surf_t *s = &c->surfs[i];
            s->id = ++c->next_surf; s->w = w; s->h = h; s->vp_init = 0;
            GLint pt = 0, prb = 0;
            glGetIntegerv(GL_TEXTURE_BINDING_2D, &pt);
            glGetIntegerv(GL_RENDERBUFFER_BINDING, &prb);
            glGenFramebuffers(1, &s->fbo); glGenTextures(1, &s->color_tex); glGenRenderbuffers(1, &s->ds_rb);
            glBindTexture(GL_TEXTURE_2D, s->color_tex);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, (GLsizei)w, (GLsizei)h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glBindRenderbuffer(GL_RENDERBUFFER, s->ds_rb);
            glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8_OES, (GLsizei)w, (GLsizei)h);
            glBindFramebuffer(GL_FRAMEBUFFER, s->fbo);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s->color_tex, 0);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, s->ds_rb);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, GL_RENDERBUFFER, s->ds_rb);
            glBindTexture(GL_TEXTURE_2D, (GLuint)pt);
            glBindRenderbuffer(GL_RENDERBUFFER, (GLuint)prb);
            glBindFramebuffer(GL_FRAMEBUFFER, c->cur_fbo);
            return s->id;
        }
    }
    return 0;
}
