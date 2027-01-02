#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include "../glserver/glproto.h"

#define HARDWARE_MODULE_TAG 0x484d4f44U
#define HARDWARE_DEVICE_TAG 0x48444556U
#define HWC_API_1_1         0x01010001U
#define HWC_API_1_2         0x01020001U
#define WC_HANDLE_MAGIC     0x57434742U
#define HWC_MAX_HOST_LAYERS 24

typedef struct { char magic[4]; uint32_t version, width, height, stride, format, frame_seq, flags; } wc_fb_hdr_t;
typedef struct { int version, numFds, numInts; int fd; uint32_t magic, flags, size, offset, width, height, stride, format, owner_pid; uintptr_t base; } wc_handle_t;
typedef struct hw_module hw_module_t;
typedef struct hw_device hw_device_t;
typedef struct { int (*open)(const hw_module_t *m, const char *id, hw_device_t **dev); } hw_module_methods_t;
struct hw_module { uint32_t tag; uint16_t module_api_version, hal_api_version; const char *id, *name, *author; hw_module_methods_t *methods; void *dso; unsigned long reserved[25]; };
struct hw_device { uint32_t tag, version; hw_module_t *module; unsigned long reserved[12]; int (*close)(hw_device_t *dev); };

typedef struct { int32_t left, top, right, bottom; } hwc_rect_t;
typedef struct {
    int32_t compositionType; uint32_t hints, flags; const void *handle; uint32_t transform; int32_t blending;
    hwc_rect_t sourceCrop, displayFrame; size_t numRects; const hwc_rect_t *rects;
    int acquireFenceFd, releaseFenceFd; uint8_t planeAlpha; uint8_t pad[23];
} hwc_layer_1_t;
typedef struct { int retireFenceFd; void *dpy; void *sur; uint32_t flags; size_t numHwLayers; hwc_layer_1_t hwLayers[1]; } hwc_display_contents_1_t;

static uint8_t *g_fb = NULL;
static uint32_t g_w = 720, g_h = 1280;
static uint8_t *hwc_fb(void) {
    if (g_fb) return g_fb;
    const char *p = getenv("WAYCLASSIC_FB");
    if (!p || !*p) p = "/dev/wc_run/fb0";
    int fd = open(p, O_RDWR);
    if (fd < 0) return NULL;
    wc_fb_hdr_t hdr;
    if (read(fd, &hdr, sizeof(hdr)) != (ssize_t)sizeof(hdr) || memcmp(hdr.magic, "WCFB", 4) != 0) { close(fd); return NULL; }
    g_w = hdr.width ? hdr.width : 720; g_h = hdr.height ? hdr.height : 1280;
    size_t len = sizeof(wc_fb_hdr_t) + (size_t)hdr.stride * (size_t)hdr.height;
    uint8_t *m = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (m != MAP_FAILED) g_fb = m;
    return g_fb;
}

