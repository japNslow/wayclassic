#ifndef WC_AUDIO_LEVEL_H
#define WC_AUDIO_LEVEL_H
#include <stdint.h>
#include <stddef.h>

typedef struct {
    float gain;
    unsigned hold;
} wc_level;

/* Keep quiet Android effects audible without multiplying full-scale ringtones.
 * One envelope for both channels. The knee is at -30 dBFS, with ~1 dB headroom.
 * Hold for 180 ms, then restore at most 12 dB/s, including across socket reads. */
static inline void level_pcm(wc_level *state, int16_t *pcm, size_t frames,
                             unsigned channels, unsigned rate) {
    const float recovery = 1.0f + 1.38f / rate;
    for (size_t i = 0; i < frames; ++i) {
        int peak = 0;
        for (unsigned c = 0; c < channels; ++c) {
            int v = pcm[i * channels + c];
            if (v < 0) v = -v;
            if (v > peak) peak = v;
        }
        float limit = peak <= 1024 ? 8.0f : (8192.0f + .66f * (peak - 1024)) / peak;
        if (state->gain >= limit) {
            state->gain = limit;
            state->hold = peak > 1024 ? rate * 18 / 100 : 0;
        } else if (state->hold) {
            --state->hold;
        } else {
            state->gain *= recovery;
            if (state->gain > limit) state->gain = limit;
        }
        for (unsigned c = 0; c < channels; ++c)
            pcm[i * channels + c] = (int16_t)(pcm[i * channels + c] * state->gain);
    }
}
#endif
