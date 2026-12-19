#include "synth.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

static int peak(const int16_t *data, int n) {
    int max = 0;
    for (int i = 0; i < n; ++i) {
        int level = abs(data[i]);
        if (level > max) max = level;
    }
    return max;
}

/* Project the steady portion onto one frequency. Distinguish paired
 * diaphragms and upper partials from the old single oscillator. */
static float tone(const int16_t *data, float hz) {
    double x = 0, y = 0;
    for (int i = 1024; i < 5120; ++i) {
        double a = i * hz * (6.283185307179586 / AUDIO_RATE);
        x += data[i] * cos(a);
        y += data[i] * sin(a);
    }
    return hypot(x, y) / 4096;
}

int main(void) {
    int16_t horn[HORN_SAMPLES + 1], shutter[SHUTTER_SAMPLES + 1];
    horn[HORN_SAMPLES] = shutter[SHUTTER_SAMPLES] = -11;
    synth_horn(horn);
    synth_shutter(shutter);
    assert(horn[HORN_SAMPLES] == -11 && shutter[SHUTTER_SAMPLES] == -11);
    assert(peak(horn, 64) < 1400 && peak(horn + HORN_SAMPLES - 128, 128) < 150);
    assert(tone(horn, 398) > 1200 && tone(horn, 504) > 1000);
    assert(tone(horn, 796) > 600 && tone(horn, 1512) > 300);
    assert(tone(horn, 440) < 150 && tone(horn, 0) < 100);
    assert(peak(shutter, 128) > 4000 && peak(shutter + 842, 128) > 6000);
    assert(peak(shutter + 600, 200) < 200 && peak(shutter + SHUTTER_SAMPLES - 256, 256) < 100);
    int a = peak(horn, HORN_SAMPLES), b = peak(shutter, SHUTTER_SAMPLES);
    /* Worst alignment of the three independently playing DSP channels. */
    assert(.65f * (20000 + a + b) < 32767);
    printf("Two-tone horn, shutter transients and DSP headroom passed (peaks %d, %d)\n", a, b);
}
