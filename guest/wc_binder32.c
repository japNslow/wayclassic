#define _GNU_SOURCE
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <sys/un.h>
#include <ucontext.h>
#include <unistd.h>
#include "../binderd/bproto.h"

/* 32-bit Binder v7 ioctls & commands (Android 2.3-4.4) */
#define BINDER_WRITE_READ32    0xC0186201U
#ifndef __NR_memfd_create
#define __NR_memfd_create 385
#endif
#define BINDER_SET_MAX_THREADS 0x40046205U
#define BINDER_SET_CONTEXT_MGR 0x40046207U
#define BINDER_THREAD_EXIT     0x40046208U
#define BINDER_VERSION         0xC0046209U

#define BC_TRANSACTION32 0x40286300U
#define BC_REPLY32       0x40286301U
#define BC_FREE_BUF32    0x40046303U
#define BC_INCREFS       0x40046304U
#define BC_ACQUIRE       0x40046305U
#define BC_RELEASE       0x40046306U
#define BC_DECREFS       0x40046307U
#define BC_INCREFS_DONE32 0x40086308U
#define BC_ACQUIRE_DONE32 0x40086309U
#define BC_REG_LOOPER     0x0000630BU
#define BC_ENTER_LOOPER   0x0000630CU
#define BC_EXIT_LOOPER    0x0000630DU
#define BC_REQ_DEATH32    0x4008630EU
#define BC_CLR_DEATH32    0x4008630FU
#define BC_DEAD_DONE32    0x40046310U

#define BC_TRANSACTION64  0x40406300U
#define BC_REPLY64        0x40406301U
#define BC_INCREFS_DONE64 0x40106308U
#define BC_ACQUIRE_DONE64 0x40106309U
#define BC_REQ_DEATH64    0x400C630EU
#define BC_CLR_DEATH64    0x400C630FU
#define BC_DEAD_DONE64    0x40086310U
#define BC_AEMU_MAX_TH    0x4004633DU
#define BC_AEMU_CTX_MGR   0x0000633EU

#define BR_TRANSACTION32  0x80287202U
#define BR_REPLY32        0x80287203U
#define BR_TXN_COMPLETE   0x00007206U
#define BR_NOOP           0x0000720CU
#define BR_INCREFS32      0x80087207U
#define BR_ACQUIRE32      0x80087208U
#define BR_RELEASE32      0x80087209U
#define BR_DECREFS32      0x8008720AU
#define BR_DEAD_BINDER32  0x8004720FU
#define BR_CLR_DEATH32    0x80047210U
#define BR_INCREFS64      0x80107207U
#define BR_ACQUIRE64      0x80107208U
#define BR_RELEASE64      0x80107209U
#define BR_DECREFS64      0x8010720AU
#define BR_DEAD_BINDER64  0x8008720FU
#define BR_CLR_DEATH64    0x80087210U

#define BINDER_TYPE_BINDER 0x73622A85U
#define BINDER_TYPE_WEAK   0x77622A85U
#define BINDER_TYPE_HANDLE 0x73682A85U
#define BINDER_TYPE_WHANDLE 0x77682A85U
#define BINDER_TYPE_FD     0x66642A85U

typedef struct { uint32_t write_size, write_consumed, write_buffer, read_size, read_consumed, read_buffer; } bwr32_t;
typedef struct { uint32_t target, cookie, code, flags; int32_t sender_pid; uint32_t sender_euid, data_size, offsets_size, buffer, offsets; } btd32_t;
typedef struct { uint32_t type, flags, binder, cookie; } fbo32_t;
typedef struct { uint32_t type, flags; uint64_t binder, cookie; } fbo64_t;