static void hwc_blit_layer(uint8_t *dst, uint32_t dw, uint32_t dh, const hwc_layer_1_t *l) {
    wc_handle_t *wh = (wc_handle_t *)l->handle;
    if (!wh || wh->magic != WC_HANDLE_MAGIC) return;
    uint32_t pid = (uint32_t)getpid();
    if (!wh->base || wh->owner_pid != pid) {
        void *p = mmap(NULL, wh->size, PROT_READ, MAP_SHARED, wh->fd, 0);
        if (p == MAP_FAILED) return;
        wh->base = (uintptr_t)p; wh->owner_pid = pid;
    }
    int x0 = l->displayFrame.left < 0 ? 0 : l->displayFrame.left;
    int y0 = l->displayFrame.top < 0 ? 0 : l->displayFrame.top;
    int x1 = l->displayFrame.right > (int)dw ? (int)dw : l->displayFrame.right;
    int y1 = l->displayFrame.bottom > (int)dh ? (int)dh : l->displayFrame.bottom;
    if (x1 <= x0 || y1 <= y0 || !wh->width || !wh->height) return;
    int sx0 = l->sourceCrop.left, sy0 = l->sourceCrop.top;
    int sw = l->sourceCrop.right - sx0, sh = l->sourceCrop.bottom - sy0;
    if (sw <= 0 || sh <= 0) { sx0 = 0; sy0 = 0; sw = (int)wh->width; sh = (int)wh->height; }
    int bw = l->displayFrame.right - l->displayFrame.left, bh = l->displayFrame.bottom - l->displayFrame.top;
    if (bw <= 0 || bh <= 0) return;
    const uint8_t *src = (const uint8_t *)wh->base;
    int blend = (l->blending == 0x0105 || l->blending == 0x0405);
    int fast11 = (sw == bw && sh == bh && (wh->format == 1 || wh->format == 2));
    if (fast11) {
        size_t copy_w = (size_t)(x1 - x0);
        int ox = sx0 + (x0 - l->displayFrame.left), oy = sy0 + (y0 - l->displayFrame.top);
        for (int y = y0; y < y1; y++, oy++) {
            if (oy < 0 || oy >= (int)wh->height) continue;
            const uint8_t *srow = src + ((size_t)oy * wh->stride + (size_t)ox) * 4;
            uint8_t *drow = dst + ((size_t)y * dw + (size_t)x0) * 4;
            const uint32_t *s32 = (const uint32_t *)srow;
            uint32_t *d32 = (uint32_t *)drow;
            if (!blend || wh->format == 2) { memcpy(drow, srow, copy_w * 4); continue; }
            for (size_t i = 0; i < copy_w; i++) {
                uint32_t px = s32[i];
                uint32_t a = px >> 24;
                if (a == 0) continue;
                if (a == 255) { d32[i] = px; continue; }
                uint32_t dp = d32[i], ia = 256u - a;
                uint32_t sr = px & 255u, sg = (px >> 8) & 255u, sb = (px >> 16) & 255u;
                uint32_t dr = dp & 255u, dg = (dp >> 8) & 255u, db = (dp >> 16) & 255u;
                uint32_t r, g, b;
                if (l->blending == 0x0105) {
                    r = sr + ((dr * ia) >> 8); g = sg + ((dg * ia) >> 8); b = sb + ((db * ia) >> 8);
                    if (r > 255) r = 255; if (g > 255) g = 255; if (b > 255) b = 255;
                } else {
                    r = (sr * a + dr * ia) >> 8; g = (sg * a + dg * ia) >> 8; b = (sb * a + db * ia) >> 8;
                }
                d32[i] = r | (g << 8) | (b << 16) | 0xFF000000u;
            }
        }
        return;
    }
    for (int y = y0; y < y1; y++) {
        int sy = sy0 + (y - l->displayFrame.top) * sh / bh;
        if (sy < 0 || sy >= (int)wh->height) continue;
        uint8_t *drow = dst + (size_t)y * dw * 4;
        for (int x = x0; x < x1; x++) {
            int sx = sx0 + (x - l->displayFrame.left) * sw / bw;
            if (sx < 0 || sx >= (int)wh->width) continue;
            uint8_t r, g, b, a = 255;
            if (wh->format == 4) {
                uint16_t p = ((const uint16_t *)src)[(size_t)sy * wh->stride + (size_t)sx];
                r = (uint8_t)(((p >> 11) & 31) << 3); g = (uint8_t)(((p >> 5) & 63) << 2); b = (uint8_t)((p & 31) << 3);
            } else {
                const uint8_t *sp = src + ((size_t)sy * wh->stride + (size_t)sx) * 4;
                if (wh->format == 5) { b = sp[0]; g = sp[1]; r = sp[2]; a = sp[3]; }
                else { r = sp[0]; g = sp[1]; b = sp[2]; a = (wh->format == 2) ? 255 : sp[3]; }
            }
            uint8_t *dp = drow + (size_t)x * 4;
            if (blend && a < 255) {
                if (a == 0) continue;
                uint32_t ia = 256u - a;
                if (l->blending == 0x0105) {
                    dp[0] = (uint8_t)(r + ((dp[0] * ia) >> 8)); dp[1] = (uint8_t)(g + ((dp[1] * ia) >> 8)); dp[2] = (uint8_t)(b + ((dp[2] * ia) >> 8));
                } else {
                    dp[0] = (uint8_t)((r * a + dp[0] * ia) >> 8); dp[1] = (uint8_t)((g * a + dp[1] * ia) >> 8); dp[2] = (uint8_t)((b * a + dp[2] * ia) >> 8);
                }
                dp[3] = 255;
            } else { dp[0] = r; dp[1] = g; dp[2] = b; dp[3] = 255; }
        }
    }
}

