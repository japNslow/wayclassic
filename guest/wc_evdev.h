#pragma once
#include <stdint.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

static uint8_t g_evdev_fd[1024];
static int32_t g_ev_w = 720, g_ev_h = 1280;

static void wc_ev_setbit(uint8_t *buf, size_t len, unsigned bit) {
    if (bit / 8 < len) buf[bit / 8] |= (uint8_t)(1u << (bit & 7u));
}

static void wc_ev_load_dims(void) {
    const char *fb = getenv("WAYCLASSIC_FB");
    if (!fb) return;
    int fd = (int)syscall(SYS_openat, AT_FDCWD, fb, O_RDONLY | O_CLOEXEC, 0);
    if (fd < 0) return;
    uint32_t hdr[4] = {0};
    if (read(fd, hdr, sizeof(hdr)) == (ssize_t)sizeof(hdr) && hdr[2] > 0 && hdr[3] > 0) {
        g_ev_w = (int32_t)hdr[2]; g_ev_h = (int32_t)hdr[3];
    }
    close(fd);
}

static int wc_evdev_open(void) {
    wc_ev_load_dims();
    int s = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (s < 0) return -1;
    struct sockaddr_un sa;
    memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX;
    strncpy(sa.sun_path, "/dev/wc_run/event0.sock", sizeof(sa.sun_path) - 1);
    if (connect(s, (struct sockaddr *)&sa, sizeof(sa)) < 0) { close(s); return -1; }
    if (s < 1024) g_evdev_fd[s] = 1;
    return s;
}

static int wc_evdev_ioctl(unsigned long req, void *arg) {
    unsigned nr = (unsigned)(req & 0xFFu);
    size_t sz = (size_t)((req >> 16) & 0x3FFFu);
    if (!arg && sz > 0) return -1;
    if (nr == 0x01 && sz >= 4) { *(int32_t *)arg = 0x010001; return 0; }
    if (nr == 0x02 && sz >= 8) { uint16_t id[4] = { 6, 0x18d1, 0x4e11, 1 }; memcpy(arg, id, 8); return 0; }
    if (nr == 0x06 || nr == 0x07 || nr == 0x08) {
        const char *s = nr == 0x06 ? "wayclassic_touch" : (nr == 0x07 ? "wayclassic/input0" : "wc0");
        size_t n = strlen(s) + 1; if (n > sz) n = sz;
        memcpy(arg, s, n); if (sz > 0) ((char *)arg)[n - 1] = '\0';
        return (int)n;
    }
    if (nr == 0x09) { memset(arg, 0, sz); wc_ev_setbit((uint8_t *)arg, sz, 1); return (int)sz; }
    if (nr >= 0x20 && nr < 0x40) {
        memset(arg, 0, sz);
        unsigned ev = nr - 0x20;
        if (ev == 0) { wc_ev_setbit(arg, sz, 0); wc_ev_setbit(arg, sz, 1); wc_ev_setbit(arg, sz, 3); }
        else if (ev == 1) { int ks[] = { 102, 114, 115, 116, 139, 158, 330 }; for (int i = 0; i < 7; i++) wc_ev_setbit(arg, sz, (unsigned)ks[i]); }
        else if (ev == 3) { int as[] = { 0x00, 0x01, 0x2f, 0x30, 0x35, 0x36, 0x39 }; for (int i = 0; i < 7; i++) wc_ev_setbit(arg, sz, (unsigned)as[i]); }
        return (int)sz;
    }
    if (nr >= 0x40 && nr < 0x80 && sz >= 20) {
        int32_t info[6] = { 0, 0, 0, 0, 0, 0 };
        unsigned a = nr - 0x40;
        if (a == 0x00 || a == 0x35) info[2] = g_ev_w - 1;
        else if (a == 0x01 || a == 0x36) info[2] = g_ev_h - 1;
        else if (a == 0x2f) info[2] = 9;
        else if (a == 0x30) info[2] = 255;
        else if (a == 0x39) info[2] = 65535;
        memcpy(arg, info, sz < 24 ? sz : 24);
        return 0;
    }
    if (sz > 0 && ((req >> 30) & 2u)) memset(arg, 0, sz);
    return 0;
}