static int (*real_open)(const char *, int, ...) = NULL;
static int (*real_ioctl)(int, int, ...) = NULL;
static void *(*real_mmap)(void *, size_t, int, int, int, off_t) = NULL;
static uint8_t is_binder_fd[1024];
#include "binder_buffers.h"
static __thread int t_bsock = -1;
static void wc_log(const char *fmt, ...) {
    char b[256]; va_list ap; va_start(ap, fmt);
    int n = vsnprintf(b, sizeof(b), fmt, ap); va_end(ap);
    if (n > 0) { ssize_t r = write(2, b, (size_t)(n < (int)sizeof(b) ? n : (int)sizeof(b) - 1)); (void)r; }
}
static void wc_segv(int sig, siginfo_t *si, void *uctx) {
    ucontext_t *uc = (ucontext_t *)uctx;
    unsigned long pc = (unsigned long)uc->uc_mcontext.arm_pc;
    unsigned long lr = (unsigned long)uc->uc_mcontext.arm_lr;
    Dl_info d = {0}; dladdr((void *)pc, &d);
    wc_log("WC_CRASH sig=%d addr=%p pc=0x%lx (+0x%lx %s %s) lr=0x%lx\n",
        sig, si->si_addr, pc, d.dli_fbase ? pc - (unsigned long)d.dli_fbase : 0UL,
        d.dli_fname ? d.dli_fname : "?", d.dli_sname ? d.dli_sname : "?", lr);
    _exit(128 + sig);
}
__attribute__((constructor)) static void wc_init_debug(void) {
    if (getenv("WC_DEBUG")) {
        struct sigaction sa; memset(&sa, 0, sizeof(sa));
        sa.sa_sigaction = wc_segv; sa.sa_flags = SA_SIGINFO;
        sigaction(SIGSEGV, &sa, NULL); sigaction(SIGBUS, &sa, NULL);
    }
}
static int b_connect(int is_main) {
    const char *path = getenv("WAYCLASSIC_BINDER32");
    if (!path || !path[0]) path = "/dev/wc_run/binder32.sock";
    int s = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    if (s < 0) return -1;
    struct sockaddr_un sa;
    memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX;
    strncpy(sa.sun_path, path, sizeof(sa.sun_path) - 1);
    if (connect(s, (struct sockaddr *)&sa, sizeof(sa)) < 0) {
        int e = errno; close(s);
        wc_log("wc_binder32: connect(%s) failed: %s\n", path, strerror(e));
        errno = e; return -1;
    }
    struct c_hello hi = { { OP_HELLO, 0, 0, (unsigned)geteuid() }, (unsigned)getpid(), (unsigned)syscall(SYS_gettid), (unsigned)is_main, 0 };
    if (write(s, &hi, sizeof(hi)) != (ssize_t)sizeof(hi)) { close(s); return -1; }
    return s;
}

static int b_thread_sock(int bfd) {
    (void)bfd;
    if (t_bsock < 0) t_bsock = b_connect(0);
    return t_bsock;
}

