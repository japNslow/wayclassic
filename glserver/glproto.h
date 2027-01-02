#pragma once
#include <stdint.h>

#define WC_GL_SOCK_GUEST "/dev/wc_run/gl.sock"

typedef struct {
    uint16_t op;
    uint16_t flags;
    uint32_t len;
} __attribute__((packed)) wc_gl_hdr_t;

enum {
    OP_EGL_INIT = 1,
    OP_EGL_CREATE_CTX = 2,
    OP_EGL_DESTROY_CTX = 3,
    OP_EGL_CREATE_SURF = 4,
    OP_EGL_DESTROY_SURF = 5,
    OP_EGL_MAKE_CURRENT = 6,
    OP_EGL_SWAP_READ = 7,
    OP_EGL_RESIZE_SURF = 8,
    OP_EGL_SWAP_FD = 9,
    OP_HWC_COMPOSE = 10,

    OP_GL_VIEWPORT = 16,
    OP_GL_SCISSOR = 17,
    OP_GL_CLEAR_COLOR = 18,
    OP_GL_CLEAR = 19,
    OP_GL_ENABLE = 20,
    OP_GL_DISABLE = 21,
    OP_GL_BLEND_FUNC_SEP = 22,
    OP_GL_BLEND_EQ_SEP = 23,
    OP_GL_COLOR_MASK = 24,
    OP_GL_DEPTH_MASK = 25,
    OP_GL_DEPTH_FUNC = 26,
    OP_GL_CULL_FACE = 27,
    OP_GL_FRONT_FACE = 28,
    OP_GL_PIXEL_STOREI = 29,
    OP_GL_FLUSH_FINISH = 30,

    OP_GL_CREATE_SHADER = 32,
    OP_GL_SHADER_SOURCE = 33,
    OP_GL_COMPILE_SHADER = 34,
    OP_GL_DELETE_SHADER = 35,
    OP_GL_GET_SHADERIV = 36,
    OP_GL_GET_SHADER_LOG = 37,
    OP_GL_CREATE_PROGRAM = 38,
    OP_GL_ATTACH_SHADER = 39,
    OP_GL_BIND_ATTRIB_LOC = 40,
    OP_GL_LINK_PROGRAM = 41,
    OP_GL_USE_PROGRAM = 42,
    OP_GL_DELETE_PROGRAM = 43,
    OP_GL_GET_PROGRAMIV = 44,
    OP_GL_GET_PROGRAM_LOG = 45,
    OP_GL_GET_UNIFORM_LOC = 46,
    OP_GL_GET_ATTRIB_LOC = 47,

    OP_GL_GEN_IDS = 50,
    OP_GL_DEL_IDS = 51,
    OP_GL_BIND_OBJ = 52,
    OP_GL_BUFFER_DATA = 53,
    OP_GL_BUFFER_SUBDATA = 54,
    OP_GL_ACTIVE_TEXTURE = 55,
    OP_GL_TEX_PARAMI = 56,
    OP_GL_TEX_IMAGE_2D = 57,
    OP_GL_TEX_SUBIMAGE_2D = 58,
    OP_GL_GEN_MIPMAP = 59,
    OP_GL_FB_TEX_2D = 60,
    OP_GL_FB_RB = 61,
    OP_GL_RB_STORAGE = 62,
    OP_GL_CHECK_FB = 63,

    OP_GL_UNIFORM_F = 70,
    OP_GL_UNIFORM_I = 71,
    OP_GL_UNIFORM_MAT = 72,
    OP_GL_ATTRIB_ENABLE = 73,
    OP_GL_ATTRIB_PTR = 74,
    OP_GL_CLIENT_VBUF = 75,
    OP_GL_DRAW_ARRAYS = 76,
    OP_GL_DRAW_ELEMENTS = 77,
    OP_GL_READ_PIXELS = 78,
    OP_GL_GET_ERROR = 79,
    OP_GL_GET_INTEGERV = 80,
    OP_GL_GET_STRING = 81,
    OP_GL_VERTEX_ATTRIB_F = 82,
    OP_GL_STENCIL_FUNC = 83,
    OP_GL_STENCIL_OP = 84,
    OP_GL_STENCIL_MASK = 85,
};

typedef struct { int32_t left, top, right, bottom; } __attribute__((packed)) wc_hwc_rect_t;
typedef struct {
    uint32_t width, height, stride, format, size;
    uint32_t transform, blending;
    uint8_t plane_alpha, pad[3];
    int32_t sx0, sy0, sx1, sy1;
    int32_t dx0, dy0, dx1, dy1;
    uint32_t num_rects, rect_off;
} __attribute__((packed)) wc_hwc_layer_wire_t;
