#define _GNU_SOURCE
#include <errno.h>
#include <sys/types.h>

/* Prevent guest Android services from rebooting the host or failing on privileged mounts. */
int reboot(int cmd) {
    (void)cmd;
    return 0;
}

int mount(const char *src, const char *target, const char *fstype, unsigned long flags, const void *data) {
    (void)src; (void)target; (void)fstype; (void)flags; (void)data;
    return 0;
}

int umount2(const char *target, int flags) {
    (void)target; (void)flags;
    return 0;
}
