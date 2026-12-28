#define _GNU_SOURCE
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#define BINDER_WRITE_READ 0xC0186201U
#define BC_TRANSACTION    0x40286300U
#define BC_REPLY          0x40286301U
#define BC_FREE_BUFFER    0x40046303U
#define BC_ENTER_LOOPER   0x0000630CU
#define BR_TRANSACTION    0x80287202U
#define BINDER_TYPE_BINDER 0x73622A85U

typedef struct { uint32_t ws, wc, wb, rs, rc, rb; } bwr_t;
typedef struct { uint32_t target, cookie, code, flags; int32_t pid; uint32_t uid, dsz, osz, buf, offs; } btd_t;
typedef struct { uint32_t type, flags, binder, cookie; } fbo_t;

static size_t put_u32(uint8_t *p, size_t o, uint32_t v) { memcpy(p + o, &v, 4); return o + 4; }
static size_t put_s16(uint8_t *p, size_t o, const char *s) {
    uint32_t n = (uint32_t)strlen(s);
    o = put_u32(p, o, n);
    for (uint32_t i = 0; i <= n; i++) { uint16_t c = (uint8_t)s[i]; memcpy(p + o, &c, 2); o += 2; }
    while (o & 3) p[o++] = 0;
    return o;
}

static void send_reply(int fd, uint32_t buf_ptr, const uint8_t *data, size_t dsz) {
    uint8_t wb[128]; size_t wo = 0;
    wo = put_u32(wb, wo, BC_FREE_BUFFER); wo = put_u32(wb, wo, buf_ptr);
    btd_t t = { 0 }; t.dsz = (uint32_t)dsz; t.buf = (uint32_t)(uintptr_t)data;
    wo = put_u32(wb, wo, BC_REPLY); memcpy(wb + wo, &t, sizeof(t)); wo += sizeof(t);
    bwr_t bwr = { (uint32_t)wo, 0, (uint32_t)(uintptr_t)wb, 0, 0, 0 };
    ioctl(fd, BINDER_WRITE_READ, &bwr);
}

int main(void) {
    int fd = open("/dev/binder", O_RDWR | O_CLOEXEC);
    if (fd < 0) return 1;
    if (mmap(NULL, 128 * 1024, PROT_READ, MAP_PRIVATE, fd, 0) == MAP_FAILED) return 2;
    uint32_t enter = BC_ENTER_LOOPER;
    bwr_t bwr = { 4, 0, (uint32_t)(uintptr_t)&enter, 0, 0, 0 };
    ioctl(fd, BINDER_WRITE_READ, &bwr);

    uint8_t p[256]; size_t o = 0;
    o = put_u32(p, o, 0);
    o = put_s16(p, o, "android.os.IServiceManager");
    o = put_s16(p, o, "batterypropreg");
    uint32_t off0 = (uint32_t)o;
    fbo_t obj = { BINDER_TYPE_BINDER, 0x17f, 0x1000, 0x1000 };
    memcpy(p + o, &obj, sizeof(obj)); o += sizeof(obj);
    o = put_u32(p, o, 0);

    uint8_t wb[64], rb[256];
    btd_t tx = { 0 }; tx.code = 3; tx.dsz = (uint32_t)o; tx.osz = 4;
    tx.buf = (uint32_t)(uintptr_t)p; tx.offs = (uint32_t)(uintptr_t)&off0;
    size_t wo = put_u32(wb, 0, BC_TRANSACTION); memcpy(wb + wo, &tx, sizeof(tx)); wo += sizeof(tx);
    bwr = (bwr_t){ (uint32_t)wo, 0, (uint32_t)(uintptr_t)wb, sizeof(rb), 0, (uint32_t)(uintptr_t)rb };
    ioctl(fd, BINDER_WRITE_READ, &bwr);

    for (;;) {
        bwr = (bwr_t){ 0, 0, 0, sizeof(rb), 0, (uint32_t)(uintptr_t)rb };
        if (ioctl(fd, BINDER_WRITE_READ, &bwr) < 0) break;
        size_t pos = 0;
        while (pos + 4 <= bwr.rc) {
            uint32_t cmd; memcpy(&cmd, rb + pos, 4); pos += 4;
            if (cmd == BR_TRANSACTION && pos + sizeof(btd_t) <= bwr.rc) {
                btd_t rx; memcpy(&rx, rb + pos, sizeof(rx)); pos += sizeof(rx);
                uint8_t rep[128]; size_t ro = 0;
                if (rx.code == 1598968902U) ro = put_s16(rep, 0, "android.os.IBatteryPropertiesRegistrar");
                else { ro = put_u32(rep, 0, 0); ro = put_u32(rep, ro, 0); ro = put_u32(rep, ro, 1); ro = put_u32(rep, ro, 100); ro = put_u32(rep, ro, 0); }
                if (!(rx.flags & 1)) send_reply(fd, rx.buf, rep, ro);
            }
        }
    }
    return 0;
}
