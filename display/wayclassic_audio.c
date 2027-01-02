#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <SDL2/SDL.h>
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#include <time.h>
#include "audio_level.h"

/* Optional tap. Never wait for the encoder in the playback thread. */
static struct sockaddr_un tap_addr = { .sun_family = AF_UNIX };
static unsigned stream_seq;

static void tap_pcm(int sock, unsigned stream, SDL_AudioStream *cvt,
                    const void *buf, int n, uint32_t queued, uint32_t bps) {
    if (sock < 0 || !cvt) return;
    if (n && SDL_AudioStreamPut(cvt, buf, n) < 0) return;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    uint64_t frame = ts.tv_sec * 44100ULL + ts.tv_nsec * 44100ULL / 1000000000
                   + queued * 44100ULL / bps;
    struct { uint64_t start, stream; uint8_t pcm[4096]; } packet;
    packet.stream = stream;
    while ((n = SDL_AudioStreamGet(cvt, packet.pcm, sizeof(packet.pcm))) > 0) {
        packet.start = frame;
        sendto(sock, &packet, 16 + n, MSG_DONTWAIT | MSG_NOSIGNAL,
               (struct sockaddr *)&tap_addr, sizeof(tap_addr));
        frame += n / 4;
    }
}

typedef struct {
    uint32_t sample_rate;
    uint32_t channels;
    uint32_t bits;
} wc_audio_hdr_t;

static volatile sig_atomic_t g_stop = 0;
static void on_sig(int s) { (void)s; g_stop = 1; }

static int read_exact(int fd, void *buf, size_t n) {
    uint8_t *p = (uint8_t *)buf;
    size_t got = 0;
    while (got < n) {
        ssize_t r = read(fd, p + got, n - got);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) return -1;
        got += (size_t)r;
    }
    return 0;
}

static void *client_thread(void *arg) {
    int fd = (int)(intptr_t)arg;
    int rcvbuf = 8192;
    setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &rcvbuf, sizeof(rcvbuf));
    wc_audio_hdr_t hdr;
    if (read_exact(fd, &hdr, sizeof(hdr)) != 0) { close(fd); return NULL; }
    if (hdr.sample_rate < 8000 || hdr.sample_rate > 192000 ||
        hdr.channels < 1 || hdr.channels > 2 || hdr.bits != 16) {
        close(fd);
        return NULL;
    }

    SDL_AudioSpec want, have;
    memset(&want, 0, sizeof(want));
    want.freq = (int)hdr.sample_rate;
    want.format = AUDIO_S16LSB;
    want.channels = (Uint8)hdr.channels;
    want.samples = 1024;
    SDL_AudioDeviceID dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
    if (!dev) {
        fprintf(stderr, "wayclassic-audio: SDL_OpenAudioDevice failed: %s\n", SDL_GetError());
        close(fd);
        return NULL;
    }
    SDL_PauseAudioDevice(dev, 0);
    fprintf(stderr, "wayclassic-audio: stream %uHz %uch (SDL %dHz %uch)\n",
            hdr.sample_rate, hdr.channels, have.freq, have.channels);

    uint32_t bps = (uint32_t)have.freq * (uint32_t)have.channels * 2u;
    uint32_t target_q = bps / 20u; /* ~50ms tight A/V sync buffer */
    uint32_t max_q = bps / 6u;     /* ~166ms cap */
    int tap = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    unsigned stream = __atomic_add_fetch(&stream_seq, 1, __ATOMIC_RELAXED);
    SDL_AudioStream *cvt = SDL_NewAudioStream(have.format, have.channels, have.freq,
                                               AUDIO_S16LSB, 2, 44100);
    wc_level level = { .gain = 8.0f };
    const char *mode = getenv("WAYCLASSIC_LEVEL");
    int leveling = !mode || strcmp(mode, "0") != 0;
    int16_t samples[1024];
    uint8_t *buf = (uint8_t *)samples;
    size_t pending = 0, align = have.channels * 2;
    while (!g_stop) {
        ssize_t n = read(fd, buf + pending, sizeof(samples) - pending);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        while (!g_stop && SDL_GetQueuedAudioSize(dev) > target_q) {
            usleep(4000);
        }
        if (SDL_GetQueuedAudioSize(dev) > max_q) SDL_ClearQueuedAudio(dev);
        /* SOCK_STREAM may split an interleaved sample between reads. */
        n += pending;
        pending = n % align;
        n -= pending;
        if (leveling) level_pcm(&level, samples, n / align, have.channels, have.freq);
        uint32_t queued = SDL_GetQueuedAudioSize(dev);
        if (n && SDL_QueueAudio(dev, buf, (Uint32)n) == 0)
            tap_pcm(tap, stream, cvt, buf, (int)n, queued, bps);
        if (pending) memmove(buf, buf + n, pending);
    }
    if (cvt) {
        SDL_AudioStreamFlush(cvt);
        tap_pcm(tap, stream, cvt, buf, 0, SDL_GetQueuedAudioSize(dev), bps);
        SDL_FreeAudioStream(cvt);
    }
    if (tap >= 0) close(tap);
    /* EOF is HAL standby, not a flush. Preserve the tail of short UI sounds. */
    for (int i = 0; !g_stop && i < 75 && SDL_GetQueuedAudioSize(dev); ++i)
        SDL_Delay(4);
    SDL_CloseAudioDevice(dev);
    close(fd);
    return NULL;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: wayclassic-audio <audio-sock>\n");
        return 2;
    }
    signal(SIGPIPE, SIG_IGN);
    signal(SIGINT, on_sig);
    signal(SIGTERM, on_sig);
    if (SDL_Init(SDL_INIT_AUDIO) != 0) {
        fprintf(stderr, "wayclassic-audio: SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    const char *sock_path = argv[1];
    snprintf(tap_addr.sun_path, sizeof(tap_addr.sun_path), "%s.rec", sock_path);
    unlink(sock_path);
    int srv = socket(AF_UNIX, SOCK_STREAM, 0);
    if (srv < 0) { perror("socket"); return 1; }
    struct sockaddr_un sa;
    memset(&sa, 0, sizeof(sa));
    sa.sun_family = AF_UNIX;
    strncpy(sa.sun_path, sock_path, sizeof(sa.sun_path) - 1);
    if (bind(srv, (struct sockaddr *)&sa, sizeof(sa)) < 0) { perror("bind"); return 1; }
    chmod(sock_path, 0666);
    if (listen(srv, 8) < 0) { perror("listen"); return 1; }
    fprintf(stderr, "wayclassic-audio: listening on %s (SDL2 %s)\n", sock_path, SDL_GetCurrentAudioDriver());
    while (!g_stop) {
        int cli = accept(srv, NULL, NULL);
        if (cli < 0) { if (errno == EINTR) continue; break; }
        pthread_t th;
        if (pthread_create(&th, NULL, client_thread, (void *)(intptr_t)cli) == 0) pthread_detach(th);
        else close(cli);
    }
    close(srv);
    unlink(sock_path);
    SDL_Quit();
    return 0;
}
