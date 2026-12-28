#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <unistd.h>

/* Prevent guest Android services from rebooting the host or failing on privileged syscalls inside userns. */
int reboot(int cmd) { (void)cmd; return 0; }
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
