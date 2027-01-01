#define _GNU_SOURCE
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#include "gl_egl_ops.h"
#include "gl_exec_draw.h"

static void *client_thread(void *arg) {
    gl_client_t *c = (gl_client_t *)calloc(1, sizeof(*c));
    c->fd = (int)(intptr_t)arg;
    c->dpy = EGL_NO_DISPLAY; c->ctx = EGL_NO_CONTEXT;
    size_t cap = 65536;
    uint8_t *buf = (uint8_t *)malloc(cap);
    wc_gl_hdr_t h;
    int rx_fd = -1;
    while (rd_hdr_fd(c->fd, &h, &rx_fd) == 0) {
        if (h.len > 64 * 1024 * 1024) { if (rx_fd >= 0) close(rx_fd); break; }
        if (h.len > cap) { uint8_t *nb = (uint8_t *)realloc(buf, h.len); if (!nb) { if (rx_fd >= 0) close(rx_fd); break; } buf = nb; cap = h.len; }
        if (h.len && rd_all(c->fd, buf, h.len) < 0) { if (rx_fd >= 0) close(rx_fd); break; }
        int rc = (h.op < 16) ? handle_egl_op(c, h.op, buf, h.len, rx_fd) : 1;
        if (h.op >= 16 && rx_fd >= 0) close(rx_fd);
        rx_fd = -1;
        if (rc == 1) rc = handle_gl_shaders(c, h.op, buf, h.len);
        if (rc == 1) rc = handle_gl_objs(c, h.op, buf, h.len);
        if (rc == 1) rc = handle_gl_state(c, h.op, buf, h.len);
        if (rc == 1) rc = handle_gl_draw(c, h.op, buf, h.len);
        if (rc < 0) break;
    }
    if (c->dpy != EGL_NO_DISPLAY) {
        for (int i = 0; i < MAX_SURFS; i++) if (c->surfs[i].id) surf_destroy(c, c->surfs[i].id);
        if (c->ctx != EGL_NO_CONTEXT) {
            glDeleteBuffers(MAX_ATTRS, c->client_vbo);
            eglMakeCurrent(c->dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
            eglDestroyContext(c->dpy, c->ctx);
        }
        eglTerminate(c->dpy);
    }
    free(c->swap_buf); free(buf); close(c->fd); free(c);
    return NULL;
}

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: wayclassic-gl <sock-path>\n"); return 2; }
    signal(SIGPIPE, SIG_IGN);
    const char *path = argv[1];
    unlink(path);
    int srv = socket(AF_UNIX, SOCK_STREAM, 0);
    if (srv < 0) { perror("socket"); return 1; }
    struct sockaddr_un sa; memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX; strncpy(sa.sun_path, path, sizeof(sa.sun_path) - 1);
    if (bind(srv, (struct sockaddr *)&sa, sizeof(sa)) < 0 || listen(srv, 64) < 0) { perror("bind/listen"); return 1; }
    chmod(path, 0666);
    fprintf(stderr, "wayclassic-gl: listening on %s (GLES 2.0 Mesa bridge)\n", path);
    for (;;) {
        int cfd = accept(srv, NULL, NULL);
        if (cfd < 0) continue;
        pthread_t th; pthread_attr_t a; pthread_attr_init(&a); pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
        if (pthread_create(&th, &a, client_thread, (void *)(intptr_t)cfd) != 0) close(cfd);
        pthread_attr_destroy(&a);
    }
}
