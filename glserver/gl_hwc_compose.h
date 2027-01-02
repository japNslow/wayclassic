#pragma once
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include "gl_state.h"

typedef struct { char magic[4]; uint32_t version, width, height, stride, format, frame_seq, flags; } wc_host_fb_hdr_t;

static pthread_mutex_t g_hwc_mu = PTHREAD_MUTEX_INITIALIZER;
static char g_hwc_fb_path[512];
static uint8_t *g_hwc_fb = NULL;
static uint8_t *g_hwc_back = NULL;
static size_t g_hwc_back_sz = 0;

static uint8_t *hwc_host_fb(void) {
    if (g_hwc_fb) return g_hwc_fb;
    if (!g_hwc_fb_path[0]) return NULL;
    int fd = open(g_hwc_fb_path, O_RDWR);
    if (fd < 0) return NULL;
    wc_host_fb_hdr_t hdr;
    if (read(fd, &hdr, sizeof(hdr)) != (ssize_t)sizeof(hdr) || memcmp(hdr.magic, "WCFB", 4) != 0) {
        close(fd); return NULL;
    }
    size_t len = sizeof(wc_host_fb_hdr_t) + (size_t)hdr.stride * (size_t)hdr.height;
    uint8_t *m = (uint8_t *)mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (m != MAP_FAILED) g_hwc_fb = m;
    return g_hwc_fb;
}

static inline uint32_t hwc_blend_px(uint32_t dp, uint32_t r, uint32_t g, uint32_t b, uint32_t a, uint32_t pa, uint32_t mode) {
    uint32_t dr = dp & 255u, dg = (dp >> 8) & 255u, db = (dp >> 16) & 255u;
    if (mode == 0x0105) { /* PREMULT */
        if (pa < 255u) {
            r = (r * pa + 127u) / 255u; g = (g * pa + 127u) / 255u;
            b = (b * pa + 127u) / 255u; a = (a * pa + 127u) / 255u;
        }
        uint32_t ia = 255u - a;
        r += (dr * ia + 127u) / 255u; g += (dg * ia + 127u) / 255u; b += (db * ia + 127u) / 255u;
        if (r > 255u) r = 255u;
        if (g > 255u) g = 255u;
        if (b > 255u) b = 255u;
        return r | (g << 8) | (b << 16) | 0xFF000000u;
    }
    uint32_t ea = (pa < 255u) ? ((a * pa + 127u) / 255u) : a;
    if (ea == 0u) return dp;
    if (ea >= 255u) return r | (g << 8) | (b << 16) | 0xFF000000u;
    uint32_t ia = 255u - ea;
    r = (r * ea + dr * ia + 127u) / 255u;
    g = (g * ea + dg * ia + 127u) / 255u;
    b = (b * ea + db * ia + 127u) / 255u;
    return r | (g << 8) | (b << 16) | 0xFF000000u;
}

static void hwc_host_blit_rect(uint8_t *dst, uint32_t dw, uint32_t dh, const uint8_t *src,
                               const wc_hwc_layer_wire_t *l, int x0, int y0, int x1, int y1) {
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > (int)dw) x1 = (int)dw;
    if (y1 > (int)dh) y1 = (int)dh;
    if (x1 <= x0 || y1 <= y0 || !l->width || !l->height || !l->plane_alpha) return;
    int sx0 = l->sx0, sy0 = l->sy0, sw = l->sx1 - sx0, sh = l->sy1 - sy0;
    if (sw <= 0 || sh <= 0) { sx0 = 0; sy0 = 0; sw = (int)l->width; sh = (int)l->height; }
    int bw = l->dx1 - l->dx0, bh = l->dy1 - l->dy0;
    if (bw <= 0 || bh <= 0) return;
    uint32_t pa = l->plane_alpha;
    int opaque_src = (l->format == 2 || l->format == 4);
    int blend = (l->blending == 0x0105 || l->blending == 0x0405 || pa < 255u);
    uint32_t bmode = (l->blending == 0x0105 && !opaque_src) ? 0x0105u : 0x0405u;
    if (l->transform == 0 && sw == bw && sh == bh && (l->format == 1 || l->format == 2)) {
        size_t cw = (size_t)(x1 - x0);
        int ox = sx0 + (x0 - l->dx0), oy = sy0 + (y0 - l->dy0);
        for (int y = y0; y < y1; y++, oy++) {
            if (oy < 0 || oy >= (int)l->height) continue;
            const uint32_t *s32 = (const uint32_t *)(src + ((size_t)oy * l->stride + (size_t)ox) * 4);
            uint32_t *d32 = (uint32_t *)(dst + ((size_t)y * dw + (size_t)x0) * 4);
            if (!blend || (opaque_src && pa == 255u)) { memcpy(d32, s32, cw * 4); continue; }
            for (size_t i = 0; i < cw; i++) {
                uint32_t px = s32[i], a = opaque_src ? 255u : (px >> 24);
                if (a == 0u) continue;
                if (a == 255u && pa == 255u) { d32[i] = px | 0xFF000000u; continue; }
                d32[i] = hwc_blend_px(d32[i], px & 255u, (px >> 8) & 255u, (px >> 16) & 255u, a, pa, bmode);
            }
        }
        return;
    }
    int rot = (l->transform & 4) != 0, fh = (l->transform & 1) != 0, fv = (l->transform & 2) != 0;
    int esw = rot ? sh : sw, esh = rot ? sw : sh;
    uint32_t xstep = (uint32_t)(((uint64_t)esw << 16) / (uint32_t)bw);
    uint32_t ystep = (uint32_t)(((uint64_t)esh << 16) / (uint32_t)bh);
    for (int y = y0; y < y1; y++) {
        uint32_t dy = (uint32_t)(y - l->dy0);
        int ty = (int)((dy * ystep) >> 16);
        if (fv) ty = esh - 1 - ty;
        uint32_t *d32 = (uint32_t *)(dst + (size_t)y * dw * 4);
        uint32_t fx = (uint32_t)(x0 - l->dx0) * xstep;
        for (int x = x0; x < x1; x++, fx += xstep) {
            int tx = (int)(fx >> 16);
            if (fh) tx = esw - 1 - tx;
            int sx = sx0 + (rot ? ty : tx), sy = sy0 + (rot ? (sh - 1 - tx) : ty);
            if ((unsigned)sx >= l->width || (unsigned)sy >= l->height) continue;
            uint32_t r, g, b, a = 255u;
            if (l->format == 4) {
                uint16_t p16 = ((const uint16_t *)src)[(size_t)sy * l->stride + (size_t)sx];
                r = ((p16 >> 11) & 31u) << 3; g = ((p16 >> 5) & 63u) << 2; b = (p16 & 31u) << 3;
            } else {
                uint32_t px = ((const uint32_t *)src)[(size_t)sy * l->stride + (size_t)sx];
                if (l->format == 5) { b = px & 255u; g = (px >> 8) & 255u; r = (px >> 16) & 255u; a = px >> 24; }
                else { r = px & 255u; g = (px >> 8) & 255u; b = (px >> 16) & 255u; a = opaque_src ? 255u : (px >> 24); }
            }
            if (!blend || (a == 255u && pa == 255u)) d32[x] = r | (g << 8) | (b << 16) | 0xFF000000u;
            else if (a) d32[x] = hwc_blend_px(d32[x], r, g, b, a, pa, bmode);
        }
    }
}

