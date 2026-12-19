#include <3ds.h>
#include <math.h>
#include <string.h>
#include "sound.h"
#include "synth.h"

/* Four short mono buffers keep the engine responsive without sample assets.
 * Older homebrew installations without DSP support can still drive silently. */
enum { BLOCK = 512, BUFS = 4, MOTOR = 0, HORN = 1, SHUTTER = 2 };
static ndspWaveBuf queue[BUFS], horn_buf, shutter_buf;
static int16_t *samples;
static float phase, revs = 29, noise;
static uint32_t state = 1;

void sound_start(void) {
    if (R_FAILED(ndspInit())) return;
    samples = linearAlloc((BUFS * BLOCK + HORN_SAMPLES + SHUTTER_SAMPLES) * sizeof(*samples));
    if (!samples) {
        ndspExit();
        return;
    }
    for (int id = MOTOR; id <= SHUTTER; ++id) {
        ndspChnReset(id);
        ndspChnSetRate(id, AUDIO_RATE);
        ndspChnSetInterp(id, NDSP_INTERP_LINEAR);
        ndspChnSetFormat(id, NDSP_FORMAT_MONO_PCM16);
        float mix[12] = {.65f, .65f};
        ndspChnSetMix(id, mix);
    }
    horn_buf = (ndspWaveBuf){.data_pcm16 = samples + BUFS * BLOCK, .nsamples = HORN_SAMPLES};
    shutter_buf =
        (ndspWaveBuf){.data_pcm16 = horn_buf.data_pcm16 + HORN_SAMPLES, .nsamples = SHUTTER_SAMPLES};
    synth_horn(horn_buf.data_pcm16);
    synth_shutter(shutter_buf.data_pcm16);
    DSP_FlushDataCache(horn_buf.data_pcm16, (HORN_SAMPLES + SHUTTER_SAMPLES) * sizeof(*samples));
    memset(queue, 0, sizeof(queue));
    for (int i = 0; i < BUFS; i++) {
        queue[i].data_pcm16 = samples + i * BLOCK;
        queue[i].nsamples = BLOCK;
    }
}
static void trigger(int channel, ndspWaveBuf *buf) {
    if (samples && (buf->status == NDSP_WBUF_FREE || buf->status == NDSP_WBUF_DONE))
        ndspChnWaveBufAdd(channel, buf);
}
void sound_shutter(void) {
    trigger(SHUTTER, &shutter_buf);
}
static float rainfall, rumble_left, rumble_delay, low_noise;
static bool lightning;
void sound_weather(float rain, float flash) {
    rainfall = rain;
    if (flash > .35f && !lightning) rumble_delay = .72f;
    lightning = flash > .35f;
}
void sound_update(float speed, float throttle, bool low, float depth, bool horn, bool winch) {
    if (!samples) return;
    if (horn) trigger(HORN, &horn_buf);
    float pace = fabsf(speed);
    float target = 29 + pace * (low ? 7.2f : 3.1f) + fabsf(throttle) * 8;
    for (int i = 0; i < BUFS; i++) {
        ndspWaveBuf *buf = &queue[i];
        if (buf->status != NDSP_WBUF_FREE && buf->status != NDSP_WBUF_DONE) continue;
        for (int s = 0; s < BLOCK; s++) {
            revs += (target - revs) * .00055f;
            phase += revs / AUDIO_RATE;
            if (phase >= 1) phase -= 1;
            state = state * 1664525u + 1013904223u;
            noise += .28f * (((state >> 16) / 32768.f - 1) - noise);
            float pulse = 1 - 4 * fabsf(phase - .5f);
            float rumble = (pulse * (1.4f - fabsf(pulse)) + (phase < .21f ? .42f : -.11f));
            float signal = rumble * (1120 + 85 * pace + 700 * fabsf(throttle)) +
                           noise * (160 + pace * (106 + 450 * depth));
            if (rainfall > 0) signal += rainfall * (noise * 1110 + ((state >> 16) / 32768.f - 1) * 410);
            if (rumble_delay > 0 && (rumble_delay -= 1.f / AUDIO_RATE) <= 0) rumble_left = 1;
            if (rumble_left > 0) {
                low_noise += .034f * (noise - low_noise);
                signal += low_noise * 22800 * rumble_left;
                rumble_left -= .45f / AUDIO_RATE;
            }
            if (winch) signal += phase * 9 - (int)(phase * 9) > .5f ? 890 : -890;
            /* Leave headroom for a horn and a shutter on top of a deep ford. */
            if (fabsf(signal) > 15000.f) {
                float excess = fabsf(signal) - 15000.f;
                signal = copysignf(15000.f + 5000.f * excess / (5000.f + excess), signal);
            }
            buf->data_pcm16[s] = (int16_t)signal;
        }
        DSP_FlushDataCache(buf->data_pcm16, BLOCK * sizeof(int16_t));
        ndspChnWaveBufAdd(MOTOR, buf);
    }
}
void sound_stop(void) {
    if (samples) {
        for (int id = MOTOR; id <= SHUTTER; ++id)
            ndspChnWaveBufClear(id);
        ndspExit();
        linearFree(samples);
        samples = NULL;
    }
}