typedef struct {
    void (*invalidate)(const void *procs);
    void (*vsync)(const void *procs, int disp, int64_t ts);
    void (*hotplug)(const void *procs, int disp, int connected);
} hwc_procs_t;

typedef struct hwc_composer_device_1 {
    hw_device_t common;
    int (*prepare)(struct hwc_composer_device_1 *d, size_t n, hwc_display_contents_1_t **displays);
    int (*set)(struct hwc_composer_device_1 *d, size_t n, hwc_display_contents_1_t **displays);
    int (*eventControl)(struct hwc_composer_device_1 *d, int disp, int event, int enabled);
    int (*blank)(struct hwc_composer_device_1 *d, int disp, int blank);
    int (*query)(struct hwc_composer_device_1 *d, int what, int *value);
    void (*registerProcs)(struct hwc_composer_device_1 *d, const hwc_procs_t *procs);
    void (*dump)(struct hwc_composer_device_1 *d, char *buff, int buff_len);
    int (*getDisplayConfigs)(struct hwc_composer_device_1 *d, int disp, uint32_t *configs, size_t *num);
    int (*getDisplayAttributes)(struct hwc_composer_device_1 *d, int disp, uint32_t cfg, const uint32_t *attrs, int32_t *vals);
    void *reserved[4];
} hwc_composer_device_1_t;

static int hwc_prepare(hwc_composer_device_1_t *d, size_t n, hwc_display_contents_1_t **displays) {
    (void)d;
    if (n > 0 && displays && displays[0]) {
        hwc_display_contents_1_t *dc = displays[0];
        for (size_t i = 0; i < dc->numHwLayers; i++) {
            if (dc->hwLayers[i].compositionType != 3) dc->hwLayers[i].compositionType = 1; /* HWC_OVERLAY */
        }
    }
    return 0;
}
static uint8_t *g_backbuf = NULL;
static size_t g_backbuf_sz = 0;
static int g_hwc_gl_fd = -1;
static int g_hwc_api = 19;

static int hwc_gl_conn(void) {
    if (g_hwc_gl_fd >= 0) return g_hwc_gl_fd;
    int s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (s < 0) return -1;
    struct sockaddr_un sa; memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX; strncpy(sa.sun_path, WC_GL_SOCK_GUEST, sizeof(sa.sun_path) - 1);
    if (connect(s, (struct sockaddr *)&sa, sizeof(sa)) < 0) { close(s); return -1; }
    g_hwc_gl_fd = s;
    return s;
}

static int hwc_rd_all(int fd, void *p, size_t n) {
    uint8_t *b = (uint8_t *)p;
    while (n > 0) { ssize_t r = read(fd, b, n); if (r <= 0) return -1; b += r; n -= (size_t)r; }
    return 0;
}