static int handle_hwc_compose(gl_client_t *c, const uint8_t *p, uint32_t len, int *fds, int nfds) {
    int32_t ok = 0;
    if (len >= 4) {
        uint32_t nlayers = 0; memcpy(&nlayers, p, 4);
        size_t need = 4 + (size_t)nlayers * sizeof(wc_hwc_layer_wire_t);
        pthread_mutex_lock(&g_hwc_mu);
        uint8_t *fb = hwc_host_fb();
        if (fb && nlayers <= (uint32_t)nfds && need <= len) {
            wc_host_fb_hdr_t *hdr = (wc_host_fb_hdr_t *)fb;
            uint8_t *pix = fb + sizeof(wc_host_fb_hdr_t);
            size_t fb_sz = (size_t)hdr->stride * (size_t)hdr->height;
            if (g_hwc_back_sz < fb_sz) {
                uint8_t *nb = (uint8_t *)realloc(g_hwc_back, fb_sz);
                if (nb) { g_hwc_back = nb; g_hwc_back_sz = fb_sz; }
            }
            uint8_t *target = g_hwc_back ? g_hwc_back : pix;
            const wc_hwc_layer_wire_t *ls = (const wc_hwc_layer_wire_t *)(p + 4);
            const wc_hwc_rect_t *rects = (const wc_hwc_rect_t *)(p + need);
            uint32_t max_rects = (uint32_t)((len - need) / sizeof(wc_hwc_rect_t));
            int clear = 1;
            if (nlayers > 0 && ls[0].dx0 <= 0 && ls[0].dy0 <= 0 && ls[0].dx1 >= (int)hdr->width &&
                ls[0].dy1 >= (int)hdr->height && ls[0].plane_alpha == 255 &&
                ls[0].blending != 0x0105 && ls[0].blending != 0x0405) clear = 0;
            if (clear) memset(target, 0, fb_sz);
            for (uint32_t i = 0; i < nlayers; i++) {
                const wc_hwc_layer_wire_t *l = &ls[i];
                if (fds[i] < 0 || !l->size) continue;
                uint8_t *src = (uint8_t *)mmap(NULL, l->size, PROT_READ, MAP_SHARED, fds[i], 0);
                if (src == MAP_FAILED) continue;
                if (l->num_rects > 0 && l->rect_off + l->num_rects <= max_rects) {
                    for (uint32_t r = 0; r < l->num_rects; r++) {
                        const wc_hwc_rect_t *rc = &rects[l->rect_off + r];
                        int x0 = rc->left > l->dx0 ? rc->left : l->dx0;
                        int y0 = rc->top > l->dy0 ? rc->top : l->dy0;
                        int x1 = rc->right < l->dx1 ? rc->right : l->dx1;
                        int y1 = rc->bottom < l->dy1 ? rc->bottom : l->dy1;
                        hwc_host_blit_rect(target, hdr->width, hdr->height, src, l, x0, y0, x1, y1);
                    }
                } else {
                    hwc_host_blit_rect(target, hdr->width, hdr->height, src, l, l->dx0, l->dy0, l->dx1, l->dy1);
                }
                munmap(src, l->size);
            }
            if (target != pix) memcpy(pix, target, fb_sz);
            __atomic_fetch_add(&hdr->frame_seq, 1, __ATOMIC_RELEASE);
            ok = 1;
        }
        pthread_mutex_unlock(&g_hwc_mu);
    }
    for (int i = 0; i < nfds; i++) if (fds[i] >= 0) close(fds[i]);
    return send_i32(c->fd, OP_HWC_COMPOSE, ok);
}
