#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>

#define ASHMEM_SET_NAME 0x41007701UL
#define ASHMEM_SET_SIZE 0x40047703UL
#define ASHMEM_GET_SIZE 0x00007704UL
#define ASHMEM_PIN      0x40087707UL
#define ASHMEM_UNPIN    0x40087708UL

#ifndef __NR_memfd_create
#if defined(__aarch64__)
#define __NR_memfd_create 279
#else
#define __NR_memfd_create 385
#endif
#endif

static int (*real_open)(const char *, int, ...) = NULL;
static int (*real_ioctl)(int, int, ...) = NULL;
static uint8_t is_ashmem_fd[1024];
static size_t ashmem_sizes[1024];

int open(const char *path, int flags, ...) {
    mode_t mode = 0;
    if (flags & O_CREAT) { va_list ap; va_start(ap, flags); mode = (mode_t)va_arg(ap, int); va_end(ap); }
    if (!real_open) real_open = dlsym(RTLD_NEXT, "open");
    if (path && strcmp(path, "/dev/ashmem") == 0) {
        int fd = (int)syscall(__NR_memfd_create, "wayclassic_ashmem", 0);
        if (fd >= 0 && fd < 1024) { is_ashmem_fd[fd] = 1; ashmem_sizes[fd] = 0; }
        return fd;
    }
    return real_open(path, flags, mode);
}

int ioctl(int fd, int req, ...) {
    va_list ap; va_start(ap, req); void *arg = va_arg(ap, void *); va_end(ap);
    if (!real_ioctl) real_ioctl = dlsym(RTLD_NEXT, "ioctl");
    if (fd >= 0 && fd < 1024 && is_ashmem_fd[fd]) {
        unsigned long ureq = (unsigned long)(uint32_t)req;
        if (ureq == ASHMEM_SET_NAME) return 0;
        if (ureq == ASHMEM_SET_SIZE) {
            size_t sz = (size_t)(uintptr_t)arg;
            ashmem_sizes[fd] = sz;
            return ftruncate(fd, (off_t)sz);
        }
        if (ureq == ASHMEM_GET_SIZE) return (int)ashmem_sizes[fd];
        if (ureq == ASHMEM_PIN || ureq == ASHMEM_UNPIN) return 0;
    }
    return real_ioctl(fd, req, arg);
}
