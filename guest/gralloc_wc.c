#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

#define HARDWARE_MODULE_TAG 0x484d4f44U /* HMOD */
#define HARDWARE_DEVICE_TAG 0x48444556U /* HDEV */
#define WC_HANDLE_MAGIC     0x57434742U /* WCGB */
#define HAL_PIXEL_FORMAT_RGBA_8888 1

#ifndef __NR_memfd_create
#if defined(__aarch64__)
#define __NR_memfd_create 279
#else
#define __NR_memfd_create 385
#endif
#endif

typedef struct { char magic[4]; uint32_t version, width, height, stride, format, frame_seq, flags; } wc_fb_hdr_t;
typedef struct { int version, numFds, numInts; int fd; uint32_t magic, flags, size, offset, width, height, stride, format, owner_pid; uintptr_t base; } wc_handle_t;
typedef struct hw_module hw_module_t;
typedef struct hw_device hw_device_t;
typedef struct { int (*open)(const hw_module_t *m, const char *id, hw_device_t **dev); } hw_module_methods_t;
struct hw_module { uint32_t tag; uint16_t module_api_version, hal_api_version; const char *id, *name, *author; hw_module_methods_t *methods; void *dso; unsigned long reserved[25]; };
struct hw_device { uint32_t tag, version; hw_module_t *module; unsigned long reserved[12]; int (*close)(hw_device_t *dev); };
typedef struct gralloc_module {
    hw_module_t common;
    int (*registerBuffer)(const struct gralloc_module *m, const void *h);
    int (*unregisterBuffer)(const struct gralloc_module *m, const void *h);
    int (*lock)(const struct gralloc_module *m, const void *h, int usage, int l, int t, int w, int ht, void **vaddr);
    int (*unlock)(const struct gralloc_module *m, const void *h);
    int (*perform)(const struct gralloc_module *m, int op, ...);
    void *more[7];
} gralloc_module_t;

static int wc_map_handle(wc_handle_t *h) {
    if (!h || h->magic != WC_HANDLE_MAGIC) return -EINVAL;
    uint32_t pid = (uint32_t)getpid();
    if (h->base && h->owner_pid == pid) return 0;
    void *p = mmap(NULL, h->size, PROT_READ | PROT_WRITE, MAP_SHARED, h->fd, 0);
    if (p == MAP_FAILED) return -errno;
    h->base = (uintptr_t)p;
    h->owner_pid = pid;
    return 0;
}
static int wc_register(const gralloc_module_t *m, const void *h) { (void)m; return wc_map_handle((wc_handle_t *)h); }
static int wc_unregister(const gralloc_module_t *m, const void *h) {
    (void)m; wc_handle_t *wh = (wc_handle_t *)h;
    if (wh && wh->magic == WC_HANDLE_MAGIC && wh->base && wh->owner_pid == (uint32_t)getpid()) {
        munmap((void *)wh->base, wh->size); wh->base = 0; wh->owner_pid = 0;
    }
    return 0;
}
static int wc_lock(const gralloc_module_t *m, const void *h, int u, int l, int t, int w, int ht, void **va) {
    (void)m; wc_handle_t *wh = (wc_handle_t *)h;
    int rc = wc_map_handle(wh);
    if (rc == 0 && va) *va = (void *)wh->base;
    if (wh && wh->magic == WC_HANDLE_MAGIC && getenv("WC_DEBUG")) {
        static int lcnt = 0;
        if (lcnt++ < 10) fprintf(stderr, "wc_gralloc[pid=%d] lock fd=%d u=0x%x rect=(%d,%d,%d,%d) va=%p\n",
            (int)getpid(), wh->fd, u, l, t, w, ht, va ? *va : NULL);
    }
    return rc;
}
static int wc_unlock(const gralloc_module_t *m, const void *h) {
    (void)m; wc_handle_t *wh = (wc_handle_t *)h;
    if (wh && wh->magic == WC_HANDLE_MAGIC && wh->base && getenv("WC_DEBUG")) {
        static int cnt = 0;
        cnt++;
        if (cnt <= 6 || (cnt % 15) == 0) {
            const uint8_t *p = (const uint8_t *)wh->base;
            size_t nz = 0; for (size_t i = 0; i < wh->size; i += 4) if (p[i] | p[i+1] | p[i+2] | p[i+3]) nz++;
            fprintf(stderr, "wc_gralloc[pid=%d] unlock#%d fd=%d %ux%u fmt=%u nz=%zu\n",
                (int)getpid(), cnt, wh->fd, wh->width, wh->height, wh->format, nz);
            if (wh->format == 4 && nz > 5000) {
                int dfd = open("/dev/wc_run/ba_565.raw", O_WRONLY | O_CREAT | O_TRUNC, 0644);
                if (dfd >= 0) { ssize_t r = write(dfd, p, wh->size); (void)r; close(dfd); }
            }
        }
    }
    return 0;
}

