#pragma once

#include <math.h>
#include <stdint.h>

/* Generate both short effects once, before the first frame. The DSP can
 * then trigger them immediately, independently of the queued engine audio. */
enum { AUDIO_RATE = 16384, HORN_SAMPLES = 6656, SHUTTER_SAMPLES = 2048 };

static inline float synth_ramp(float t) {
    if (t <= 0) return 0;
    if (t >= 1) return 1;
    return t * t * (3 - 2 * t);
}

static inline void synth_horn(int16_t *out) {
    /* A steel diaphragm has a bright, asymmetric pulse. Tabulate one
     * cycle so only the small table needs trigonometry. */
    float wave[256], dc = 0;
    for (int i = 0; i < 256; ++i) {
        float a = i * (6.283185307f / 256);
        float s = .84f * sinf(a) + .56f * sinf(2 * a + .3f) + .38f * sinf(3 * a + 1.2f) +
                  .21f * sinf(4 * a) + .16f * sinf(5 * a + 1.f) + .10f * sinf(6 * a + .7f);
        wave[i] = s / (1 + .4f * fabsf(s));
        dc += wave[i] / 256;
    }
    for (int i = 0; i < 256; ++i)
        wave[i] -= dc;
    /* Two slightly detuned horns, each with its own pickup and ring-down.
     * The higher diaphragm comes in late and loses pressure first. */
    float a = 0, b = 0;
    for (int i = 0; i < HORN_SAMPLES; ++i) {
        float t = (float)i / AUDIO_RATE;
        float low = synth_ramp(t / .015f), high = synth_ramp((t - .011f) / .019f);
        float tail = synth_ramp((.405f - t) / .088f);
        float short_tail = synth_ramp((.388f - t) / .080f);
        a += (398.f - 32 * (1 - low) - 11 * (1 - tail)) * (256.f / AUDIO_RATE);
        b += (504.f - 44 * (1 - high) - 16 * (1 - short_tail)) * (256.f / AUDIO_RATE);
        if (a >= 256) a -= 256;
        if (b >= 256) b -= 256;
        out[i] = (int16_t)(5100 * low * tail * wave[(int)a] + 4350 * high * short_tail * wave[(int)b]);
    }
}

static inline void synth_shutter(int16_t *out) {
    /* Curtain, latch, then return spring. A short noise impulse excites
     * two resonances in the camera body. Each burst decays independently. */
    uint32_t seed = 17;
    float env = 0, previous = 0, a = 0, b = 0, c = 0, d = 0;
    for (int i = 0; i < SHUTTER_SAMPLES; ++i) {
        if (i == 1) env = 1.18f;
        if (i == 218) env = .29f;
        if (i == 842) env = 1.25f;
        if (i == 1130) env = .23f;
        seed = seed * 1664525u + 1013904223u;
        float noise = (seed >> 16) / 32768.f - 1.f;
        float tick = (noise - previous) * env;
        previous = noise;
        env *= .979f;
        float bright = 1.47f * a - .974f * b + tick;
        float body = 1.91f * c - .98f * d + tick;
        b = a;
        a = bright;
        d = c;
        c = body;
        out[i] = (int16_t)((1300 * tick + 1320 * bright + 1340 * body) *
                           synth_ramp((SHUTTER_SAMPLES - i - 1) * (1.f / 100)));
    }
}
