#pragma once
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include "gl_client.h"

#define WC_GB_MAGIC 0x57434742U
#define ANW_MAGIC   0x5f776e64 /* '_wnd' */

typedef struct {
    int magic, version, reserved[4];
    void (*incRef)(void *); void (*decRef)(void *);
} wc_anb_common_t;

typedef struct {
    wc_anb_common_t common;
    int width, height, stride, format, usage;
    void *reserved[2];
    const void *handle;
} wc_anb_t;

typedef struct wc_anw {
    wc_anb_common_t common;
    uint32_t flags; int minSwap, maxSwap; float xdpi, ydpi;
    intptr_t oem[4];
    int (*setSwapInterval)(struct wc_anw *, int);
    int (*dequeueBuffer_old)(struct wc_anw *, wc_anb_t **);
    int (*lockBuffer_old)(struct wc_anw *, wc_anb_t *);
    int (*queueBuffer_old)(struct wc_anw *, wc_anb_t *);
    int (*query)(const struct wc_anw *, int, int *);
    int (*perform)(struct wc_anw *, int, ...);
    int (*cancelBuffer_old)(struct wc_anw *, wc_anb_t *);
    int (*dequeueBuffer)(struct wc_anw *, wc_anb_t **, int *);
    int (*queueBuffer)(struct wc_anw *, wc_anb_t *, int);
    int (*cancelBuffer)(struct wc_anw *, wc_anb_t *, int);
} wc_anw_t;

typedef struct { int version, numFds, numInts, fd; uint32_t magic, flags, size, offset, w, h, stride, fmt, pid; uintptr_t base; } wc_gb_t;

static void wc_anw_dims(void *win, uint32_t *w, uint32_t *h) {
    *w = 720; *h = 1280;
    wc_anw_t *aw = (wc_anw_t *)win;
    if (!aw || aw->common.magic != ANW_MAGIC || !aw->query) return;
    int qw = 0, qh = 0;
    if (aw->query(aw, 0, &qw) == 0 && qw > 0) *w = (uint32_t)qw;
    else if (aw->query(aw, 6, &qw) == 0 && qw > 0) *w = (uint32_t)qw;
    if (aw->query(aw, 1, &qh) == 0 && qh > 0) *h = (uint32_t)qh;
    else if (aw->query(aw, 7, &qh) == 0 && qh > 0) *h = (uint32_t)qh;
}

static int wc_anw_swap(void *win, uint32_t surf_id, uint32_t *pw, uint32_t *ph) {
    wc_anw_t *aw = (wc_anw_t *)win;
    if (!aw || aw->common.magic != ANW_MAGIC || !aw->dequeueBuffer || !aw->queueBuffer) return 1;
    wc_anb_t *buf = NULL; int fence = -1;
    if (aw->dequeueBuffer(aw, &buf, &fence) != 0 || !buf) return 0;
    if (fence >= 0) close(fence);
    uint32_t w = *pw, h = *ph;
    const wc_gb_t *gb = (const wc_gb_t *)buf->handle;
    size_t sz = (size_t)w * h * 4;
    uint8_t *tmp = (uint8_t *)malloc(sz);
    uint32_t got = 0;
    if (tmp && wc_gl_call(OP_EGL_SWAP_READ, &surf_id, 4, tmp, (uint32_t)sz, &got) == 0 && gb && gb->magic == WC_GB_MAGIC) {
        uint8_t *dst = (uint8_t *)mmap(NULL, gb->size, PROT_READ | PROT_WRITE, MAP_SHARED, gb->fd, 0);
        if (dst != MAP_FAILED) {
            uint32_t ch = h < gb->h ? h : gb->h, cw = w < gb->w ? w : gb->w;
            for (uint32_t y = 0; y < ch; y++) {
                memcpy(dst + (size_t)y * gb->stride * 4, tmp + (size_t)(h - 1 - y) * w * 4, cw * 4);
            }
            munmap(dst, gb->size);
        }
    }
    free(tmp);
    if (buf->width > 0 && buf->height > 0 && ((uint32_t)buf->width != w || (uint32_t)buf->height != h)) {
        *pw = (uint32_t)buf->width; *ph = (uint32_t)buf->height;
        uint32_t rreq[3] = { surf_id, *pw, *ph };
        wc_gl_emit(OP_EGL_RESIZE_SURF, rreq, 12);
    }
    aw->queueBuffer(aw, buf, -1);
    return 1;
}
