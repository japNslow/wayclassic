#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <sys/un.h>
#include <unistd.h>
#include "wc_dns.h"

#if defined(__aarch64__)
#define WC_QEMU_BIN "/usr/bin/qemu-aarch64"
#else
#define WC_QEMU_BIN "/usr/bin/qemu-arm"
#endif

int execve(const char *path, char *const argv[], char *const envp[]) {
    long r = syscall(SYS_execve, path, argv, envp);
    if (r == 0 || errno != ENOEXEC || !path || strcmp(path, WC_QEMU_BIN) == 0) return (int)r;
    size_t argc = 0, envc = 0;
    while (argv && argv[argc]) argc++;
    while (envp && envp[envc]) envc++;
    char **nargv = (char **)malloc((argc + 12) * sizeof(char *));
    char **nenvp = (char **)malloc((envc + 1) * sizeof(char *));
    if (!nargv || !nenvp) { free(nargv); free(nenvp); errno = ENOMEM; return -1; }
    size_t na = 0, ne = 0;
    nargv[na++] = (char *)WC_QEMU_BIN;
    nargv[na++] = "-0";
    nargv[na++] = (argc > 0 && argv[0]) ? argv[0] : (char *)path;
    for (size_t i = 0; i < envc; i++) {
        if (!strncmp(envp[i], "LD_PRELOAD=", 11) || !strncmp(envp[i], "LD_LIBRARY_PATH=", 16)) {
            nargv[na++] = "-E";
            nargv[na++] = envp[i];
        } else {
            nenvp[ne++] = envp[i];
        }
    }
    nenvp[ne] = NULL;
    nargv[na++] = (char *)path;
    for (size_t i = 1; i < argc; i++) nargv[na++] = argv[i];
    nargv[na] = NULL;
    r = syscall(SYS_execve, WC_QEMU_BIN, nargv, nenvp);
    int saved = errno;
    free(nargv); free(nenvp);
    errno = saved;
    return (int)r;
}

extern char **environ;
int execv(const char *path, char *const argv[]) { return execve(path, argv, environ); }
int execl(const char *path, const char *arg, ...) {
    char *argv[64];
    int i = 0;
    va_list ap;
    va_start(ap, arg);
    argv[i++] = (char *)arg;
    while (arg && i < 63) {
        char *a = va_arg(ap, char *);
        argv[i++] = a;
        if (!a) break;
    }
    va_end(ap);
    argv[63] = NULL;
    return execve(path, argv, environ);
}

/* Prevent guest Android services from rebooting the host; signal wayclassic to power off or reboot cleanly. */
int reboot(int cmd) {
    /* Linux RB_AUTOBOOT (0x01234567) / RB_RESTART2 (0xa1b2c3d4) trigger a container restart. */
    if ((unsigned int)cmd == 0x01234567U || (unsigned int)cmd == 0xa1b2c3d4U) {
        FILE *rf = fopen("/dev/wc_run/reboot", "w");
        if (rf) { fprintf(rf, "0x%x\n", cmd); fclose(rf); }
    }
    FILE *f = fopen("/dev/wc_run/poweroff", "w");
    if (f) { fprintf(f, "0x%x\n", cmd); fclose(f); }
    int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd >= 0) {
        struct sockaddr_un sa;
        memset(&sa, 0, sizeof(sa));
        sa.sun_family = AF_UNIX;
        strncpy(sa.sun_path, "/dev/wc_run/fb0.rot", sizeof(sa.sun_path) - 1);
        (void)sendto(fd, "quit", 4, MSG_DONTWAIT, (struct sockaddr *)&sa, sizeof(sa));
        close(fd);
    }
    usleep(300000);
    return 0;
}
int mount(const char *s, const char *t, const char *fs, unsigned long f, const void *d) { (void)s; (void)t; (void)fs; (void)f; (void)d; return 0; }
int umount2(const char *t, int f) { (void)t; (void)f; return 0; }
int unshare(int flags) { (void)flags; return 0; }

int setpriority(int which, id_t who, int prio) { (void)which; (void)who; (void)prio; return 0; }
int sched_setscheduler(pid_t pid, int policy, const struct sched_param *param) { (void)pid; (void)policy; (void)param; return 0; }

static uid_t g_uid = 0, g_euid = 0;
static gid_t g_gid = 0, g_egid = 0;

uid_t getuid(void) { return g_uid; }
uid_t geteuid(void) { return g_euid; }
gid_t getgid(void) { return g_gid; }
gid_t getegid(void) { return g_egid; }