static int b_send_txn(int s, uint32_t cmd32, const btd32_t *t, uint32_t read_sz) {
    uint32_t nobj = t->offsets_size / 4;
    if (nobj > 64) nobj = 64;
    size_t dsz = t->data_size + (size_t)nobj * 8;
    uint8_t *wdata = malloc(dsz + 64);
    uint64_t *woffs = calloc(nobj ? nobj : 1, sizeof(uint64_t));
    int fds[64], nfds = 0;
    const uint8_t *src = (const uint8_t *)(uintptr_t)t->buffer;
    const uint32_t *soffs = (const uint32_t *)(uintptr_t)t->offsets;
    size_t in_pos = 0, out_pos = 0;
    for (uint32_t i = 0; i < nobj; i++) {
        uint32_t o = soffs[i];
        if (o < in_pos || o + sizeof(fbo32_t) > t->data_size) break;
        memcpy(wdata + out_pos, src + in_pos, o - in_pos); out_pos += o - in_pos;
        woffs[i] = out_pos;
        fbo32_t o32; memcpy(&o32, src + o, sizeof(o32));
        fbo64_t o64 = { o32.type, o32.flags, o32.binder, o32.cookie };
        if (o32.type == BINDER_TYPE_FD && nfds < 64) { fds[nfds++] = (int)o32.binder; }
        memcpy(wdata + out_pos, &o64, sizeof(o64)); out_pos += sizeof(o64);
        in_pos = o + sizeof(fbo32_t);
    }
    if (t->data_size > in_pos) { memcpy(wdata + out_pos, src + in_pos, t->data_size - in_pos); out_pos += t->data_size - in_pos; }
    size_t pad_len = (out_pos + 7u) & ~7u;
    if (pad_len > out_pos) memset(wdata + out_pos, 0, pad_len - out_pos);
    size_t offs_bytes = (size_t)nobj * 8;
    int big_fd = -1;
    unsigned fl = read_sz ? F_READ : 0;
    if (pad_len + offs_bytes > INLINE_MAX) {
        big_fd = (int)syscall(__NR_memfd_create, "wc_bigtxn", 0);
        if (big_fd >= 0) {
            if (ftruncate(big_fd, (off_t)(pad_len + offs_bytes)) == 0) {
                void *bm = (void *)syscall(SYS_mmap2, NULL, pad_len + offs_bytes, PROT_READ | PROT_WRITE, MAP_SHARED, big_fd, 0);
                if (bm != MAP_FAILED) {
                    memcpy(bm, wdata, pad_len);
                    if (offs_bytes) memcpy((uint8_t *)bm + pad_len, woffs, offs_bytes);
                    munmap(bm, pad_len + offs_bytes);
                    fl |= F_BIG;
                }
            }
            if (!(fl & F_BIG)) { close(big_fd); big_fd = -1; }
        }
    }
    struct c_txn q = { { OP_TXN, fl, read_sz, (unsigned)geteuid() },
        cmd32 == BC_TRANSACTION32 ? BC_TRANSACTION64 : BC_REPLY64, t->target, t->code, t->flags, out_pos, (uint64_t)offs_bytes, 0 };
    struct iovec iov[3] = { { &q, sizeof(q) }, { wdata, pad_len }, { woffs, offs_bytes } };
    int all_fds[65], nall = 0;
    if (big_fd >= 0) all_fds[nall++] = big_fd;
    for (int i = 0; i < nfds && nall < 65; i++) all_fds[nall++] = fds[i];
    char cbuf[CMSG_SPACE(sizeof(all_fds))];
    struct msghdr mh = { .msg_iov = iov, .msg_iovlen = (fl & F_BIG) ? 1 : 3 };
    if (nall > 0) {
        mh.msg_control = cbuf; mh.msg_controllen = CMSG_SPACE((size_t)nall * sizeof(int));
        struct cmsghdr *cm = CMSG_FIRSTHDR(&mh);
        cm->cmsg_level = SOL_SOCKET; cm->cmsg_type = SCM_RIGHTS; cm->cmsg_len = CMSG_LEN((size_t)nall * sizeof(int));
        memcpy(CMSG_DATA(cm), all_fds, (size_t)nall * sizeof(int));
    }
    int ok = sendmsg(s, &mh, MSG_NOSIGNAL) > 0 ? 0 : -errno;
    if (big_fd >= 0) close(big_fd);
    free(wdata); free(woffs);
    return ok;
}

