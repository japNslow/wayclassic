#include "../guest/audio_wc.c"
#include "../guest/binder_buffers.h"
#include <assert.h>

static void check_audio(void) {
    hw_device_t *hw = NULL;
    assert(HMI.methods->open(&HMI, "audio_hw_if", &hw) == 0);
    audio_hw_device_t *dev = (audio_hw_device_t *)hw;
    struct { bool mute; uint8_t guard[3]; } state = { true, { 11, 22, 33 } };
    assert(!dev->get_mic_mute(dev, &state.mute) && !state.mute);
    assert(!dev->set_mic_mute(dev, true));
    assert(!dev->get_mic_mute(dev, &state.mute) && state.mute);
    assert(!memcmp(state.guard, (uint8_t[]){11, 22, 33}, 3));

    wc_stream_out_t *out = NULL;
    audio_config_t cfg = { .sample_rate = 8000 };
    assert(!dev->open_output_stream(dev, 1, 2, AUDIO_OUTPUT_FLAG_FAST, &cfg, &out));
    assert(cfg.sample_rate == 44100 && cfg.channel_mask == 3 && cfg.format == 1);
    int pair[2];
    assert(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
    out->sock_fd = pair[0];
    int16_t pcm[] = { 11, -22, 33, -44 }, recv_pcm[4];
    assert(out->write(out, pcm, sizeof pcm) == sizeof pcm);
    assert(read(pair[1], recv_pcm, sizeof pcm) == sizeof pcm);
    assert(!memcmp(pcm, recv_pcm, sizeof pcm));
    close(pair[1]);
    assert(out->write(out, pcm, sizeof pcm) == sizeof pcm);
    assert(out->sock_fd == -1);
    dev->close_output_stream(dev, out);
    cfg.format = 0x1000000; /* MP3 */
    assert(dev->open_output_stream(dev, 1, 2, 0, &cfg, &out) == -EINVAL);
    hw->close(hw);
}

static void check_parcel_lifetime(void) {
    static uint8_t mapping[2048];
    g_arena = mapping;
    g_arena_sz = sizeof mapping;
    uint8_t *held = b_alloc(16, 123);
    assert(held);
    memset(held, 0xaa, 16);
    for (unsigned i = 1; i <= 256; ++i) {
        uint8_t *p = b_alloc(32, 1000 + i);
        assert(p);
        memset(p, 0xff, 32);
        assert(b_take_buf((uintptr_t)p) == 1000 + i);
    }
    for (int j = 0; j < 16; ++j) assert(held[j] == 0xaa);
    assert(!b_alloc(sizeof mapping, 2000));
    assert(b_take_buf((uintptr_t)held) == 123);
    assert(b_take_buf((uintptr_t)held) == 0);
    assert(b_alloc(sizeof mapping, 2001) == mapping);
    assert(b_take_buf((uintptr_t)mapping) == 2001);
}

int main(void) {
    check_audio();
    check_parcel_lifetime();
    puts("guest audio and Binder tests passed");
    return 0;
}
