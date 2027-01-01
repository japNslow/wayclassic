#include "../display/audio_level.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void) {
    wc_level state = { .gain = 8 };
    int16_t quiet[] = {830, -415, 0, 0};
    level_pcm(&state, quiet, 2, 2, 44100);
    assert(quiet[0] == 6640 && quiet[1] == -3320 && !quiet[2] && !quiet[3]);
    int16_t loud[] = {INT16_MIN, INT16_MAX};
    level_pcm(&state, loud, 1, 2, 44100);
    assert(loud[0] < -28000 && loud[0] > -29200 && loud[1] > 28000);
    float held = state.gain;
    int16_t silence[44100] = {0};
    level_pcm(&state, silence, 4410, 1, 44100);
    assert(state.gain == held);
    level_pcm(&state, silence, 44100, 1, 44100);
    assert(state.gain > held && state.gain < 4);
    level_pcm(&state, silence, 44100, 1, 44100);
    assert(state.gain == 8);
    int16_t a[] = {0, 1, -32768, 42, 5000, -22}, b[6];
    memcpy(b, a, sizeof(a));
    wc_level other = state;
    level_pcm(&state, a, 6, 1, 8000);
    level_pcm(&other, b, 2, 1, 8000);
    level_pcm(&other, b+2, 4, 1, 8000);
    assert(!memcmp(a, b, sizeof(a)));
    puts("PCM level tests passed");
}