static size_t b_narrow_br(const uint8_t *in, size_t ilen, uint8_t *out, size_t cap) {
    size_t ip = 0, op = 0;
    while (ip + 4 <= ilen) {
        uint32_t cmd; memcpy(&cmd, in + ip, 4); ip += 4;
        if (cmd == BR_INCREFS64 || cmd == BR_ACQUIRE64 || cmd == BR_RELEASE64 || cmd == BR_DECREFS64) {
            if (ip + 16 > ilen || op + 12 > cap) break;
            uint64_t ptr, ck; memcpy(&ptr, in + ip, 8); memcpy(&ck, in + ip + 8, 8); ip += 16;
            uint32_t c32 = (cmd == BR_INCREFS64) ? BR_INCREFS32 : (cmd == BR_ACQUIRE64) ? BR_ACQUIRE32 : (cmd == BR_RELEASE64) ? BR_RELEASE32 : BR_DECREFS32;
            uint32_t p32 = (uint32_t)ptr, k32 = (uint32_t)ck;
            memcpy(out + op, &c32, 4); memcpy(out + op + 4, &p32, 4); memcpy(out + op + 8, &k32, 4); op += 12;
        } else if (cmd == BR_DEAD_BINDER64 || cmd == BR_CLR_DEATH64) {
            if (ip + 8 > ilen || op + 8 > cap) break;
            uint64_t ck; memcpy(&ck, in + ip, 8); ip += 8;
            uint32_t c32 = (cmd == BR_DEAD_BINDER64) ? BR_DEAD_BINDER32 : BR_CLR_DEATH32;
            uint32_t k32 = (uint32_t)ck;
            memcpy(out + op, &c32, 4); memcpy(out + op + 4, &k32, 4); op += 8;
        } else {
            if (op + 4 > cap) break;
            memcpy(out + op, &cmd, 4); op += 4;
        }
    }
    return op;
}

static int b_send_bcs(int s, const void *bcs, size_t blen, uint32_t read_sz);