int setuid(uid_t u) { g_uid = g_euid = u; return 0; }
int setgid(gid_t g) { g_gid = g_egid = g; return 0; }
int seteuid(uid_t u) { g_euid = u; return 0; }
int setegid(gid_t g) { g_egid = g; return 0; }
int setreuid(uid_t r, uid_t e) { if (r != (uid_t)-1) g_uid = r; if (e != (uid_t)-1) g_euid = e; return 0; }
int setregid(gid_t r, gid_t e) { if (r != (gid_t)-1) g_gid = r; if (e != (gid_t)-1) g_egid = e; return 0; }
int setresuid(uid_t r, uid_t e, uid_t s) { (void)s; if (r != (uid_t)-1) g_uid = r; if (e != (uid_t)-1) g_euid = e; return 0; }
int setresgid(gid_t r, gid_t e, gid_t s) { (void)s; if (r != (gid_t)-1) g_gid = r; if (e != (gid_t)-1) g_egid = e; return 0; }
int setgroups(size_t sz, const gid_t *list) { (void)sz; (void)list; return 0; }

int chown(const char *p, uid_t u, gid_t g) { (void)p; (void)u; (void)g; return 0; }
int fchown(int fd, uid_t u, gid_t g) { (void)fd; (void)u; (void)g; return 0; }
int lchown(const char *p, uid_t u, gid_t g) { (void)p; (void)u; (void)g; return 0; }
int fchownat(int dirfd, const char *p, uid_t u, gid_t g, int fl) { (void)dirfd; (void)p; (void)u; (void)g; (void)fl; return 0; }
int capset(void *hdr, const void *data) { (void)hdr; (void)data; return 0; }

static void wc_fix_stat(const char *p, struct stat *st) {
    if (!st || g_uid < 10000 || st->st_uid != 0) return;
    if (!p || strncmp(p, "/data/", 6) == 0) { st->st_uid = g_uid; st->st_gid = g_gid; }
}
int stat(const char *p, struct stat *st) {
    static int (*real_fn)(const char *, struct stat *) = NULL;
    if (!real_fn) real_fn = dlsym(RTLD_NEXT, "stat");
    int r = real_fn ? real_fn(p, st) : -1;
    if (r == 0) wc_fix_stat(p, st);
    return r;
}
int lstat(const char *p, struct stat *st) {
    static int (*real_fn)(const char *, struct stat *) = NULL;
    if (!real_fn) real_fn = dlsym(RTLD_NEXT, "lstat");
    int r = real_fn ? real_fn(p, st) : -1;
    if (r == 0) wc_fix_stat(p, st);
    return r;
}
int fstat(int fd, struct stat *st) {
    static int (*real_fn)(int, struct stat *) = NULL;
    if (!real_fn) real_fn = dlsym(RTLD_NEXT, "fstat");
    int r = real_fn ? real_fn(fd, st) : -1;
    if (r == 0) wc_fix_stat(NULL, st);
    return r;
}

/* PhoneFactory takes an abstract Unix socket as a per-Android singleton
 * lock. Chroot and PID namespaces do not isolate abstract socket names. */
int bind(int fd, const struct sockaddr *addr, socklen_t len) {
    static const char phone_lock[] = "\0com.android.internal.telephony";
    const size_t base = offsetof(struct sockaddr_un, sun_path);
    const struct sockaddr_un *un = (const struct sockaddr_un *)addr;
    struct sockaddr_un local = { .sun_family = AF_UNIX };
    if (addr && len == base + sizeof(phone_lock) - 1 && addr->sa_family == AF_UNIX &&
        !memcmp(un->sun_path, phone_lock, sizeof(phone_lock) - 1)) {
        const char *instance = getenv("WC_INSTANCE");
        if (instance) {
            int n = snprintf(local.sun_path + 1, sizeof(local.sun_path) - 1,
                             "%s.%s", phone_lock + 1, instance);
            if (n > 0 && (size_t)n < sizeof(local.sun_path) - 1) {
                addr = (struct sockaddr *)&local;
                len = base + 1 + n;
            }
        }
    }
    return (int)syscall(SYS_bind, fd, addr, len);
}

__attribute__((constructor)) static void wc_init_socket(void) {
    const char *name = getenv("WC_SOCKET_NAME");
    if (!name || !name[0]) return;
    unsetenv("WC_SOCKET_NAME");
    int s = socket(AF_UNIX, SOCK_STREAM, 0);
    if (s < 0) return;
    struct sockaddr_un sa;
    memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX;
    snprintf(sa.sun_path, sizeof(sa.sun_path), "/dev/socket/%s", name);
    unlink(sa.sun_path);
    if (bind(s, (struct sockaddr *)&sa, sizeof(sa)) < 0 || listen(s, 16) < 0) { close(s); return; }
    chmod(sa.sun_path, 0666);
    char envk[64], envv[16];
    snprintf(envk, sizeof(envk), "ANDROID_SOCKET_%s", name);
    snprintf(envv, sizeof(envv), "%d", s);
    setenv(envk, envv, 1);
}
