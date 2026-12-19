#pragma once
#include "drive.h"
#include <math.h>

/* Vertical Circle Pad travel is only used for aiming in photo mode. */
typedef struct {
    int circle_x, dpad_x;
    bool a, b, y, b_pressed, up_pressed;
} DrivePad;

typedef struct {
    bool reverse, crawl;
    float cabin_wait, reverse_window;
} DriveModes;

static inline float pad_axis(int raw, int digital) {
    if (digital) return (float)digital;
    /* Remap the remaining travel so crossing the dead zone doesn't jerk the wheels. */
    float amount = (fabsf((float)raw) - 18.f) / (156.f - 18.f);
    return copysignf(fminf(1.f, fmaxf(0.f, amount)), (float)raw);
}

static inline Controls drive_controls(DriveModes *mode, DrivePad p, const Truck *truck, bool cabin,
                                      float dt) {
    Controls c = {.steer = pad_axis(p.circle_x, p.dpad_x)};
    /* Decide only on the leading edge. A continuous brake press stays
     * a brake at zero speed, even if the driver holds it for minutes. */
    if (!p.b || p.a) {
        mode->reverse = false;
        mode->cabin_wait = 0;
    } else if (p.b_pressed) {
        /* Allow slight roll during the release/repress gap on a grade. */
        mode->reverse = truck->speed == 0 || (mode->reverse_window > 0 && fabsf(truck->speed) < 1);
        /* Give a parked driver time to press B + A to rest at a cabin. */
        mode->cabin_wait = cabin && mode->reverse ? .35f : 0;
    }
    if (mode->cabin_wait > 0) mode->cabin_wait = fmaxf(0, mode->cabin_wait - dt);
    /* Toggle rather than hold, so the driver's thumb can return to the pad. */
    if (!truck->low)
        mode->crawl = false;
    else if (p.up_pressed)
        mode->crawl = !mode->crawl;
    c.brake = (p.b && (!mode->reverse || mode->cabin_wait > 0 || truck->speed > 0)) ||
              (p.a && truck->speed < 0);
    if (p.a || p.y || mode->reverse)
        mode->reverse_window = 0;
    else if (truck->brake && truck->speed == 0)
        mode->reverse_window = .35f;
    else
        mode->reverse_window = fmaxf(0, mode->reverse_window - dt);
    if (!c.brake) {
        c.winch = p.y;
        if (!c.winch && p.b) c.throttle = -1;
        if (!c.winch && p.a) c.throttle = mode->crawl ? .28f : 1;
    }
    return c;
}
