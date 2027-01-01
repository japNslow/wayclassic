#pragma once
#include <dlfcn.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include "../glserver/glproto.h"

#define WC_GL_OUT_CAP 65536

typedef struct {
    int fd;
    uint32_t cur_surf, cur_vbo, cur_ibo, pack_align, unpack_align;
    uint8_t out[WC_GL_OUT_CAP];
    size_t out_len;
} wc_gl_tls_t;

#ifdef WC_EGL_HOST_TLS
static __thread wc_gl_tls_t g_tls = { .fd = -1, .pack_align = 4, .unpack_align = 4 };
__attribute__((visibility("default"))) wc_gl_tls_t *wc_gl_get_tls(void) { return &g_tls; }
#else
static wc_gl_tls_t *(*g_tls_fn)(void) = NULL;
static __thread wc_gl_tls_t g_fallback_tls = { .fd = -1, .pack_align = 4, .unpack_align = 4 };
static wc_gl_tls_t *wc_gl_get_tls(void) {
    if (!g_tls_fn) {
        void *h = dlopen("libEGL_wayclassic.so", RTLD_LAZY | RTLD_NOLOAD);
        if (!h) h = dlopen("/system/lib/egl/libEGL_wayclassic.so", RTLD_LAZY);
        if (!h) h = dlopen("/system/lib64/egl/libEGL_wayclassic.so", RTLD_LAZY);
        if (h) g_tls_fn = (wc_gl_tls_t *(*)(void))dlsym(h, "wc_gl_get_tls");
    }
    return g_tls_fn ? g_tls_fn() : &g_fallback_tls;
}
#endif

static int wc_gl_wr(int fd, const void *p, size_t n) {
    const uint8_t *b = (const uint8_t *)p;
    while (n > 0) { ssize_t r = write(fd, b, n); if (r <= 0) return -1; b += r; n -= (size_t)r; }
    return 0;
}
static int wc_gl_rd(int fd, void *p, size_t n) {
    uint8_t *b = (uint8_t *)p;
    while (n > 0) { ssize_t r = read(fd, b, n); if (r <= 0) return -1; b += r; n -= (size_t)r; }
    return 0;
}
static int wc_gl_conn(wc_gl_tls_t *t) {
    if (t->fd >= 0) return t->fd;
    int s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (s < 0) return -1;
    struct sockaddr_un sa; memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX; strncpy(sa.sun_path, WC_GL_SOCK_GUEST, sizeof(sa.sun_path) - 1);
    if (connect(s, (struct sockaddr *)&sa, sizeof(sa)) < 0) { close(s); return -1; }
    t->fd = s; return s;
}
static void wc_gl_flush(wc_gl_tls_t *t) {
    if (t->out_len == 0) return;
    if (wc_gl_conn(t) >= 0) (void)wc_gl_wr(t->fd, t->out, t->out_len);
    t->out_len = 0;
}
static void wc_gl_emit(uint16_t op, const void *p, uint32_t len) {
    wc_gl_tls_t *t = wc_gl_get_tls();
    if (wc_gl_conn(t) < 0) return;
    wc_gl_hdr_t h = { op, 0, len };
    if (sizeof(h) + len > WC_GL_OUT_CAP) {
        wc_gl_flush(t); wc_gl_wr(t->fd, &h, sizeof(h)); if (len) wc_gl_wr(t->fd, p, len); return;
    }
    if (t->out_len + sizeof(h) + len > WC_GL_OUT_CAP) wc_gl_flush(t);
    memcpy(t->out + t->out_len, &h, sizeof(h)); t->out_len += sizeof(h);
    if (len) { memcpy(t->out + t->out_len, p, len); t->out_len += len; }
}
static int wc_gl_call(uint16_t op, const void *req, uint32_t rlen, void *rep, uint32_t max_rep, uint32_t *got) {
    wc_gl_tls_t *t = wc_gl_get_tls();
    wc_gl_emit(op, req, rlen); wc_gl_flush(t);
    if (t->fd < 0) return -1;
    wc_gl_hdr_t h;
    if (wc_gl_rd(t->fd, &h, sizeof(h)) < 0) { close(t->fd); t->fd = -1; return -1; }
    uint32_t take = h.len < max_rep ? h.len : max_rep;
    if (take && wc_gl_rd(t->fd, rep, take) < 0) return -1;
    uint32_t rem = h.len - take;
    uint8_t sink[256];
    while (rem > 0) { uint32_t c = rem > sizeof(sink) ? sizeof(sink) : rem; if (wc_gl_rd(t->fd, sink, c) < 0) return -1; rem -= c; }
    if (got) *got = take;
    return 0;
}
static int wc_gl_call_fd(uint16_t op, const void *req, uint32_t rlen, int send_fd, void *rep, uint32_t max_rep) {
    wc_gl_tls_t *t = wc_gl_get_tls();
    wc_gl_flush(t);
    if (wc_gl_conn(t) < 0) return -1;
    wc_gl_hdr_t h = { op, 0, rlen };
    struct iovec iov[2] = { { &h, sizeof(h) }, { (void *)req, rlen } };
    char cbuf[CMSG_SPACE(sizeof(int))];
    memset(cbuf, 0, sizeof(cbuf));
    struct msghdr mh; memset(&mh, 0, sizeof(mh));
    mh.msg_iov = iov; mh.msg_iovlen = rlen ? 2 : 1;
    if (send_fd >= 0) {
        mh.msg_control = cbuf; mh.msg_controllen = sizeof(cbuf);
        struct cmsghdr *cm = CMSG_FIRSTHDR(&mh);
        cm->cmsg_level = SOL_SOCKET; cm->cmsg_type = SCM_RIGHTS; cm->cmsg_len = CMSG_LEN(sizeof(int));
        memcpy(CMSG_DATA(cm), &send_fd, sizeof(int));
    }
    if (sendmsg(t->fd, &mh, MSG_NOSIGNAL) <= 0) { close(t->fd); t->fd = -1; return -1; }
    wc_gl_hdr_t rh;
    if (wc_gl_rd(t->fd, &rh, sizeof(rh)) < 0) { close(t->fd); t->fd = -1; return -1; }
    uint32_t take = rh.len < max_rep ? rh.len : max_rep;
    if (take && wc_gl_rd(t->fd, rep, take) < 0) return -1;
    return 0;
}