static int b_recv_work(int s, uint8_t *rbuf, uint32_t rcap, uint32_t *rcons) {
    static __thread uint8_t scratch[INLINE_MAX + 8192];
    char cbuf[CMSG_SPACE(64 * sizeof(int))];
    struct d_hdr dh;
    int rfds[64], nrfds = 0;
    for (;;) {
        struct iovec iov = { scratch, sizeof(scratch) };
        struct msghdr mh = { .msg_iov = &iov, .msg_iovlen = 1, .msg_control = cbuf, .msg_controllen = sizeof(cbuf) };
        if (getenv("WC_DEBUG")) wc_log("wc_binder32: entering recvmsg s=%d scratch=%p\n", s, scratch);
        ssize_t n = recvmsg(s, &mh, MSG_CMSG_CLOEXEC);
        if (getenv("WC_DEBUG")) wc_log("wc_binder32: recvmsg returned n=%zd errno=%d\n", n, errno);
        if (n < (ssize_t)sizeof(struct d_hdr)) return n < 0 ? -errno : -EIO;
        memcpy(&dh, scratch, sizeof(dh));
        nrfds = 0;
        for (struct cmsghdr *cm = CMSG_FIRSTHDR(&mh); cm && cm->cmsg_len >= sizeof(*cm); ) {
            if (cm->cmsg_level == SOL_SOCKET && cm->cmsg_type == SCM_RIGHTS) {
                int k = (int)((cm->cmsg_len - CMSG_LEN(0)) / sizeof(int));
                if (k > 64) k = 64;
                memcpy(rfds, CMSG_DATA(cm), (size_t)k * sizeof(int)); nrfds = k;
            }
            unsigned char *nx = (unsigned char *)cm + CMSG_ALIGN(cm->cmsg_len);
            if (nx + sizeof(*cm) > (unsigned char *)mh.msg_control + mh.msg_controllen) break;
            cm = (struct cmsghdr *)nx;
        }
        if ((dh.flags & F_WAKE) && dh.br_size == 0 && !(dh.flags & F_TXN)) continue;
        if (getenv("WC_DEBUG")) wc_log("wc_binder32: recvmsg n=%zd br=%u fl=0x%x dsz=%llu osz=%llu rcap=%u\n",
            n, dh.br_size, dh.flags, (unsigned long long)dh.data_size, (unsigned long long)dh.offsets_size, rcap);
        break;
    }
    size_t op = b_narrow_br(scratch + sizeof(dh), dh.br_size, rbuf, rcap);
    if ((dh.flags & F_TXN) && op + 4 + sizeof(btd32_t) <= rcap) {
        size_t pad_dsz = (size_t)((dh.data_size + 7ULL) & ~7ULL);
        size_t tot_sz = pad_dsz + (size_t)dh.offsets_size;
        uint8_t *big_map = NULL;
        int fd_idx = 0;
        const uint8_t *raw = scratch + sizeof(dh) + dh.br_size;
        if ((dh.flags & F_BIG) && nrfds > 0) {
            big_map = (void *)syscall(SYS_mmap2, NULL, tot_sz ? tot_sz : 4096, PROT_READ, MAP_SHARED, rfds[0], 0);
            close(rfds[0]); fd_idx = 1;
            if (big_map != MAP_FAILED) raw = big_map; else big_map = NULL;
        }
        uint32_t nobj = (uint32_t)(dh.offsets_size / 8);
        const uint64_t *offs64 = (const uint64_t *)(raw + pad_dsz);
        uint8_t *dst = b_alloc(pad_dsz + (size_t)nobj * 4 + 8, dh.id);
        if (!dst || ((dh.flags & F_BIG) && !big_map)) {
            if (dst) b_take_buf((uintptr_t)dst);
            if (big_map) munmap(big_map, tot_sz);
            while (fd_idx < nrfds) close(rfds[fd_idx++]);
            uint32_t release[3] = { BC_AEMU_FREE };
            memcpy(release + 1, &dh.id, 8);
            b_send_bcs(s, release, sizeof(release), 0);
            wc_log("wc_binder32: cannot map transaction size=%zu arena=%zu\n", tot_sz, g_arena_sz);
            return -ENOMEM;
        }
        if (dst) {
            uint32_t *doffs = (uint32_t *)(dst + ((dh.data_size + 7) & ~7ULL));
            size_t ip = 0, dp = 0;
            for (uint32_t i = 0; i < nobj; i++) {
                size_t o = (size_t)offs64[i];
                if (o < ip || o + sizeof(fbo64_t) > dh.data_size) break;
                memcpy(dst + dp, raw + ip, o - ip); dp += o - ip;
                doffs[i] = (uint32_t)dp;
                fbo64_t o64; memcpy(&o64, raw + o, sizeof(o64));
                uint32_t val = (o64.type == BINDER_TYPE_FD && fd_idx < nrfds) ? (uint32_t)rfds[fd_idx++] : (uint32_t)o64.binder;
                fbo32_t o32 = { o64.type, o64.flags, val, (uint32_t)o64.cookie };
                memcpy(dst + dp, &o32, sizeof(o32)); dp += sizeof(o32);
                ip = o + sizeof(fbo64_t);
            }
            if (dh.data_size > ip) { memcpy(dst + dp, raw + ip, (size_t)dh.data_size - ip); dp += (size_t)dh.data_size - ip; }
            uint32_t c32 = (dh.cmd == 0x80407202U) ? BR_TRANSACTION32 : BR_REPLY32;
            if (getenv("WC_DEBUG")) wc_log("wc_binder32: recv txn dh.cmd=0x%x c32=0x%x code=%u dsz=%u dst=%p g_arena=%p\n",
                dh.cmd, c32, dh.code, (unsigned)dp, dst, g_arena);
            btd32_t t32 = { (uint32_t)dh.ptr, (uint32_t)dh.cookie, dh.code, dh.tflags, dh.sender_pid, dh.sender_euid,
                (uint32_t)dp, nobj * 4, (uint32_t)(uintptr_t)dst, (uint32_t)(uintptr_t)doffs };
            memcpy(rbuf + op, &c32, 4); memcpy(rbuf + op + 4, &t32, sizeof(t32)); op += 4 + sizeof(t32);
        }
        if (big_map) munmap(big_map, tot_sz ? tot_sz : 4096);
    }
    *rcons = (uint32_t)op;
    return 0;
}

static int b_send_bcs(int s, const void *bcs, size_t blen, uint32_t read_sz) {
    struct c_hdr h = { OP_BCS, read_sz ? F_READ : 0, read_sz, (unsigned)geteuid() };
    struct iovec iov[2] = { { &h, sizeof(h) }, { (void *)bcs, blen } };
    struct msghdr mh = { .msg_iov = iov, .msg_iovlen = 2 };
    return sendmsg(s, &mh, MSG_NOSIGNAL) > 0 ? 0 : -errno;
}

