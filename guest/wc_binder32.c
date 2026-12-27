#define _GNU_SOURCE
#include <dlfcn.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#define BINDER_VERSION         0xC0046209UL
#define BINDER_SET_MAX_THREADS 0x40046205UL
#define BINDER_SET_CONTEXT_MGR 0x40046207UL
#define BINDER_THREAD_EXIT     0x40046208UL

static int (*real_open)(const char *, int, ...) = NULL;
static int (*real_ioctl)(int, int, ...) = NULL;
static void *(*real_mmap)(void *, size_t, int, int, int, off_t) = NULL;
static uint8_t is_binder_fd[1024];

static int connect_binder32(void) {
    const char *path = getenv("WAYCLASSIC_BINDER32");
    if (!path || !path[0]) return -1;
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    struct sockaddr_un sa;
    memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX;
    strncpy(sa.sun_path, path, sizeof(sa.sun_path) - 1);
    if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0) { close(fd); return -1; }
    uint32_t hello[4] = { 1, 0, 0, 0 }, cid = 0;
    (void)write(fd, hello, sizeof(hello));
    (void)read(fd, &cid, sizeof(cid));
    return fd;
}

int open(const char *path, int flags, ...) {
    mode_t mode = 0;
    if (flags & O_CREAT) { va_list ap; va_start(ap, flags); mode = (mode_t)va_arg(ap, int); va_end(ap); }
    if (!real_open) real_open = dlsym(RTLD_NEXT, "open");
    if (path && strcmp(path, "/dev/binder") == 0) {
        int fd = connect_binder32();
        if (fd >= 0 && fd < 1024) { is_binder_fd[fd] = 1; return fd; }
    }
    return real_open(path, flags, mode);
}

void *mmap(void *addr, size_t len, int prot, int flags, int fd, off_t off) {
    if (!real_mmap) real_mmap = dlsym(RTLD_NEXT, "mmap");
    if (fd >= 0 && fd < 1024 && is_binder_fd[fd]) {
        return real_mmap(addr, len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    }
    return real_mmap(addr, len, prot, flags, fd, off);
}

int ioctl(int fd, int req, ...) {
    va_list ap; va_start(ap, req); void *arg = va_arg(ap, void *); va_end(ap);
    if (!real_ioctl) real_ioctl = dlsym(RTLD_NEXT, "ioctl");
    if (fd >= 0 && fd < 1024 && is_binder_fd[fd]) {
        unsigned long ureq = (unsigned long)(uint32_t)req;
        if (ureq == BINDER_VERSION && arg) { *(int32_t *)arg = 7; return 0; }
        if (ureq == BINDER_SET_MAX_THREADS || ureq == BINDER_THREAD_EXIT) return 0;
        if (ureq == BINDER_SET_CONTEXT_MGR) {
            uint32_t msg[4] = { 2, 0, 0, 0 }, ack = 0;
            (void)write(fd, msg, sizeof(msg)); (void)read(fd, &ack, sizeof(ack));
            return 0;
        }
        return 0;
    }
    return real_ioctl(fd, req, arg);
}