static int hwc_compose_host(hwc_display_contents_1_t *dc) {
    int fd = hwc_gl_conn();
    if (fd < 0) return 0;
    wc_hwc_layer_wire_t wl[HWC_MAX_HOST_LAYERS];
    wc_hwc_rect_t wr[HWC_MAX_HOST_LAYERS * 8];
    int fds[HWC_MAX_HOST_LAYERS];
    uint32_t nl = 0, nr = 0;
    for (size_t i = 0; i < dc->numHwLayers && nl < HWC_MAX_HOST_LAYERS; i++) {
        hwc_layer_1_t *l = &dc->hwLayers[i];
        if (l->compositionType != 1 || (l->flags & 1) || !l->handle) continue;
        const wc_handle_t *wh = (const wc_handle_t *)l->handle;
        if (wh->magic != WC_HANDLE_MAGIC || wh->fd < 0) continue;
        wc_hwc_layer_wire_t *w = &wl[nl];
        w->width = wh->width; w->height = wh->height; w->stride = wh->stride;
        w->format = wh->format; w->size = wh->size;
        w->transform = l->transform; w->blending = (uint32_t)l->blending;
        w->plane_alpha = (g_hwc_api >= 19) ? l->planeAlpha : 255;
        w->pad[0] = w->pad[1] = w->pad[2] = 0;
        w->sx0 = l->sourceCrop.left; w->sy0 = l->sourceCrop.top;
        w->sx1 = l->sourceCrop.right; w->sy1 = l->sourceCrop.bottom;
        w->dx0 = l->displayFrame.left; w->dy0 = l->displayFrame.top;
        w->dx1 = l->displayFrame.right; w->dy1 = l->displayFrame.bottom;
        w->rect_off = nr; w->num_rects = 0;
        if (l->rects && l->numRects > 0 && l->numRects <= 8 && nr + l->numRects <= HWC_MAX_HOST_LAYERS * 8) {
            for (size_t r = 0; r < l->numRects; r++) {
                wr[nr].left = l->rects[r].left; wr[nr].top = l->rects[r].top;
                wr[nr].right = l->rects[r].right; wr[nr].bottom = l->rects[r].bottom;
                nr++; w->num_rects++;
            }
        }
        fds[nl++] = wh->fd;
    }
    uint32_t plen = 4 + nl * (uint32_t)sizeof(wc_hwc_layer_wire_t) + nr * (uint32_t)sizeof(wc_hwc_rect_t);
    wc_gl_hdr_t hdr = { OP_HWC_COMPOSE, 0, plen };
    struct iovec iov[4] = {
        { &hdr, sizeof(hdr) }, { &nl, 4 },
        { wl, nl * sizeof(wc_hwc_layer_wire_t) }, { wr, nr * sizeof(wc_hwc_rect_t) }
    };
    char cbuf[CMSG_SPACE(sizeof(int) * HWC_MAX_HOST_LAYERS)];
    memset(cbuf, 0, sizeof(cbuf));
    struct msghdr mh; memset(&mh, 0, sizeof(mh));
    mh.msg_iov = iov; mh.msg_iovlen = nr ? 4 : (nl ? 3 : 2);
    if (nl > 0) {
        mh.msg_control = cbuf; mh.msg_controllen = CMSG_SPACE(sizeof(int) * nl);
        struct cmsghdr *cm = CMSG_FIRSTHDR(&mh);
        cm->cmsg_level = SOL_SOCKET; cm->cmsg_type = SCM_RIGHTS; cm->cmsg_len = CMSG_LEN(sizeof(int) * nl);
        memcpy(CMSG_DATA(cm), fds, sizeof(int) * nl);
    }
    if (sendmsg(fd, &mh, MSG_NOSIGNAL) <= 0) { close(fd); g_hwc_gl_fd = -1; return 0; }
    wc_gl_hdr_t rh; int32_t ok = 0;
    if (hwc_rd_all(fd, &rh, sizeof(rh)) < 0 || (rh.len >= 4 && hwc_rd_all(fd, &ok, 4) < 0)) {
        close(fd); g_hwc_gl_fd = -1; return 0;
    }
    return ok == 1;
}