static int b_write_read(int bfd, bwr32_t *bwr) {
    int s = b_thread_sock(bfd);
    if (s < 0) return -ENODEV;
    uint8_t bcs[1024]; size_t blen = 0; int sent_with_read = 0;
    const uint8_t *wp = (const uint8_t *)(uintptr_t)bwr->write_buffer;
    size_t woff = bwr->write_consumed, wend = bwr->write_size;
    while (woff + 4 <= wend) {
        /* Reserve room for the largest expanded command before consuming it. */
        if (blen + 20 > sizeof(bcs)) {
            if (b_send_bcs(s, bcs, blen, 0) < 0) return -EIO;
            blen = 0;
        }
        uint32_t cmd; memcpy(&cmd, wp + woff, 4); woff += 4;
        if (cmd == BC_TRANSACTION32 || cmd == BC_REPLY32) {
            if (woff + sizeof(btd32_t) > wend) break;
            if (blen > 0) { if (b_send_bcs(s, bcs, blen, 0) < 0) return -EIO; blen = 0; }
            btd32_t t; memcpy(&t, wp + woff, sizeof(t)); woff += sizeof(t);
            uint32_t rsz = (woff >= wend) ? (bwr->read_size - bwr->read_consumed) : 0;
            if (b_send_txn(s, cmd, &t, rsz) < 0) return -EIO;
            if (rsz) sent_with_read = 1;
        } else if (cmd == BC_FREE_BUF32) {
            if (woff + 4 > wend) break;
            uint32_t ptr; memcpy(&ptr, wp + woff, 4); woff += 4;
            uint64_t id = b_take_buf(ptr);
            if (id && blen + 12 <= sizeof(bcs)) { uint32_t fc = BC_AEMU_FREE; memcpy(bcs + blen, &fc, 4); memcpy(bcs + blen + 4, &id, 8); blen += 12; }
        } else if (cmd == BC_INCREFS || cmd == BC_ACQUIRE || cmd == BC_RELEASE || cmd == BC_DECREFS) {
            if (woff + 4 > wend || blen + 8 > sizeof(bcs)) break;
            memcpy(bcs + blen, &cmd, 4); memcpy(bcs + blen + 4, wp + woff, 4); blen += 8; woff += 4;
        } else if (cmd == BC_INCREFS_DONE32 || cmd == BC_ACQUIRE_DONE32) {
            if (woff + 8 > wend || blen + 20 > sizeof(bcs)) break;
            uint32_t p32, k32; memcpy(&p32, wp + woff, 4); memcpy(&k32, wp + woff + 4, 4); woff += 8;
            uint32_t c64 = (cmd == BC_INCREFS_DONE32) ? BC_INCREFS_DONE64 : BC_ACQUIRE_DONE64;
            uint64_t p64 = p32, k64 = k32;
            memcpy(bcs + blen, &c64, 4); memcpy(bcs + blen + 4, &p64, 8); memcpy(bcs + blen + 12, &k64, 8); blen += 20;
        } else if (cmd == BC_REQ_DEATH32 || cmd == BC_CLR_DEATH32) {
            if (woff + 8 > wend || blen + 16 > sizeof(bcs)) break;
            uint32_t h32, k32; memcpy(&h32, wp + woff, 4); memcpy(&k32, wp + woff + 4, 4); woff += 8;
            uint32_t c64 = (cmd == BC_REQ_DEATH32) ? BC_REQ_DEATH64 : BC_CLR_DEATH64;
            uint64_t k64 = k32;
            memcpy(bcs + blen, &c64, 4); memcpy(bcs + blen + 4, &h32, 4); memcpy(bcs + blen + 8, &k64, 8); blen += 16;
        } else if (cmd == BC_DEAD_DONE32) {
            if (woff + 4 > wend || blen + 12 > sizeof(bcs)) break;
            uint32_t k32; memcpy(&k32, wp + woff, 4); woff += 4;
            uint32_t c64 = BC_DEAD_DONE64; uint64_t k64 = k32;
            memcpy(bcs + blen, &c64, 4); memcpy(bcs + blen + 4, &k64, 8); blen += 12;
        } else if (cmd == BC_REG_LOOPER || cmd == BC_ENTER_LOOPER || cmd == BC_EXIT_LOOPER) {
            if (blen + 4 <= sizeof(bcs)) { memcpy(bcs + blen, &cmd, 4); blen += 4; }
        } else break;
    }
    bwr->write_consumed = (uint32_t)woff;
    uint32_t rrem = bwr->read_size - bwr->read_consumed;
    if (blen > 0) {
        if (b_send_bcs(s, bcs, blen, sent_with_read ? 0 : rrem) < 0) return -EIO;
        if (rrem) sent_with_read = 1;
    }
    if (!sent_with_read && rrem > 0) {
        struct c_hdr h = { OP_READ, F_READ, rrem, (unsigned)geteuid() };
        if (write(s, &h, sizeof(h)) <= 0) return -EIO;
        sent_with_read = 1;
    }
    if (sent_with_read && rrem > 0) {
        uint32_t got = 0;
        int rc = b_recv_work(s, (uint8_t *)(uintptr_t)bwr->read_buffer + bwr->read_consumed, rrem, &got);
        if (getenv("WC_DEBUG")) wc_log("wc_binder32: recv_work rc=%d got=%u\n", rc, got);
        if (rc < 0) return rc;
        bwr->read_consumed += got;
    }
    return 0;
}

