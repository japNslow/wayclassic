#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <sys/time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#define HARDWARE_MODULE_TAG 0x484d4f44U
#define HARDWARE_DEVICE_TAG 0x48444556U
#define AUDIO_DEVICE_API_VERSION_1_0 0x0100U
#define AUDIO_DEVICE_API_VERSION_2_0 0x0200U
#define AUDIO_FORMAT_PCM_16_BIT 0x1U
#define AUDIO_CHANNEL_OUT_STEREO 0x3U
#define AUDIO_OUTPUT_FLAG_FAST 0x4U

typedef struct hw_module hw_module_t;
typedef struct hw_device hw_device_t;
typedef struct { int (*open)(const hw_module_t *m, const char *id, hw_device_t **dev); } hw_module_methods_t;
struct hw_module { uint32_t tag; uint16_t module_api_version, hal_api_version; const char *id, *name, *author; hw_module_methods_t *methods; void *dso; unsigned long reserved[25]; };
struct hw_device { uint32_t tag, version; hw_module_t *module; unsigned long reserved[12]; int (*close)(hw_device_t *dev); };

typedef struct { uint32_t sample_rate, channel_mask; int format; } audio_config_t;
typedef struct audio_stream audio_stream_t;
struct audio_stream {
    uint32_t (*get_sample_rate)(const audio_stream_t *);
    int (*set_sample_rate)(audio_stream_t *, uint32_t);
    size_t (*get_buffer_size)(const audio_stream_t *);
    uint32_t (*get_channels)(const audio_stream_t *);
    int (*get_format)(const audio_stream_t *);
    int (*set_format)(audio_stream_t *, int);
    int (*standby)(audio_stream_t *);
    int (*dump)(const audio_stream_t *, int);
    uint32_t (*get_device)(const audio_stream_t *);
    int (*set_device)(audio_stream_t *, uint32_t);
    int (*set_parameters)(audio_stream_t *, const char *);
    char *(*get_parameters)(const audio_stream_t *, const char *);
    int (*add_audio_effect)(const audio_stream_t *, void *);
    int (*remove_audio_effect)(const audio_stream_t *, void *);
};
typedef struct audio_stream_out {
    audio_stream_t common;
    uint32_t (*get_latency)(const struct audio_stream_out *);
    int (*set_volume)(struct audio_stream_out *, float, float);
    ssize_t (*write)(struct audio_stream_out *, const void *, size_t);
    int (*get_render_position)(const struct audio_stream_out *, uint32_t *);
    int (*get_next_write_timestamp)(const struct audio_stream_out *, int64_t *);
    int (*set_callback)(struct audio_stream_out *, void *, void *);
    int (*pause)(struct audio_stream_out *);
    int (*resume)(struct audio_stream_out *);
    int (*drain)(struct audio_stream_out *, int);
    int (*flush)(struct audio_stream_out *);
    int (*get_presentation_position)(const struct audio_stream_out *, uint64_t *, struct timespec *);
    void *_vendor_pad[4]; /* room for vendor/CAF stream_out extensions before private fields */
    /* WayClassic private fields */
    int sock_fd;
    uint32_t rate, channels;
    uint64_t frames_written;
} wc_stream_out_t;

typedef struct audio_stream_in {
    audio_stream_t common;
    int (*set_gain)(struct audio_stream_in *, float);
    ssize_t (*read)(struct audio_stream_in *, void *, size_t);
    uint32_t (*get_input_frames_lost)(struct audio_stream_in *);
} wc_stream_in_t;

typedef struct audio_hw_device {
    hw_device_t common;
    uint32_t (*get_supported_devices)(const struct audio_hw_device *);
    int (*init_check)(const struct audio_hw_device *);
    int (*set_voice_volume)(struct audio_hw_device *, float);
    int (*set_master_volume)(struct audio_hw_device *, float);
    int (*get_master_volume)(struct audio_hw_device *, float *);
    int (*set_mode)(struct audio_hw_device *, int);
    int (*set_mic_mute)(struct audio_hw_device *, bool);
    int (*get_mic_mute)(const struct audio_hw_device *, bool *);
    int (*set_parameters)(struct audio_hw_device *, const char *);
    char *(*get_parameters)(const struct audio_hw_device *, const char *);
    size_t (*get_input_buffer_size)(const struct audio_hw_device *, const audio_config_t *);
    int (*open_output_stream)(struct audio_hw_device *, int, uint32_t, int, audio_config_t *, wc_stream_out_t **);
    void (*close_output_stream)(struct audio_hw_device *, wc_stream_out_t *);
    int (*open_input_stream)(struct audio_hw_device *, int, uint32_t, audio_config_t *, wc_stream_in_t **);
    void (*close_input_stream)(struct audio_hw_device *, wc_stream_in_t *);
    int (*dump)(const struct audio_hw_device *, int);
    int (*set_master_mute)(struct audio_hw_device *, bool);
    int (*get_master_mute)(struct audio_hw_device *, bool *);
    bool mic_muted; /* private, after the v2.0 function table */
} audio_hw_device_t;