typedef struct alloc_device {
    hw_device_t common;
    int (*slot0)(struct alloc_device *d, int w, int h, int fmt, int usage, const void **handle, int *stride);
    int (*slot1)(struct alloc_device *d, ...);
    int (*slot2)(struct alloc_device *d, const void *handle);
    void (*dump)(struct alloc_device *d, char *buf, int len);
    void *reserved_proc[6];
} alloc_device_t;

typedef struct framebuffer_device {
    hw_device_t common;
    uint32_t flags, width, height; int stride, format; float xdpi, ydpi, fps;
    int minSwapInterval, maxSwapInterval, numFramebuffers, reserved[7];
    int (*setSwapInterval)(struct framebuffer_device *d, int interval);
    int (*setUpdateRect)(struct framebuffer_device *d, int l, int t, int w, int h);
    int (*post)(struct framebuffer_device *d, const void *buffer);
    int (*compositionComplete)(struct framebuffer_device *d);
    void (*dump)(struct framebuffer_device *d, char *buf, int len);
    int (*enableScreen)(struct framebuffer_device *d, int enable);
    void *reserved_proc[6];
} framebuffer_device_t;

static int wc_alloc(alloc_device_t *d, int w, int h, int fmt, int usage, const void **out, int *stride) {
    (void)d; (void)usage;
    int bpp = (fmt == 4) ? 2 : 4;
    size_t sz = (size_t)w * (size_t)h * (size_t)bpp;
    if (sz < 4096) sz = 4096;
    int fd = (int)syscall(__NR_memfd_create, "wc_gb", 0);
    if (fd < 0) return -errno;
    if (ftruncate(fd, (off_t)sz) < 0) { close(fd); return -errno; }
    wc_handle_t *wh = calloc(1, sizeof(*wh));
    if (!wh) { close(fd); return -ENOMEM; }
    wh->version = sizeof(int) * 3; wh->numFds = 1; wh->numInts = (sizeof(*wh) - sizeof(int) * 4) / sizeof(int);
    wh->fd = fd; wh->magic = WC_HANDLE_MAGIC; wh->size = (uint32_t)sz;
    wh->width = (uint32_t)w; wh->height = (uint32_t)h; wh->stride = (uint32_t)w; wh->format = (uint32_t)fmt;
    *out = wh; if (stride) *stride = w;
    return 0;
}
static int wc_free(alloc_device_t *d, const void *h) {
    (void)d; wc_handle_t *wh = (wc_handle_t *)h;
    if (wh && wh->magic == WC_HANDLE_MAGIC) {
        if (wh->base) munmap((void *)wh->base, wh->size);
        if (wh->fd >= 0) close(wh->fd);
        free(wh);
    }
    return 0;
}
static uint8_t *g_fb_map = NULL;
static size_t g_fb_len = 0;
static uint8_t *wc_get_fb(void) {
    if (g_fb_map) return g_fb_map;
    const char *p = getenv("WAYCLASSIC_FB");
    if (!p || !*p) p = "/dev/wc_run/fb0";
    int fd = open(p, O_RDWR);
    if (fd < 0) return NULL;
    wc_fb_hdr_t hdr;
    if (read(fd, &hdr, sizeof(hdr)) != (ssize_t)sizeof(hdr) || memcmp(hdr.magic, "WCFB", 4) != 0) {
        close(fd); return NULL;
    }
    size_t len = sizeof(wc_fb_hdr_t) + (size_t)hdr.stride * (size_t)hdr.height;
    uint8_t *m = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (m == MAP_FAILED) return NULL;
    g_fb_map = m; g_fb_len = len;
    return g_fb_map;
}
static int wc_fb_post(framebuffer_device_t *d, const void *buf) {
    (void)d; wc_handle_t *wh = (wc_handle_t *)buf;
    if (!wh || wc_map_handle(wh) != 0) return -EINVAL;
    uint8_t *m = wc_get_fb();
    if (!m) return -EIO;
    wc_fb_hdr_t *hdr = (wc_fb_hdr_t *)m;
    uint8_t *dst = m + sizeof(wc_fb_hdr_t);
    if (wh->format == 4) { /* HAL_PIXEL_FORMAT_RGB_565 -> RGBA_8888 */
        uint32_t w = wh->width < hdr->width ? wh->width : hdr->width;
        uint32_t h = wh->height < hdr->height ? wh->height : hdr->height;
        const uint16_t *src = (const uint16_t *)wh->base;
        for (uint32_t y = 0; y < h; y++) {
            uint32_t *row = (uint32_t *)(dst + y * hdr->stride);
            const uint16_t *srow = src + y * wh->stride;
            for (uint32_t x = 0; x < w; x++) {
                uint16_t p = srow[x];
                uint32_t r = ((p >> 11) & 0x1F) * 255 / 31;
                uint32_t g = ((p >> 5) & 0x3F) * 255 / 63;
                uint32_t b = (p & 0x1F) * 255 / 31;
                row[x] = 0xFF000000U | (b << 16) | (g << 8) | r;
            }
        }
    } else {
        size_t copy = (size_t)hdr->stride * (size_t)hdr->height;
        if (copy > wh->size) copy = wh->size;
        memcpy(dst, (void *)wh->base, copy);
    }
    hdr->frame_seq++;
    return 0;
}
static int wc_close(hw_device_t *dev) { free(dev); return 0; }
static int wc_fb_noop(framebuffer_device_t *d) { (void)d; return 0; }
static int wc_fb_swap(framebuffer_device_t *d, int i) { (void)d; (void)i; return 0; }
static int wc_open(const hw_module_t *m, const char *id, hw_device_t **dev) {
    if (id && strcmp(id, "gpu0") == 0) {
        alloc_device_t *a = calloc(1, sizeof(*a));
        a->common.tag = HARDWARE_DEVICE_TAG; a->common.module = (hw_module_t *)m; a->common.close = wc_close;
        int qcom_abi = dlsym(RTLD_DEFAULT, "_ZN7android22GraphicBufferAllocator5allocEjjiiPPK13native_handlePij") != NULL;
        a->slot0 = wc_alloc;
        if (qcom_abi) {
            a->slot1 = (int (*)(struct alloc_device *, ...))wc_alloc;
            a->slot2 = wc_free;
        } else {
            a->slot1 = (int (*)(struct alloc_device *, ...))wc_free;
        }
        *dev = &a->common; return 0;
    }
    if (id && strcmp(id, "fb0") == 0) {
        framebuffer_device_t *f = calloc(1, sizeof(*f));
        f->common.tag = HARDWARE_DEVICE_TAG; f->common.module = (hw_module_t *)m; f->common.close = wc_close;
        uint8_t *fb = wc_get_fb();
        wc_fb_hdr_t *hdr = (wc_fb_hdr_t *)fb;
        f->width = (hdr && hdr->width) ? hdr->width : 720;
        f->height = (hdr && hdr->height) ? hdr->height : 1280;
        f->stride = (int)f->width;
        f->format = HAL_PIXEL_FORMAT_RGBA_8888;
        f->xdpi = 320.0f; f->ydpi = 320.0f; f->fps = 60.0f; f->numFramebuffers = 2;
        f->setSwapInterval = wc_fb_swap; f->post = wc_fb_post; f->compositionComplete = wc_fb_noop; f->enableScreen = wc_fb_swap;
        *dev = &f->common; return 0;
    }
    return -EINVAL;
}
static hw_module_methods_t wc_methods = { .open = wc_open };
__attribute__((visibility("default")))
gralloc_module_t HMI = {
    .common = { .tag = HARDWARE_MODULE_TAG, .module_api_version = 1, .id = "gralloc", .name = "wayclassic gralloc", .author = "wayclassic", .methods = &wc_methods },
    .registerBuffer = wc_register, .unregisterBuffer = wc_unregister, .lock = wc_lock, .unlock = wc_unlock,
};
