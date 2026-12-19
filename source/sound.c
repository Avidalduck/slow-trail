#include <3ds.h>
#include <math.h>
#include <string.h>
#include "sound.h"

/* Three short mono buffers keep the engine responsive without sample assets.
 * Older homebrew installations without DSP support can still drive silently. */
enum { RATE = 16384, BLOCK = 512, BUFS = 4 };
static ndspWaveBuf queue[BUFS];
static int16_t *samples;
static float phase, revs = 29, noise, honk, horn_phase;
static uint32_t state = 1;

void sound_start(void) {
    if (R_FAILED(ndspInit())) return;
    samples = linearAlloc(BUFS * BLOCK * sizeof(*samples));
    if (!samples) {
        ndspExit();
        return;
    }
    ndspChnReset(0);
    ndspChnSetRate(0, RATE);
    ndspChnSetInterp(0, NDSP_INTERP_LINEAR);
    ndspChnSetFormat(0, NDSP_FORMAT_MONO_PCM16);
    float mix[12] = {.65f, .65f};
    ndspChnSetMix(0, mix);
    memset(queue, 0, sizeof(queue));
    for (int i = 0; i < BUFS; i++) {
        queue[i].data_pcm16 = samples + i * BLOCK;
        queue[i].nsamples = BLOCK;
    }
}
void sound_update(float speed, float throttle, bool low, float depth, bool horn, bool winch) {
    if (!samples) return;
    if (horn) honk = .22f;
    float pace = fabsf(speed);
    float target = 29 + pace * (low ? 7.2f : 3.1f) + fabsf(throttle) * 8;
    for (int i = 0; i < BUFS; i++) {
        ndspWaveBuf *buf = &queue[i];
        if (buf->status != NDSP_WBUF_FREE && buf->status != NDSP_WBUF_DONE) continue;
        for (int s = 0; s < BLOCK; s++) {
            revs += (target - revs) * .00055f;
            phase += revs / RATE;
            if (phase >= 1) phase -= 1;
            state = state * 1664525u + 1013904223u;
            noise += .28f * (((state >> 16) / 32768.f - 1) - noise);
            float pulse = 1 - 4 * fabsf(phase - .5f);
            float rumble = (pulse * (1.4f - fabsf(pulse)) + (phase < .21f ? .42f : -.11f));
            float signal = rumble * (1120 + 85 * pace + 700 * fabsf(throttle)) +
                           noise * (160 + pace * (106 + 450 * depth));
            if (winch) signal += phase * 9 - (int)(phase * 9) > .5f ? 890 : -890;
            if (honk > 0) {
                horn_phase += 351.f / RATE;
                if (horn_phase >= 1) horn_phase -= 1;
                signal += 6300 * (1 - 4 * fabsf(horn_phase - .5f)) * fminf(1, honk * 23);
                honk -= 1.f / RATE;
            }
            buf->data_pcm16[s] = (int16_t)signal;
        }
        DSP_FlushDataCache(buf->data_pcm16, BLOCK * sizeof(int16_t));
        ndspChnWaveBufAdd(0, buf);
    }
}
void sound_stop(void) {
    if (samples) {
        ndspChnWaveBufClear(0);
        ndspExit();
        linearFree(samples);
        samples = NULL;
    }
}