/* Qualcomm/Sony CAF Android 4.1-4.2 Audio HAL v1.0 inserts set_fm_volume at 0x54. */
typedef struct audio_hw_device_qcom_v1 {
    hw_device_t common;
    uint32_t (*get_supported_devices)(const struct audio_hw_device *);
    int (*init_check)(const struct audio_hw_device *);
    int (*set_voice_volume)(struct audio_hw_device *, float);
    int (*set_master_volume)(struct audio_hw_device *, float);
    int (*get_master_volume)(struct audio_hw_device *, float *);
    int (*set_fm_volume)(struct audio_hw_device *, float);
    int (*set_mode)(struct audio_hw_device *, int);
    int (*set_mic_mute)(struct audio_hw_device *, bool);
    int (*get_mic_mute)(const struct audio_hw_device *, bool *);
    int (*set_parameters)(struct audio_hw_device *, const char *);
    char *(*get_parameters)(const struct audio_hw_device *, const char *);
    size_t (*get_input_buffer_size)(const struct audio_hw_device *, const audio_config_t *);
    int (*open_output_stream)(struct audio_hw_device *, int, uint32_t, int, audio_config_t *, wc_stream_out_t **);
    void (*close_output_stream)(struct audio_hw_device *, wc_stream_out_t *);
    int (*open_input_stream)(struct audio_hw_device *, int, uint32_t, audio_config_t *, wc_stream_in_t **);
    void (*close_input_stream)(struct audio_hw_device *, wc_stream_in_t *);
    int (*dump)(const struct audio_hw_device *, int);
    void *_pad_align;
    bool mic_muted;
} audio_hw_device_qcom_v1_t;

_Static_assert(offsetof(audio_hw_device_t, mic_muted) == offsetof(audio_hw_device_qcom_v1_t, mic_muted), "mic_muted offset mismatch");

static int wc_connect_audio(uint32_t rate, uint32_t ch) {
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    struct sockaddr_un sa;
    memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX;
    strncpy(sa.sun_path, "/dev/wc_run/audio.sock", sizeof(sa.sun_path) - 1);
    if (connect(fd, (struct sockaddr *)&sa, sizeof(sa)) < 0) { close(fd); return -1; }
    /* Bound queued latency and never leave AudioFlinger stuck on a stalled host. */
    int size = 8192;
    struct timeval limit = { .tv_usec = 250000 };
    setsockopt(fd, SOL_SOCKET, SO_SNDBUF, &size, sizeof(size));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &limit, sizeof(limit));
    uint32_t hdr[3] = { rate, ch, 16 };
    if (send(fd, hdr, sizeof(hdr), MSG_NOSIGNAL) != (ssize_t)sizeof(hdr)) { close(fd); return -1; }
    return fd;
}

static uint32_t out_rate(const audio_stream_t *s) { return ((const wc_stream_out_t *)s)->rate; }
static int out_set_rate(audio_stream_t *s, uint32_t r) { (void)s; (void)r; return 0; }
static size_t out_buf_sz(const audio_stream_t *s) { (void)s; return 4096; }
static uint32_t out_ch(const audio_stream_t *s) { return ((const wc_stream_out_t *)s)->channels == 1 ? 1U : AUDIO_CHANNEL_OUT_STEREO; }
static int out_fmt(const audio_stream_t *s) { (void)s; return AUDIO_FORMAT_PCM_16_BIT; }
static int out_set_fmt(audio_stream_t *s, int f) { (void)s; (void)f; return 0; }
static int out_standby(audio_stream_t *s) {
    wc_stream_out_t *o = (wc_stream_out_t *)s;
    if (o->sock_fd >= 0) { close(o->sock_fd); o->sock_fd = -1; }
    return 0;
}
static int out_dump(const audio_stream_t *s, int fd) { (void)s; (void)fd; return 0; }
static uint32_t out_dev(const audio_stream_t *s) { (void)s; return 2; }
static int out_set_dev(audio_stream_t *s, uint32_t d) { (void)s; (void)d; return 0; }
static int out_set_param(audio_stream_t *s, const char *kv) { (void)s; (void)kv; return 0; }
static char *out_get_param(const audio_stream_t *s, const char *k) { (void)s; (void)k; return strdup(""); }
static int out_eff(const audio_stream_t *s, void *e) { (void)s; (void)e; return 0; }
static uint32_t out_latency(const wc_stream_out_t *o) { (void)o; return 45; }
static int out_vol(wc_stream_out_t *o, float l, float r) { (void)o; (void)l; (void)r; return -ENOSYS; }

