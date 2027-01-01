#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define HARDWARE_MODULE_TAG 0x484d4f44U
#define HARDWARE_DEVICE_TAG 0x48444556U
#define SENSOR_TYPE_ACCELEROMETER 1
#define SENSOR_STATUS_ACCURACY_HIGH 3

typedef struct hw_module hw_module_t;
typedef struct hw_device hw_device_t;
typedef struct { int (*open)(const hw_module_t *m, const char *id, hw_device_t **dev); } hw_module_methods_t;
struct hw_module { uint32_t tag; uint16_t module_api_version, hal_api_version; const char *id, *name, *author; hw_module_methods_t *methods; void *dso; unsigned long reserved[25]; };
struct hw_device { uint32_t tag, version; hw_module_t *module; unsigned long reserved[12]; int (*close)(hw_device_t *dev); };

typedef struct {
    const char *name;
    const char *vendor;
    int version;
    int handle;
    int type;
    float maxRange;
    float resolution;
    float power;
    int32_t minDelay;
    void *reserved[8];
} sensor_t;

typedef struct {
    int32_t version;
    int32_t sensor;
    int32_t type;
    int32_t reserved0;
    int64_t timestamp;
    union {
        float data[16];
        struct { float x, y, z; int8_t status; uint8_t reserved[3]; } acceleration;
    };
    uint32_t reserved1[4];
} sensors_event_t;

typedef struct sensors_poll_device {
    hw_device_t common;
    int (*activate)(struct sensors_poll_device *dev, int handle, int enabled);
    int (*setDelay)(struct sensors_poll_device *dev, int handle, int64_t ns);
    int (*poll)(struct sensors_poll_device *dev, sensors_event_t *data, int count);
} sensors_poll_device_t;

typedef struct {
    hw_module_t common;
    int (*get_sensors_list)(void *module, const sensor_t **list);
} sensors_module_t;

typedef struct {
    sensors_poll_device_t dev;
    volatile int enabled;
    int64_t delay_us;
} wc_sensors_t;

static const sensor_t g_sensor_list[1] = {{
    .name = "WayClassic 3-axis Accelerometer",
    .vendor = "wayclassic",
    .version = 1,
    .handle = 1,
    .type = SENSOR_TYPE_ACCELEROMETER,
    .maxRange = 19.6133f,
    .resolution = 0.01f,
    .power = 0.25f,
    .minDelay = 20000,
}};

static int read_rot_deg(void) {
    char buf[16];
    int fd = open("/dev/wc_run/rotation", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0) return 0;
    buf[n] = '\0';
    return atoi(buf);
}

static int wc_activate(sensors_poll_device_t *dev, int handle, int enabled) {
    (void)handle;
    wc_sensors_t *s = (wc_sensors_t *)dev;
    __atomic_store_n(&s->enabled, enabled ? 1 : 0, __ATOMIC_RELAXED);
    return 0;
}

static int wc_set_delay(sensors_poll_device_t *dev, int handle, int64_t ns) {
    (void)handle;
    wc_sensors_t *s = (wc_sensors_t *)dev;
    int64_t us = ns / 1000;
    if (us < 20000) us = 20000;
    if (us > 200000) us = 200000;
    s->delay_us = us;
    return 0;
}

static int wc_poll(sensors_poll_device_t *dev, sensors_event_t *data, int count) {
    wc_sensors_t *s = (wc_sensors_t *)dev;
    if (!data || count <= 0) return -EINVAL;
    while (!__atomic_load_n(&s->enabled, __ATOMIC_RELAXED)) usleep(100000);
    usleep((useconds_t)(s->delay_us > 0 ? s->delay_us : 66000));
    int deg = read_rot_deg();
    float ax = 0.0f, ay = 9.80665f, az = 0.0f;
    if (deg == 270) { ax = 9.80665f; ay = 0.0f; }
    else if (deg == 90) { ax = -9.80665f; ay = 0.0f; }
    else if (deg == 180) { ax = 0.0f; ay = -9.80665f; }
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    memset(&data[0], 0, sizeof(sensors_event_t));
    data[0].version = (int32_t)sizeof(sensors_event_t);
    data[0].sensor = 1;
    data[0].type = SENSOR_TYPE_ACCELEROMETER;
    data[0].timestamp = (int64_t)ts.tv_sec * 1000000000LL + ts.tv_nsec;
    data[0].acceleration.x = ax;
    data[0].acceleration.y = ay;
    data[0].acceleration.z = az;
    data[0].acceleration.status = SENSOR_STATUS_ACCURACY_HIGH;
    return 1;
}

static int wc_close(hw_device_t *dev) { free(dev); return 0; }
static int wc_list(void *m, const sensor_t **list) { (void)m; *list = g_sensor_list; return 1; }

static int wc_open(const hw_module_t *m, const char *id, hw_device_t **dev) {
    (void)id;
    wc_sensors_t *s = calloc(1, sizeof(*s));
    if (!s) return -ENOMEM;
    s->delay_us = 66000;
    s->dev.common.tag = HARDWARE_DEVICE_TAG;
    s->dev.common.version = 0;
    s->dev.common.module = (hw_module_t *)m;
    s->dev.common.close = wc_close;
    s->dev.activate = wc_activate;
    s->dev.setDelay = wc_set_delay;
    s->dev.poll = wc_poll;
    *dev = &s->dev.common;
    return 0;
}

static hw_module_methods_t wc_sensors_methods = { .open = wc_open };
__attribute__((visibility("default")))
sensors_module_t HMI = {
    .common = {
        .tag = HARDWARE_MODULE_TAG, .module_api_version = 0x0100, .hal_api_version = 0,
        .id = "sensors", .name = "wayclassic sensors", .author = "wayclassic",
        .methods = &wc_sensors_methods,
    },
    .get_sensors_list = wc_list,
};
