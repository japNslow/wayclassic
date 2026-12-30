#define _GNU_SOURCE
#define WC_EGL_HOST_TLS
#include <EGL/egl.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "egl_anwin.h"

#define WC_DPY ((EGLDisplay)0x1001)
#define WC_CFG ((EGLConfig)0x2001)
#define WC_API __attribute__((visibility("default")))

typedef struct { uint32_t host_id, w, h; int is_win; void *anwin; } wc_surf_t;
static __thread EGLint g_err = EGL_SUCCESS;
static __thread EGLContext g_cur_ctx = EGL_NO_CONTEXT;
static __thread EGLSurface g_cur_draw = EGL_NO_SURFACE, g_cur_read = EGL_NO_SURFACE;

WC_API EGLint eglGetError(void) { EGLint e = g_err; g_err = EGL_SUCCESS; return e; }
WC_API EGLDisplay eglGetDisplay(EGLNativeDisplayType id) { (void)id; return WC_DPY; }
WC_API EGLBoolean eglInitialize(EGLDisplay d, EGLint *maj, EGLint *min) {
    (void)d;
    int32_t ok = 0; uint32_t got = 0;
    if (wc_gl_call(OP_EGL_INIT, NULL, 0, &ok, 4, &got) < 0 || !ok) { g_err = EGL_NOT_INITIALIZED; return EGL_FALSE; }
    if (maj) *maj = 1;
    if (min) *min = 4;
    return EGL_TRUE;
}
WC_API EGLBoolean eglTerminate(EGLDisplay d) { (void)d; return EGL_TRUE; }
WC_API const char *eglQueryString(EGLDisplay d, EGLint name) {
    (void)d;
    if (name == EGL_VENDOR) return "wayclassic";
    if (name == EGL_VERSION) return "1.4 wayclassic-gl";
    if (name == EGL_CLIENT_APIS) return "OpenGL_ES";
    if (name == EGL_EXTENSIONS) return "EGL_KHR_image_base EGL_KHR_fence_sync EGL_ANDROID_image_native_buffer";
    return "";
}
WC_API EGLBoolean eglGetConfigs(EGLDisplay d, EGLConfig *cfgs, EGLint sz, EGLint *num) {
    (void)d; if (!num) return EGL_FALSE;
    if (cfgs && sz >= 1) cfgs[0] = WC_CFG;
    *num = 1; return EGL_TRUE;
}
WC_API EGLBoolean eglChooseConfig(EGLDisplay d, const EGLint *al, EGLConfig *cfgs, EGLint sz, EGLint *num) {
    (void)d; (void)al; return eglGetConfigs(d, cfgs, sz, num);
}
WC_API EGLBoolean eglGetConfigAttrib(EGLDisplay d, EGLConfig c, EGLint a, EGLint *v) {
    (void)d; (void)c; if (!v) return EGL_FALSE;
    switch (a) {
    case EGL_CONFIG_ID: *v = 1; break;
    case EGL_BUFFER_SIZE: *v = 32; break;
    case EGL_RED_SIZE: case EGL_GREEN_SIZE: case EGL_BLUE_SIZE: case EGL_ALPHA_SIZE: *v = 8; break;
    case EGL_DEPTH_SIZE: *v = 24; break;
    case EGL_STENCIL_SIZE: *v = 8; break;
    case EGL_CONFIG_CAVEAT: *v = EGL_NONE; break;
    case EGL_SURFACE_TYPE: *v = EGL_WINDOW_BIT | EGL_PBUFFER_BIT; break;
    case EGL_RENDERABLE_TYPE: case EGL_CONFORMANT: *v = EGL_OPENGL_ES_BIT | EGL_OPENGL_ES2_BIT; break;
    case EGL_NATIVE_VISUAL_ID: *v = 1; break;
    case EGL_MAX_PBUFFER_WIDTH: case EGL_MAX_PBUFFER_HEIGHT: *v = 4096; break;
    case EGL_MAX_PBUFFER_PIXELS: *v = 4096 * 4096; break;
    default: *v = 0; break;
    }
    return EGL_TRUE;
}