static ssize_t out_write(wc_stream_out_t *o, const void *buf, size_t bytes) {
    if (o->sock_fd < 0) o->sock_fd = wc_connect_audio(o->rate, o->channels);
    uint32_t fsz = o->channels * 2u;
    if (o->sock_fd >= 0) {
        const uint8_t *p = (const uint8_t *)buf;
        size_t sent = 0;
        while (sent < bytes) {
            ssize_t r = send(o->sock_fd, p + sent, bytes - sent, MSG_NOSIGNAL);
            if (r < 0 && errno == EINTR) continue;
            if (r <= 0) { close(o->sock_fd); o->sock_fd = -1; break; }
            sent += (size_t)r;
        }
    }
    if (o->sock_fd < 0 && fsz > 0 && o->rate > 0) {
        usleep((useconds_t)((uint64_t)(bytes / fsz) * 1000000ULL / o->rate));
    }
    if (fsz > 0) o->frames_written += bytes / fsz;
    return (ssize_t)bytes;
}
static int out_render_pos(const wc_stream_out_t *o, uint32_t *dsp) { if (dsp) *dsp = (uint32_t)o->frames_written; return 0; }
static int out_next_ts(const wc_stream_out_t *o, int64_t *ts) { (void)o; (void)ts; return -ENOSYS; }
static int out_pres_pos(const wc_stream_out_t *o, uint64_t *frames, struct timespec *ts) {
    if (frames) *frames = o->frames_written;
    if (ts) clock_gettime(CLOCK_MONOTONIC, ts);
    return 0;
}
static int out_noop(wc_stream_out_t *o) { (void)o; return 0; }

static int guest_api(void) {
    const char *v = getenv("WAYCLASSIC_API");
    return (v && *v) ? atoi(v) : 19;
}
static uint32_t adev_supported_devices(const audio_hw_device_t *d) { (void)d; return 0x0bf01c7fU; }
static int adev_ok(const audio_hw_device_t *d) { (void)d; return 0; }
static int adev_f(audio_hw_device_t *d, float v) { (void)d; (void)v; return 0; }
static int adev_gf(audio_hw_device_t *d, float *v) { (void)d; (void)v; return -ENOSYS; }
static int adev_i(audio_hw_device_t *d, int v) { (void)d; (void)v; return 0; }
/* KitKat passes a one-byte bool, immediately adjacent to the lock guard on Samsung. */
static int adev_set_mic_mute(audio_hw_device_t *d, bool mute) {
    __atomic_store_n(&d->mic_muted, mute, __ATOMIC_RELAXED);
    return 0;
}
static int adev_get_mic_mute(const audio_hw_device_t *d, bool *mute) {
    if (!mute) return -EINVAL;
    *mute = __atomic_load_n(&d->mic_muted, __ATOMIC_RELAXED);
    return 0;
}
static int adev_set_master_mute(audio_hw_device_t *d, bool mute) { (void)d; (void)mute; return -ENOSYS; }
static int adev_set_master_volume(audio_hw_device_t *d, float v) { (void)d; (void)v; return -ENOSYS; }
static int adev_gm(audio_hw_device_t *d, bool *v) { (void)d; (void)v; return -ENOSYS; }
static int adev_sp(audio_hw_device_t *d, const char *kv) { (void)d; (void)kv; return 0; }
static char *adev_gp(const audio_hw_device_t *d, const char *k) { (void)d; (void)k; return strdup(""); }
static size_t adev_in_sz(const audio_hw_device_t *d, const audio_config_t *c) { (void)d; (void)c; return 320; }
static int adev_dump(const audio_hw_device_t *d, int fd) { (void)d; (void)fd; return 0; }