#include "wc_evdev.h"

static int wc_eac_open(void) {
    int s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (s < 0) return -1;
    struct sockaddr_un sa;
    memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX;
    strncpy(sa.sun_path, "/dev/wc_run/audio.sock", sizeof(sa.sun_path) - 1);
    if (connect(s, (struct sockaddr *)&sa, sizeof(sa)) < 0) { close(s); return -1; }
    /* Keep AudioFlinger latency bounded so video/audio stay synced without 770ms stalls. */
    int sndbuf = 8192;
    struct timeval limit = { .tv_usec = 250000 };
    setsockopt(s, SOL_SOCKET, SO_SNDBUF, &sndbuf, sizeof(sndbuf));
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &limit, sizeof(limit));
    uint32_t hdr[3] = { 44100, 2, 16 };
    if (write(s, hdr, sizeof(hdr)) != (ssize_t)sizeof(hdr)) { close(s); return -1; }
    if (s < 1024) { is_binder_fd[s] = 0; g_evdev_fd[s] = 0; }
    return s;
}

static int raw_open(const char *path, int flags, mode_t mode) {
    return (int)syscall(SYS_openat, AT_FDCWD, path, flags, mode);
}

static int handle_open(const char *path, int flags, mode_t mode) {
    if (path && strstr(path, "gpsone_loc_api_q")) {
        sleep(30);
        errno = ENOENT;
        return -1;
    }
    if (path && strcmp(path, "/proc/self/task") == 0) path = "/dev/wc_task";
    if (path && strncmp(path, "/dev/log/", 9) == 0) flags |= O_APPEND;
    if (path && strcmp(path, "/dev/ashmem") == 0) {
        int mfd = (int)syscall(__NR_memfd_create, "wc_ashmem", 0);
        if (mfd >= 0 && mfd < 1024) { is_binder_fd[mfd] = 0; g_evdev_fd[mfd] = 0; }
        return mfd;
    }
    if (path && strcmp(path, "/dev/eac") == 0) {
        int afd = wc_eac_open();
        if (afd >= 0) return afd;
    }
    if (path && strcmp(path, "/dev/input/event0") == 0) {
        int efd = wc_evdev_open();
        if (efd >= 0) return efd;
    }
    if (path && strcmp(path, "/dev/binder") == 0) {
        if (getenv("WC_DEBUG")) wc_init_debug();
        int fd = b_connect(1);
        if (getenv("WC_DEBUG")) wc_log("wc_binder32: open(/dev/binder) -> fd=%d\n", fd);
        if (fd >= 0 && fd < 1024) { is_binder_fd[fd] = 1; g_evdev_fd[fd] = 0; return fd; }
    }
    int r = raw_open(path, flags, mode);
    if (r >= 0 && r < 1024) { is_binder_fd[r] = 0; g_evdev_fd[r] = 0; }
    return r;
}