static int hwc_set(hwc_composer_device_1_t *d, size_t n, hwc_display_contents_1_t **displays) {
    (void)d;
    if (n > 0 && displays && displays[0]) {
        hwc_display_contents_1_t *dc = displays[0];
        for (size_t i = 0; i < dc->numHwLayers; i++) {
            hwc_layer_1_t *l = &dc->hwLayers[i];
            if (l->acquireFenceFd >= 0) { close(l->acquireFenceFd); l->acquireFenceFd = -1; }
            l->releaseFenceFd = -1;
        }
        if (hwc_compose_host(dc)) {
            dc->retireFenceFd = -1;
            return 0;
        }
        uint8_t *fb = hwc_fb();
        if (fb) {
            wc_fb_hdr_t *hdr = (wc_fb_hdr_t *)fb;
            uint8_t *pix = fb + sizeof(wc_fb_hdr_t);
            size_t fb_sz = (size_t)hdr->stride * (size_t)hdr->height;
            if (g_backbuf_sz < fb_sz) {
                uint8_t *nb = realloc(g_backbuf, fb_sz);
                if (nb) { g_backbuf = nb; g_backbuf_sz = fb_sz; }
            }
            uint8_t *target = g_backbuf ? g_backbuf : pix;
            int need_clear = 1;
            for (size_t i = 0; i < dc->numHwLayers; i++) {
                hwc_layer_1_t *l = &dc->hwLayers[i];
                if (l->compositionType == 1 && !(l->flags & 1) && l->handle) {
                    if (l->displayFrame.left <= 0 && l->displayFrame.top <= 0 &&
                        l->displayFrame.right >= (int)hdr->width && l->displayFrame.bottom >= (int)hdr->height &&
                        l->blending != 0x0105 && l->blending != 0x0405) need_clear = 0;
                    break;
                }
            }
            if (need_clear) memset(target, 0, fb_sz);
            for (size_t i = 0; i < dc->numHwLayers; i++) {
                hwc_layer_1_t *l = &dc->hwLayers[i];
                if (l->compositionType == 1 && !(l->flags & 1) && l->handle) hwc_blit_layer(target, hdr->width, hdr->height, l);
            }
            if (target != pix) memcpy(pix, target, fb_sz);
            hdr->frame_seq++;
        }
        dc->retireFenceFd = -1;
    }
    return 0;
}
static int hwc_event_ctrl(hwc_composer_device_1_t *d, int disp, int ev, int en) { (void)d; (void)disp; (void)ev; (void)en; return -EINVAL; }
static int hwc_blank(hwc_composer_device_1_t *d, int disp, int blank) {
    (void)d;
    if (disp != 0) return -EINVAL;
    wc_fb_hdr_t *hdr = (wc_fb_hdr_t *)hwc_fb();
    if (!hdr) return -EIO;
    /* Blanking must not destroy the last composed frame. */
    __atomic_store_n(&hdr->flags, blank ? 1u : 0u, __ATOMIC_RELEASE);
    return 0;
}
static int hwc_query(hwc_composer_device_1_t *d, int what, int *v) { (void)d; if (v) *v = (what == 1) ? 16666666 : 0; return 0; }
static void hwc_reg_procs(hwc_composer_device_1_t *d, const hwc_procs_t *p) { (void)d; (void)p; }
static void hwc_dump(hwc_composer_device_1_t *d, char *b, int l) { (void)d; if (b && l > 0) b[0] = 0; }
static int hwc_get_cfgs(hwc_composer_device_1_t *d, int disp, uint32_t *cfgs, size_t *num) {
    (void)d; if (disp != 0 || !num || *num == 0) return -EINVAL;
    cfgs[0] = 0; *num = 1; return 0;
}
static int hwc_get_attrs(hwc_composer_device_1_t *d, int disp, uint32_t cfg, const uint32_t *attrs, int32_t *vals) {
    (void)d; (void)cfg; if (disp != 0) return -EINVAL;
    hwc_fb();
    for (int i = 0; attrs && attrs[i] != 0; i++) {
        switch (attrs[i]) {
            case 1: vals[i] = 16666666; break;
            case 2: vals[i] = (int32_t)g_w; break;
            case 3: vals[i] = (int32_t)g_h; break;
            case 4: vals[i] = 320000; break;
            case 5: vals[i] = 320000; break;
            default: vals[i] = 0; break;
        }
    }
    return 0;
}
static int hwc_close(hw_device_t *dev) { free(dev); return 0; }
static int hwc_open(const hw_module_t *m, const char *id, hw_device_t **dev) {
    if (!id || strcmp(id, "composer") != 0) return -EINVAL;
    const char *ae = getenv("WAYCLASSIC_API");
    g_hwc_api = (ae && atoi(ae) > 0) ? atoi(ae) : 16;
    hwc_composer_device_1_t *c = calloc(1, sizeof(*c));
    c->common.tag = HARDWARE_DEVICE_TAG;
    c->common.version = (g_hwc_api >= 19) ? HWC_API_1_2 : HWC_API_1_1;
    c->common.module = (hw_module_t *)m; c->common.close = hwc_close;
    c->prepare = hwc_prepare; c->set = hwc_set; c->eventControl = hwc_event_ctrl;
    c->blank = hwc_blank; c->query = hwc_query; c->registerProcs = hwc_reg_procs;
    c->dump = hwc_dump; c->getDisplayConfigs = hwc_get_cfgs; c->getDisplayAttributes = hwc_get_attrs;
    *dev = &c->common;
    return 0;
}
static hw_module_methods_t hwc_methods = { .open = hwc_open };
__attribute__((visibility("default")))
hw_module_t HMI = {
    .tag = HARDWARE_MODULE_TAG, .module_api_version = 1, .id = "hwcomposer",
    .name = "wayclassic hwcomposer", .author = "wayclassic", .methods = &hwc_methods,
};