static int adev_open_out(audio_hw_device_t *d, int h, uint32_t devs, int fl, audio_config_t *cfg, wc_stream_out_t **out) {
    (void)d; (void)h; (void)devs;
    /* The bridge only carries signed PCM. Never play offloaded MP3/AAC as PCM. */
    if (!out || (cfg && cfg->format && cfg->format != AUDIO_FORMAT_PCM_16_BIT)) return -EINVAL;
    wc_stream_out_t *o = calloc(1, sizeof(*o));
    if (!o) return -ENOMEM;
    o->sock_fd = -1;
    o->rate = (cfg && cfg->sample_rate) ? cfg->sample_rate : 44100;
    /* TouchWiz lists 8000 first for FAST. Let the mixer feed UI sounds
     * at the native speaker rate instead of downsampling to telephone audio. */
    if (fl & AUDIO_OUTPUT_FLAG_FAST) o->rate = 44100;
    o->channels = (cfg && cfg->channel_mask == 1) ? 1 : 2;
    if (cfg) {
        cfg->sample_rate = o->rate;
        if (!cfg->channel_mask) cfg->channel_mask = AUDIO_CHANNEL_OUT_STEREO;
        if (!cfg->format) cfg->format = AUDIO_FORMAT_PCM_16_BIT;
    }
    o->common.get_sample_rate = out_rate; o->common.set_sample_rate = out_set_rate;
    o->common.get_buffer_size = out_buf_sz; o->common.get_channels = out_ch;
    o->common.get_format = out_fmt; o->common.set_format = out_set_fmt;
    o->common.standby = out_standby; o->common.dump = out_dump;
    o->common.get_device = out_dev; o->common.set_device = out_set_dev;
    o->common.set_parameters = out_set_param; o->common.get_parameters = out_get_param;
    o->common.add_audio_effect = out_eff; o->common.remove_audio_effect = out_eff;
    o->get_latency = out_latency; o->set_volume = out_vol; o->write = out_write;
    o->get_render_position = out_render_pos;
    if (guest_api() >= 19) {
        o->get_next_write_timestamp = out_next_ts;
        o->pause = out_noop; o->resume = out_noop; o->flush = out_noop;
        o->get_presentation_position = out_pres_pos;
    }
    *out = o;
    return 0;
}
static void adev_close_out(audio_hw_device_t *d, wc_stream_out_t *o) { (void)d; if (o) { out_standby(&o->common); free(o); } }
static int adev_open_in(audio_hw_device_t *d, int h, uint32_t dv, audio_config_t *c, wc_stream_in_t **in) { (void)d;(void)h;(void)dv;(void)c;(void)in; return -ENOSYS; }
static void adev_close_in(audio_hw_device_t *d, wc_stream_in_t *in) { (void)d; free(in); }
static int adev_close(hw_device_t *dev) { free(dev); return 0; }

static int wc_audio_open(const hw_module_t *m, const char *id, hw_device_t **dev) {
    if (!id || strcmp(id, "audio_hw_if") != 0) return -EINVAL;
    int api = guest_api();
    if (api < 19 && dlsym(RTLD_DEFAULT, "_ZN7android12AudioFlinger11setFmVolumeEf") != NULL) {
        audio_hw_device_qcom_v1_t *q = calloc(1, sizeof(*q));
        if (!q) return -ENOMEM;
        q->common.tag = HARDWARE_DEVICE_TAG; q->common.version = AUDIO_DEVICE_API_VERSION_1_0;
        q->common.module = (hw_module_t *)m; q->common.close = adev_close;
        q->get_supported_devices = adev_supported_devices; q->init_check = adev_ok;
        q->set_voice_volume = adev_f; q->set_master_volume = adev_set_master_volume;
        q->get_master_volume = adev_gf; q->set_fm_volume = adev_f; q->set_mode = adev_i;
        q->set_mic_mute = adev_set_mic_mute; q->get_mic_mute = adev_get_mic_mute;
        q->set_parameters = adev_sp; q->get_parameters = adev_gp;
        q->get_input_buffer_size = adev_in_sz; q->open_output_stream = adev_open_out;
        q->close_output_stream = adev_close_out; q->open_input_stream = adev_open_in;
        q->close_input_stream = adev_close_in; q->dump = adev_dump;
        *dev = &q->common;
        return 0;
    }
    audio_hw_device_t *a = calloc(1, sizeof(*a));
    if (!a) return -ENOMEM;
    a->common.tag = HARDWARE_DEVICE_TAG;
    a->common.version = (api >= 19) ? AUDIO_DEVICE_API_VERSION_2_0 : AUDIO_DEVICE_API_VERSION_1_0;
    a->common.module = (hw_module_t *)m; a->common.close = adev_close;
    a->get_supported_devices = adev_supported_devices;
    a->init_check = adev_ok; a->set_voice_volume = adev_f; a->set_master_volume = adev_set_master_volume;
    a->get_master_volume = adev_gf; a->set_mode = adev_i; a->set_mic_mute = adev_set_mic_mute;
    a->get_mic_mute = adev_get_mic_mute; a->set_parameters = adev_sp; a->get_parameters = adev_gp;
    a->get_input_buffer_size = adev_in_sz; a->open_output_stream = adev_open_out;
    a->close_output_stream = adev_close_out; a->open_input_stream = adev_open_in;
    a->close_input_stream = adev_close_in; a->dump = adev_dump;
    a->set_master_mute = adev_set_master_mute; a->get_master_mute = adev_gm;
    *dev = &a->common;
    return 0;
}
static hw_module_methods_t wc_audio_methods = { .open = wc_audio_open };
__attribute__((visibility("default")))
hw_module_t HMI = {
    .tag = HARDWARE_MODULE_TAG, .module_api_version = 0x0100, .hal_api_version = 0,
    .id = "audio", .name = "wayclassic audio", .author = "wayclassic", .methods = &wc_audio_methods,
};
