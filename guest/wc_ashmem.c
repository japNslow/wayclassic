#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

#define ASHMEM_SET_NAME      0x41007701UL
#define ASHMEM_GET_NAME      0x81007702UL
#define ASHMEM_SET_SIZE      0x40047703UL
#define ASHMEM_GET_SIZE      0x00007704UL
#define ASHMEM_SET_PROT_MASK 0x40047705UL
#define ASHMEM_GET_PROT_MASK 0x00007706UL
#define ASHMEM_PIN           0x40087707UL
#define ASHMEM_UNPIN         0x40087708UL
#define ASHMEM_GET_PIN_STAT  0x00007709UL
#define ASHMEM_PURGE_CACHES  0x0000770AUL

#ifndef __NR_memfd_create
#if defined(__aarch64__)
#define __NR_memfd_create 279
#else
#define __NR_memfd_create 385
#endif
#endif

static int (*real_open)(const char *, int, ...) = NULL;
static int (*real_ioctl)(int, int, ...) = NULL;

int open(const char *path, int flags, ...) {
    mode_t mode = 0;
    if (flags & O_CREAT) { va_list ap; va_start(ap, flags); mode = (mode_t)va_arg(ap, int); va_end(ap); }
    if (!real_open) real_open = dlsym(RTLD_NEXT, "open");
    if (path && strcmp(path, "/dev/ashmem") == 0) {
        return (int)syscall(__NR_memfd_create, "wayclassic_ashmem", 0);
    }
    return real_open(path, flags, mode);
}

int ioctl(int fd, int req, ...) {
    va_list ap; va_start(ap, req); void *arg = va_arg(ap, void *); va_end(ap);
    if (!real_ioctl) real_ioctl = dlsym(RTLD_NEXT, "ioctl");
    unsigned long ureq = (unsigned long)(uint32_t)req;
    if ((ureq & 0xFF00UL) == 0x7700UL) {
        if (ureq == ASHMEM_SET_SIZE) return ftruncate(fd, (off_t)(size_t)(uintptr_t)arg);
        if (ureq == ASHMEM_GET_SIZE) { struct stat st; return (fstat(fd, &st) == 0) ? (int)st.st_size : -errno; }
        if (ureq == ASHMEM_GET_NAME && arg) { strcpy((char *)arg, "wayclassic_ashmem"); return 0; }
        if (ureq == ASHMEM_GET_PROT_MASK) return 7;
        return 0;
    }
    return real_ioctl(fd, req, arg);
}