static wc_surf_t *make_surf(uint32_t w, uint32_t h, int is_win, void *anwin) {
    uint32_t req[2] = { w ? w : 1, h ? h : 1 };
    int32_t hid = 0; uint32_t got = 0;
    if (wc_gl_call(OP_EGL_CREATE_SURF, req, 8, &hid, 4, &got) < 0 || hid <= 0) return NULL;
    wc_surf_t *s = (wc_surf_t *)calloc(1, sizeof(*s));
    if (!s) return NULL;
    s->host_id = (uint32_t)hid; s->w = req[0]; s->h = req[1]; s->is_win = is_win; s->anwin = anwin;
    return s;
}
WC_API EGLSurface eglCreateWindowSurface(EGLDisplay d, EGLConfig c, EGLNativeWindowType win, const EGLint *al) {
    (void)d; (void)c; (void)al;
    uint32_t w = 720, h = 1280; wc_anw_dims((void *)win, &w, &h);
    wc_surf_t *s = make_surf(w, h, 1, (void *)win);
    return s ? (EGLSurface)s : EGL_NO_SURFACE;
}
WC_API EGLSurface eglCreatePbufferSurface(EGLDisplay d, EGLConfig c, const EGLint *al) {
    (void)d; (void)c;
    uint32_t w = 1, h = 1;
    for (int i = 0; al && al[i] != EGL_NONE; i += 2) {
        if (al[i] == EGL_WIDTH) w = (uint32_t)al[i + 1];
        if (al[i] == EGL_HEIGHT) h = (uint32_t)al[i + 1];
    }
    wc_surf_t *s = make_surf(w, h, 0, NULL);
    return s ? (EGLSurface)s : EGL_NO_SURFACE;
}
WC_API EGLBoolean eglDestroySurface(EGLDisplay d, EGLSurface surf) {
    (void)d; wc_surf_t *s = (wc_surf_t *)surf;
    if (s) {
        wc_gl_emit(OP_EGL_DESTROY_SURF, &s->host_id, 4); wc_gl_flush(wc_gl_get_tls()); free(s);
    }
    return EGL_TRUE;
}
WC_API EGLBoolean eglSurfaceAttrib(EGLDisplay d, EGLSurface s, EGLint a, EGLint v) { (void)d; (void)s; (void)a; (void)v; return EGL_TRUE; }
static void sync_surf_size(wc_surf_t *s) {
    if (!s || !s->is_win || !s->anwin) return;
    uint32_t nw = s->w, nh = s->h;
    wc_anw_dims(s->anwin, &nw, &nh);
    if (nw > 0 && nh > 0 && (nw != s->w || nh != s->h)) {
        s->w = nw; s->h = nh;
        uint32_t req[3] = { s->host_id, nw, nh };
        wc_gl_emit(OP_EGL_RESIZE_SURF, req, 12);
    }
}
WC_API EGLBoolean eglQuerySurface(EGLDisplay d, EGLSurface surf, EGLint a, EGLint *v) {
    (void)d; wc_surf_t *s = (wc_surf_t *)surf; if (!s || !v) return EGL_FALSE;
    if (a == EGL_WIDTH || a == EGL_HEIGHT) sync_surf_size(s);
    if (a == EGL_WIDTH) *v = (EGLint)s->w;
    else if (a == EGL_HEIGHT) *v = (EGLint)s->h;
    else if (a == EGL_CONFIG_ID) *v = 1;
    else if (a == EGL_RENDER_BUFFER) *v = EGL_BACK_BUFFER;
    else *v = 0;
    return EGL_TRUE;
}
WC_API EGLContext eglCreateContext(EGLDisplay d, EGLConfig c, EGLContext sh, const EGLint *al) {
    (void)d; (void)c; (void)sh; (void)al;
    int32_t ok = 0; uint32_t got = 0;
    if (wc_gl_call(OP_EGL_CREATE_CTX, NULL, 0, &ok, 4, &got) < 0 || !ok) return EGL_NO_CONTEXT;
    return (EGLContext)calloc(1, 16);
}
WC_API EGLBoolean eglDestroyContext(EGLDisplay d, EGLContext ctx) { (void)d; free(ctx); return EGL_TRUE; }
WC_API EGLBoolean eglMakeCurrent(EGLDisplay d, EGLSurface dr, EGLSurface rd, EGLContext ctx) {
    (void)d;
    g_cur_ctx = ctx; g_cur_draw = dr; g_cur_read = rd;
    if (ctx && dr) sync_surf_size((wc_surf_t *)dr);
    uint32_t sid = (ctx && dr) ? ((wc_surf_t *)dr)->host_id : 0;
    wc_gl_get_tls()->cur_surf = sid;
    int32_t ok = 1; uint32_t got = 0;
    wc_gl_call(OP_EGL_MAKE_CURRENT, &sid, 4, &ok, 4, &got);
    return EGL_TRUE;
}
WC_API EGLBoolean eglSwapBuffers(EGLDisplay d, EGLSurface surf) {
    (void)d; wc_surf_t *s = (wc_surf_t *)surf;
    if (!s) return EGL_FALSE;
    if (s->is_win && s->anwin) return wc_anw_swap(s->anwin, s->host_id, &s->w, &s->h) ? EGL_TRUE : EGL_FALSE;
    wc_gl_flush(wc_gl_get_tls());
    return EGL_TRUE;
}
WC_API EGLBoolean eglBindAPI(EGLenum api) { (void)api; return EGL_TRUE; }
WC_API EGLenum eglQueryAPI(void) { return EGL_OPENGL_ES_API; }
WC_API EGLBoolean eglWaitClient(void) { wc_gl_flush(wc_gl_get_tls()); return EGL_TRUE; }
WC_API EGLBoolean eglWaitGL(void) { return eglWaitClient(); }
WC_API EGLBoolean eglWaitNative(EGLint e) { (void)e; return EGL_TRUE; }
WC_API EGLBoolean eglSwapInterval(EGLDisplay d, EGLint i) { (void)d; (void)i; return EGL_TRUE; }
WC_API EGLBoolean eglReleaseThread(void) { return EGL_TRUE; }
WC_API EGLContext eglGetCurrentContext(void) { return g_cur_ctx; }
WC_API EGLSurface eglGetCurrentSurface(EGLint r) { return r == EGL_READ ? g_cur_read : g_cur_draw; }
WC_API EGLDisplay eglGetCurrentDisplay(void) { return g_cur_ctx ? WC_DPY : EGL_NO_DISPLAY; }
WC_API EGLBoolean eglQueryContext(EGLDisplay d, EGLContext c, EGLint a, EGLint *v) {
    (void)d; (void)c; if (!v) return EGL_FALSE;
    *v = (a == EGL_CONTEXT_CLIENT_VERSION) ? 2 : (a == EGL_CONFIG_ID ? 1 : 0); return EGL_TRUE;
}
WC_API void *eglCreateImageKHR(EGLDisplay d, EGLContext c, EGLenum t, void *buf, const EGLint *al) {
    (void)d; (void)c; (void)t; (void)al; return buf ? buf : (void *)0x3001;
}
WC_API EGLBoolean eglDestroyImageKHR(EGLDisplay d, void *img) { (void)d; (void)img; return EGL_TRUE; }
WC_API void *eglCreateSyncKHR(EGLDisplay d, EGLenum t, const EGLint *al) { (void)d; (void)t; (void)al; return (void *)0x4001; }
WC_API EGLBoolean eglDestroySyncKHR(EGLDisplay d, void *sync) { (void)d; (void)sync; return EGL_TRUE; }
WC_API EGLint eglClientWaitSyncKHR(EGLDisplay d, void *s, EGLint fl, uint64_t to) { (void)d; (void)s; (void)fl; (void)to; return 0x30F6; }
WC_API EGLBoolean eglPresentationTimeANDROID(EGLDisplay d, EGLSurface s, int64_t ts) { (void)d; (void)s; (void)ts; return EGL_TRUE; }

