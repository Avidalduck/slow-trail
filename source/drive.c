#include "drive.h"
#include "world.h"
#include <math.h>

static float limit(float x, float lo, float hi) {
    return fmaxf(lo, fminf(hi, x));
}
static float approach(float x, float target, float step) {
    return x + limit(target - x, -step, step);
}

static void suspension(Truck *t, float dt, float accel, float yaw_rate) {
    float f = sinf(t->yaw), g = cosf(t->yaw);
    float ax = f * 1.06f, az = g * 1.06f, bx = g * .74f, bz = -f * .74f;
    float fl = world_height(t->x + ax + bx, t->z + az + bz);
    float fr = world_height(t->x + ax - bx, t->z + az - bz);
    float rl = world_height(t->x - ax + bx, t->z - az + bz);
    float rr = world_height(t->x - ax - bx, t->z - az - bz);
    float ground = world_height(t->x, t->z);
    float y = fmaxf(ground, (fl + fr + rl + rr) * .25f) + .04f;
    t->depth = fmaxf(0, -ground);
    t->grade = (fl + fr - rl - rr) / 4.24f;
    float pitch = limit(atanf(t->grade) + .004f * accel, -.88f, .88f);
    float roll = limit(atanf((fl + rl - fr - rr) / 2.96f) + .006f * t->speed * yaw_rate, -.82f, .82f);
    if (!dt) {
        t->pitch = pitch;
        t->roll = roll;
        t->y = y;
        return;
    }
    t->pitch_v += (92 * (pitch - t->pitch) - 14 * t->pitch_v) * dt;
    t->roll_v += (90 * (roll - t->roll) - 13 * t->roll_v) * dt;
    t->pitch += t->pitch_v * dt;
    t->roll += t->roll_v * dt;
    t->heave += limit(180 * (y - t->y) - 16 * t->heave, -14, 45) * dt;
    t->y += t->heave * dt;
    if (t->y < y - .06f) {
        t->y = y - .06f;
        t->heave = fmaxf(0, t->heave);
    }
    t->wheel = limit(t->y - y, -.08f, .25f);
}

void park(Truck *t, float x, float z, float yaw) {
    *t = (Truck){.x = x, .z = z, .yaw = yaw, .low = t->low, .distance = t->distance};
    suspension(t, 0, 0, 0);
}
void recover(Truck *t) {
    TrailPoint p = nearest_trail(t->x, t->z);
    park(t, p.x, t->z, atanf(p.dx_dz));
}

static DriveResult step(Truck *t, Controls pad, float dt) {
    float x = t->x, z = t->z, old = t->speed, turn = 0;
    float throttle = limit(pad.throttle, -1, 1);
    t->steer = approach(t->steer, limit(pad.steer, -1, 1), dt * 5);
    t->brake = pad.brake;
    if (!pad.winch)
        t->winching = false;
    else if (!t->winching)
        t->winching = world_nearest_tree(x, z, 23, &t->anchor_x, &t->anchor_z);
    if (t->winching) {
        float dx = t->anchor_x - x, dz = t->anchor_z - z, d = hypotf(dx, dz);
        t->speed = 0;
        if (d > 1.8f) {
            float pull = fminf(d - 1.8f, dt * 4) / d;
            t->x += dx * pull;
            t->z += dz * pull;
        }
    } else {
        WorldSample a = world_sample(x, z);
        float grip = (1 - .32f * a.moisture * (1 - a.trail)) * (1 - .43f * fminf(1, t->depth));
        float cap = (t->low ? 7 : 18) * (t->low ? .7f + .3f * grip : grip);
        float target = throttle * (throttle < 0 ? 5 : cap);
        float torque = (t->low ? 12.8f : 6.4f) * grip;
        if (pad.brake)
            t->speed = approach(old, 0, 16 * dt);
        else {
            float resist = throttle == 0 ? (t->low ? 7 : 2.8f) : torque;
            t->speed = approach(old, target, resist * dt) - limit(t->grade, -1, 1) * 9.1f * dt;
            if (!throttle && fabsf(old) < .12f && fabsf(t->grade) < .28f) t->speed = 0;
            t->speed = limit(t->speed, -6, cap + 1.5f);
        }
        /* +Z forward in our right-handed camera makes -X screen right. */
        turn = -t->steer * limit(t->speed * .29f, -1.5f, 1.5f) / (1 + .045f * fabsf(t->speed));
        t->yaw = remainderf(t->yaw + turn * dt, 6.283185307f);
        t->x += sinf(t->yaw) * t->speed * dt;
        t->z += cosf(t->yaw) * t->speed * dt;
    }
    DriveResult result = pad.winch && !t->winching ? NO_ANCHOR : NORMAL;
    if (world_height(t->x, t->z) < -.85f)
        result = SUBMERGED;
    else if (world_obstacle(t->x, t->z))
        result = BLOCKED;
    if (result == SUBMERGED || result == BLOCKED) {
        t->x = x;
        t->z = z;
        t->speed = 0;
        t->winching = false;
    }
    float distance = hypotf(t->x - x, t->z - z);
    t->distance += distance;
    t->spin = fmodf(t->spin + copysignf(distance / .4f, t->speed), 6.283185307f);
    suspension(t, dt, limit((t->speed - old) / dt, -15, 12), turn);
    return result;
}
DriveResult drive_step(Truck *t, Controls pad, float dt) {
    if (!isfinite(dt) || dt <= 0) return NORMAL;
    dt = fminf(dt, .1f);
    int steps = (int)ceilf(dt * 60);
    DriveResult result = NORMAL;
    for (int i = 0; i < steps; i++) {
        DriveResult r = step(t, pad, dt / steps);
        if (r != NORMAL) result = r;
    }
    return result;
}
