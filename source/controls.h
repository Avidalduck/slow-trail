#pragma once
#include "drive.h"
#include <math.h>
#include <stdlib.h>

/* Vertical Circle Pad travel changes the view, never throttle or brake. */
typedef struct {
    int circle_x;
    bool a, b, y, b_pressed, crawl_pressed, under_tow;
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

/* Both lenses stop ten degrees short of vertical. Keep a horizontal
 * component so looking up never reverses the camera's right vector. */
#define LOOK_UP_LIMIT 1.3962634f
static inline float aim_pitch(float pitch, float motion) {
    return fmaxf(-.86f, fminf(LOOK_UP_LIMIT, pitch + motion));
}

/* Either stick can aim. Use the stronger input so resting a thumb on
 * the other stick never doubles the pan speed. */
static inline float camera_axis(int circle, int stick, int digital) {
    return pad_axis(abs(circle) > abs(stick) ? circle : stick, digital);
}
/* Positive looks right or zooms in. +X in the world points to the
 * driver's left, so rightward pan subtracts from both yaw angles. */
static inline int camera_pair(bool left, bool right) {
    return (int)right - (int)left;
}

/* Allow a thumb to wander slightly up or down during a hard turn without
 * leaving automatic hill follow. Intentional diagonals still do both. */
static inline float pad_lift(int x, int y) {
    int margin = abs(x) / 4;
    if (abs(y) <= margin) return 0;
    return pad_axis(y > 0 ? y - margin : y + margin, 0);
}

/* Both sticks drive one cab-centred boom. Inverting the Circle Pad never
 * reverses steering or affects the C Stick, menus, range or zoom. */
static inline float camera_lift(int x, int y, int nib, bool inverted) {
    float pad = pad_lift(x, inverted ? -y : y), stick = pad_axis(nib, 0);
    return fabsf(stick) > fabsf(pad) ? stick : pad;
}

/* Swing the eye about the truck, leaving the aim point attached to the
 * cab. Limit the low end relative to the horizon so returning from a
 * ground contact doesn't take a second of invisible stick travel. */
static inline float boom_angle(float angle, float motion) {
    return fminf(1.31f, fmaxf(-.46f, angle + motion));
}
static inline void orbit_boom(float distance, float rise, float angle, float *span, float *height) {
    float radius = hypotf(distance, rise);
    *span = radius * cosf(angle);
    *height = radius * sinf(angle);
}

static inline float camera_zoom(float zoom, int triggers, int dpad, float dt) {
    int direction = triggers + dpad;
    return fminf(4.f, fmaxf(1.f, zoom + ((direction > 0) - (direction < 0)) * dt * 2.6f));
}

/* D-pad gears are direct selections, never relative toggles. */
static inline void select_range(DriveModes *mode, Truck *truck, int direction) {
    if (!direction) return;
    truck->low = direction < 0;
    mode->crawl = false;
}

static inline void drag_switch(Truck *t, int direction) {
    if (direction) t->drag = direction > 0;
}

static inline Controls drive_controls(DriveModes *mode, DrivePad p, const Truck *truck, bool cabin,
                                      float dt) {
    Controls c = {.steer = pad_axis(p.circle_x, 0)};
    /* Decide only on the leading edge. A continuous brake press stays
     * a brake at zero speed, even if the driver holds it for minutes. */
    if (!p.b || p.a || p.under_tow) {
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
    else if (p.crawl_pressed)
        mode->crawl = !mode->crawl;
    c.brake = (p.b && (!mode->reverse || mode->cabin_wait > 0 || truck->speed > 0)) ||
              (p.a && !p.y && truck->speed < (truck->low && !truck->brake ? -1.f : 0));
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