int open(const char *path, int flags, ...) {
    mode_t mode = 0;
    if (flags & O_CREAT) { va_list ap; va_start(ap, flags); mode = (mode_t)va_arg(ap, int); va_end(ap); }
    return handle_open(path, flags, mode);
}

int __open_2(const char *path, int flags) {
    return handle_open(path, flags, 0);
}

DIR *opendir(const char *path) {
    if (path && strcmp(path, "/proc/self/task") == 0) path = "/dev/wc_task";
    int fd = raw_open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC, 0);
    if (fd < 0) return NULL;
    DIR *d = fdopendir(fd);
    if (!d) close(fd);
    return d;
}

void *mmap(void *addr, size_t len, int prot, int flags, int fd, off_t off) {
    if (fd >= 0 && fd < 1024 && is_binder_fd[fd]) {
        if (getenv("WC_DEBUG")) wc_log("wc_binder32: mmap binder fd=%d len=%zu\n", fd, len);
        void *p = (void *)syscall(SYS_mmap2, addr, len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (p != MAP_FAILED) { g_arena = p; g_arena_sz = len; }
        return p;
    }
    return (void *)syscall(SYS_mmap2, addr, len, prot, flags, fd, (unsigned long)off >> 12);
}

int ioctl(int fd, int req, ...) {
    va_list ap; va_start(ap, req); void *arg = va_arg(ap, void *); va_end(ap);
    unsigned long areq = (unsigned long)(uint32_t)req;
    if (fd >= 0 && fd < 1024 && g_evdev_fd[fd] && (areq & 0xFF00UL) == 0x4500UL) {
        return wc_evdev_ioctl(areq, arg);
    }
    if ((areq & 0xFF00UL) == 0x7700UL) { /* ashmem ioctls on memfd */
        if (areq == 0x40047703UL) return ftruncate(fd, (off_t)(size_t)(uintptr_t)arg);
        if (areq == 0x00007704UL) { struct stat st; return fstat(fd, &st) == 0 ? (int)st.st_size : -1; }
        if (areq == 0x81007702UL && arg) { strcpy((char *)arg, "wc_ashmem"); return 0; }
        if (areq == 0x00007706UL) return 7;
        return 0;
    }
    if (fd >= 0 && fd < 1024 && is_binder_fd[fd]) {
        unsigned long ureq = (unsigned long)(uint32_t)req;
        if (getenv("WC_DEBUG")) wc_log("wc_binder32: ioctl fd=%d req=0x%lx\n", fd, ureq);
        if (ureq == BINDER_VERSION && arg) { *(int32_t *)arg = 7; return 0; }
        if (ureq == BINDER_WRITE_READ32 && arg) return b_write_read(fd, (bwr32_t *)arg);
        if (ureq == BINDER_SET_CONTEXT_MGR) { uint32_t c = BC_AEMU_CTX_MGR; b_send_bcs(b_thread_sock(fd), &c, 4, 0); return 0; }
        if (ureq == BINDER_SET_MAX_THREADS && arg) { uint32_t mt = *(uint32_t *)arg; if (mt > 15) mt = 15; uint32_t m[2] = { BC_AEMU_MAX_TH, mt }; b_send_bcs(b_thread_sock(fd), m, 8, 0); return 0; }
        if (ureq == BINDER_THREAD_EXIT) return 0;
        return 0;
    }
    return (int)syscall(SYS_ioctl, fd, req, arg);
}
