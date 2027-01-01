#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

/* Gingerbread SurfaceFlinger opens these nodes in turn and waits for one
 * byte per transition. Regular files return EOF immediately and spin.
 * Keep both ends open so a quick wake isn't lost during screen release. */
static const char *const paths[] = {
    "/sys/power/wait_for_fb_sleep", "/sys/power/wait_for_fb_wake"
};
static int events[2] = { -1, -1 };
static int awake = 1;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

__attribute__((constructor)) static void init_display_events(void) {
    for (int i = 0; i < 2; ++i) {
        struct stat st;
        if (syscall(SYS_mknodat, AT_FDCWD, paths[i], S_IFIFO | 0600, 0) < 0 && errno != EEXIST) {
            perror(paths[i]);
            continue;
        }
        if (lstat(paths[i], &st) == 0 && S_ISFIFO(st.st_mode))
            events[i] = open(paths[i], O_RDWR | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
    }
}

/* libhardware_legacy normally writes to the emulator's absent qemud. */
int set_screen_state(int on) {
    int result = 0;
    on = !!on;
    pthread_mutex_lock(&lock);
    if (awake != on) {
        ssize_t n;
        do { n = write(events[on], "1", 1); } while (n < 0 && errno == EINTR);
        if (n == 1) awake = on;
        else result = -1;
    }
    pthread_mutex_unlock(&lock);
    return result;
}

/* Jelly Bean 4.1 (API 16) PowerManagerService uses libsuspend instead of set_screen_state. */
int autosuspend_enable(void)  { return set_screen_state(0); }
int autosuspend_disable(void) { return set_screen_state(1); }
