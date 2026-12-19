#include "drive.h"
#include "world.h"
#include <math.h>

static float limit(float x, float lo, float hi) {
    return fmaxf(lo, fminf(hi, x));
}
static float approach(float x, float target, float step) {
    return x + limit(target - x, -step, step);
}

/* Wheel samples use the same frame as the mesh. Yaw 0 noses along +Z,
 * forward is (sin yaw, cos yaw), and local +X / the bx offset is left. */
static void wheels(const Truck *t, float *fl, float *fr, float *rl, float *rr) {
    float f = sinf(t->yaw), g = cosf(t->yaw);
    float ax = f * 1.06f, az = g * 1.06f, bx = g * .74f, bz = -f * .74f;
    *fl = world_height(t->x + ax + bx, t->z + az + bz);
    *fr = world_height(t->x + ax - bx, t->z + az - bz);
    *rl = world_height(t->x - ax + bx, t->z - az + bz);
    *rr = world_height(t->x - ax - bx, t->z - az - bz);
}

/* Each hub keeps its own spring. A lower corner extends that wheel; a rise compresses it.
 * Travel is measured from the rest hub, so a parked truck sits at zero drop. */
static void wheel_springs(Truck *t, float dt, float fl, float fr, float rl, float rr) {
    float ground_h[4] = {fl, fr, rl, rr};
    float lx[4] = {.84f, -.84f, .84f, -.84f};
    float lz[4] = {1.06f, 1.06f, -1.06f, -1.06f};
    float sum = 0;
    for (int i = 0; i < 4; i++) {
        float target = (t->y - .04f) - ground_h[i] + lx[i] * t->roll + lz[i] * t->pitch;
        if (t->tipped) target = .06f;
        target = limit(target, -.12f, .36f);
        if (!dt) {
            t->spring[i] = target;
            t->spring_v[i] = 0;
        } else {
            t->spring_v[i] += (64.f * (target - t->spring[i]) - 9.f * t->spring_v[i]) * dt;
            t->spring[i] = limit(t->spring[i] + t->spring_v[i] * dt, -.14f, .42f);
        }
        sum += t->spring[i];
    }
    t->wheel = sum * .25f;
}

static void suspension(Truck *t, float dt, float accel, float yaw_rate) {
    float fl, fr, rl, rr, ground, contact, want_pitch, want_roll;
    wheels(t, &fl, &fr, &rl, &rr);
    ground = world_height(t->x, t->z);
    contact = fmaxf(ground, (fl + fr + rl + rr) * .25f) + .04f;
    t->depth = fmaxf(0, -ground);
    t->grade = (fl + fr - rl - rr) / 4.24f;
    want_pitch = limit(atanf(t->grade) + .004f * accel, -.88f, .88f);
    want_roll = limit(atanf((fl + rl - fr - rr) / 2.96f) + .018f * t->speed * yaw_rate, -.98f, .98f);
    if (!dt) {
        t->pitch = want_pitch;
        t->roll = want_roll;
        t->pitch_v = t->roll_v = t->heave = 0;
        t->y = contact;
        t->tipped = false;
        wheel_springs(t, 0, fl, fr, rl, rr);
        return;
    }
    if (t->tipped) {
        float side = copysignf(1.42f, t->roll == 0 ? 1.f : t->roll);
        t->roll_v += (16.f * (side - t->roll) - 6.f * t->roll_v) * dt;
        t->pitch_v += (12.f * (0.f - t->pitch) - 6.f * t->pitch_v) * dt;
        t->roll = limit(t->roll + t->roll_v * dt, -1.7f, 1.7f);
        t->pitch = limit(t->pitch + t->pitch_v * dt, -1.2f, 1.2f);
        t->heave -= 18.f * dt;
        t->y += t->heave * dt;
        if (t->y < ground + .36f) {
            t->y = ground + .36f;
            t->heave = fmaxf(0, t->heave);
        }
        wheel_springs(t, dt, fl, fr, rl, rr);
        return;
    }
    {
        float clearance = t->y - contact;
        int air = clearance > .22f;
        if (air) {
            t->pitch_v -= .28f * dt;
            t->pitch_v *= 1.f - .35f * dt;
            t->roll_v *= 1.f - .35f * dt;
        } else {
            t->pitch_v += (38.f * (want_pitch - t->pitch) - 8.f * t->pitch_v) * dt;
            t->roll_v += (34.f * (want_roll - t->roll) - 7.f * t->roll_v) * dt;
            if (fabsf(t->grade) > .45f && fabsf(t->speed) > 7.f)
                t->roll_v += ((fl + rl) - (fr + rr)) * .35f * dt;
        }
        t->pitch = limit(t->pitch + t->pitch_v * dt, -1.55f, 1.55f);
        t->roll = limit(t->roll + t->roll_v * dt, -1.7f, 1.7f);
        if (clearance < 0.f)
            t->heave += (120.f * -clearance - 9.f * t->heave) * dt;
        t->heave -= 18.f * dt;
        t->y += t->heave * dt;
        if (t->y < contact) {
            float drop = -t->heave;
            t->y = contact;
            if (drop > 4.5f) {
                t->heave = drop * .12f;
                t->pitch_v += ((fl + fr) - (rl + rr)) * .035f;
                t->roll_v += ((fl + rl) - (fr + rr)) * .08f;
                if (fabsf(t->roll - want_roll) > .95f || fabsf(t->pitch - want_pitch) > 1.05f)
                    t->tipped = true;
            } else
                t->heave = 0;
        }
        if (fabsf(t->roll) > 1.28f || fabsf(t->pitch) > 1.4f) t->tipped = true;
        wheel_springs(t, dt, fl, fr, rl, rr);
    }
}

void park(Truck *t, float x, float z, float yaw) {
    *t = (Truck){.x = x, .z = z, .yaw = yaw, .low = t->low, .distance = t->distance, .lights = t->lights};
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
        if (pad.brake || t->tipped)
            t->speed = approach(old, 0, (t->tipped ? 12.f : 16.f) * dt);
        else {
            float gap = t->y - world_height(x, z) - .04f;
            float stick = gap > .45f ? .2f : 1.f;
            float resist = throttle == 0 ? (t->low ? 7 : 2.8f) : torque;
            t->speed = approach(old, target, resist * dt) - limit(t->grade, -1, 1) * 9.1f * stick * dt;
            if (!throttle && fabsf(old) < .12f && fabsf(t->grade) < .28f && gap < .2f) t->speed = 0;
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