WC_API __eglMustCastToProperFunctionPointerType eglGetProcAddress(const char *name) {
    if (!name) return NULL;
    if (strcmp(name, "eglCreateImageKHR") == 0) return (__eglMustCastToProperFunctionPointerType)eglCreateImageKHR;
    if (strcmp(name, "eglDestroyImageKHR") == 0) return (__eglMustCastToProperFunctionPointerType)eglDestroyImageKHR;
    if (strcmp(name, "eglCreateSyncKHR") == 0) return (__eglMustCastToProperFunctionPointerType)eglCreateSyncKHR;
    if (strcmp(name, "eglDestroySyncKHR") == 0) return (__eglMustCastToProperFunctionPointerType)eglDestroySyncKHR;
    if (strcmp(name, "eglClientWaitSyncKHR") == 0) return (__eglMustCastToProperFunctionPointerType)eglClientWaitSyncKHR;
    if (strcmp(name, "eglPresentationTimeANDROID") == 0) return (__eglMustCastToProperFunctionPointerType)eglPresentationTimeANDROID;
    void *h1 = dlopen("libEGL_wayclassic.so", RTLD_LAZY | RTLD_NOLOAD);
    void *p = h1 ? dlsym(h1, name) : NULL;
    if (!p) {
        void *h2 = dlopen("libGLESv2_wayclassic.so", RTLD_LAZY | RTLD_NOLOAD);
        if (!h2) h2 = dlopen("/system/lib/egl/libGLESv2_wayclassic.so", RTLD_LAZY | RTLD_NOLOAD);
        if (!h2) h2 = dlopen("/system/lib64/egl/libGLESv2_wayclassic.so", RTLD_LAZY | RTLD_NOLOAD);
        if (h2) p = dlsym(h2, name);
    }
    return (__eglMustCastToProperFunctionPointerType)p;
}
