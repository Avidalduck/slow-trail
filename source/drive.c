#include "drive.h"
#include "world.h"
#include <math.h>

#define G 9.81f
#define TAU 6.283185307f
#define BUMP .205f
#define DROOP .265f
#define RADIUS .42f
static const float left[4] = {.84f, -.84f, .84f, -.84f};
static const float nose[4] = {1.06f, 1.06f, -1.06f, -1.06f};

static float limit(float x, float lo, float hi) {
    return fmaxf(lo, fminf(hi, x));
}
static float approach(float x, float target, float step) {
    return x + limit(target - x, -step, step);
}

typedef struct {
    float terrain[4], centre, rock, normal, pitch, roll;
} Surface;

/* Fixed wheel footprint for the underlying tangent plane. Keep the grade
 * separate from rock contacts: a tyre climbing a stone isn't a cliff. */
static Surface sample(Truck *t, float fx, float fz) {
    Surface s;
    for (int i = 0; i < 4; i++)
        s.terrain[i] =
            world_height(t->x + nose[i] * fx + left[i] * fz, t->z + nose[i] * fz - left[i] * fx);
    float *h = s.terrain;
    t->grade = ((h[0] - h[2]) + (h[1] - h[3])) / 4.24f;
    t->bank = ((h[0] - h[1]) + (h[2] - h[3])) / 3.36f;
    s.normal = sqrtf(1 + t->grade * t->grade + t->bank * t->bank);
    s.roll = atanf(t->bank);
    s.pitch = atan2f(t->grade, sqrtf(1 + t->bank * t->bank));
    s.centre = world_height(t->x, t->z);
    s.rock = world_rock_lift(t->x, t->z);
    t->depth = fmaxf(0, -fmaxf(s.centre, t->y - .25f));
    return s;
}

static void rotate_body(Truck *t, float dt) {
    t->pitch_v = limit(t->pitch_v, -5, 5);
    t->roll_v = limit(t->roll_v, -7, 7);
    t->pitch = remainderf(t->pitch + t->pitch_v * dt, TAU);
    t->roll = remainderf(t->roll + t->roll_v * dt, TAU);
}

/* A sliding chassis can roll past 90 degrees. Rest on the closest face
 * once momentum runs out, or resume tyre contact after a full rotation. */
static void tumble(Truck *t, const Surface *s, float dt) {
    float p = t->pitch - s->pitch, r = t->roll - s->roll;
    float cr = fabsf(cosf(r)), sr = fabsf(sinf(r)), cp = fabsf(cosf(p)), sp = fabsf(sinf(p));
    float top = cosf(p) * cosf(r) < 0 ? 1.19f : TRUCK_PIVOT;
    float support = .94f * sr + cr * (top * cp + 1.55f * sp);
    float floor = s->centre + s->rock + support * fminf(s->normal, 1.55f) - TRUCK_PIVOT;
    t->heave -= G * dt;
    t->y += t->heave * dt;
    t->airborne = t->y > floor + .07f;
    t->airtime = t->airborne ? t->airtime + dt : 0;
    if (t->y <= floor) {
        float normal_v = (t->heave - t->grade * t->speed - t->bank * t->slide) / s->normal;
        float impulse = limit(-normal_v, 0, 35) / s->normal;
        t->y = floor;
        /* Scrubbing energy in a ground impact keeps successive tumbles
         * from gaining speed after the terrain flattens out. */
        float retain = 1 - fminf(.32f, impulse * .035f);
        t->speed = (t->speed - t->grade * impulse) * retain;
        t->slide = (t->slide - t->bank * impulse) * retain;
        t->heave = fmaxf(-35, t->heave + impulse) * retain;
    }
    if (!t->airborne) {
        const float quarter = TAU * .25f;
        float still = limit(1 - .22f * hypotf(t->speed, t->slide), 0, 1);
        float rp = remainderf(p, quarter), rr = remainderf(r, quarter);
        t->pitch_v += dt * (-22 * rp * still - 4.5f * (t->pitch_v + .45f * t->speed));
        t->roll_v += dt * (-25 * rr * still - 4.5f * (t->roll_v + .72f * t->slide));
        if (fabsf(p) < .32f && fabsf(r) < .32f && fabsf(t->pitch_v) + fabsf(t->roll_v) < 2.5f &&
            fabsf(s->roll) < .76f && fabsf(s->pitch) < .98f)
            t->tipped = false;
    }
    for (int i = 0; i < 4; i++) {
        t->load[i] = 0;
        t->spring[i] = approach(t->spring[i], t->airborne ? DROOP : .08f, 1.8f * dt);
        t->spring_v[i] = 0;
    }
    t->grip = 0;
    rotate_body(t, dt);
}

/* Each spring carries a quarter of the vehicle's static weight. Work in
 * acceleration per quarter-mass: a level, uncompressed corner supplies G.
 * Damping distinguishes bump and rebound. The last 7 cm are progressive. */
static float corner(Truck *t, int i, float gap, float dt) {
    float prev = t->spring[i];
    float travel = limit(gap, -BUMP, DROOP);
    if (dt && travel > prev) {
        /* An unloaded hub needs time to reach a hole. A rising obstacle
         * can push the tyre up immediately but can never pull it down. */
        float velocity = fmaxf(0, t->spring_v[i]) + dt * 32.f;
        travel = fminf(travel, prev + dt * fminf(velocity, 2.5f));
    }
    float rate = dt ? (travel - prev) / dt : 0;
    t->spring[i] = travel;
    t->spring_v[i] = rate;
    if (gap > DROOP || gap > travel + .004f) return 0;
    float stop = fmaxf(0, -gap - .135f);
    float damping = rate < 0 ? 6.8f : 10.5f;
    float force = G - 74 * travel - damping * limit(rate, -3.6f, 3.6f) + 900 * stop * stop;
    return limit(force, 0, 9 * G);
}

static void suspension(Truck *t, float dt, float accel, float yaw_rate) {
    float fx = sinf(t->yaw), fz = cosf(t->yaw);
    Surface s = sample(t, fx, fz);
    if (!dt) {
        t->pitch = s.pitch;
        t->roll = s.roll;
        t->y = s.centre + .02f + (fminf(s.normal, 1.55f) - 1) * (.02f + TRUCK_PIVOT);
        t->depth = fmaxf(0, -s.centre);
    }
    if (t->tipped) {
        tumble(t, &s, dt);
        return;
    }
    float cp = cosf(t->pitch), sp = sinf(t->pitch), cr = cosf(t->roll), sr = sinf(t->roll);
    float axis = (cr + t->bank * sr) * cp + t->grade * sp;
    float tilt = sr - t->bank * cr;
    float radius = .165f * fabsf(tilt) + RADIUS * sqrtf(fmaxf(0, s.normal * s.normal - tilt * tilt));
    float sum = 0, pitch = 0, roll = 0, stop = 0, grip = 0, work = 0;
    t->wheel = t->rock = 0;
    for (int i = 0; i < 4; i++) {
        /* Transform each hub about the same pivot used by truck_model.
         * Shift the contact patch with body angle and suspension travel. */
        float dy = .4f - TRUCK_PIVOT - t->spring[i];
        float along = nose[i] * cp - dy * sp;
        float across = left[i] * cr - (dy * cp + nose[i] * sp) * sr;
        float x = t->x + along * fx + across * fz, z = t->z + along * fz - across * fx;
        float ground = s.terrain[i] + (along - nose[i]) * t->grade + (across - left[i]) * t->bank;
        float lift = world_tyre_lift(x, z, ground, fx, fz);
        float hub = t->y + TRUCK_PIVOT + left[i] * sr + (dy * cp + nose[i] * sp) * cr;
        float gap = t->spring[i] + (hub - ground - lift - radius) / fmaxf(.7f, axis);
        float force = corner(t, i, gap, dt);
        t->load[i] = force / G;
        /* Climbing a rock costs work, even with the throttle pinned. Only
         * loaded tyres count. Compression damping dissipates the energy. */
        work += .25f * fminf(force, 3 * G) * fmaxf(0, lift - t->tyre_lift[i]);
        t->tyre_lift[i] = lift;
        t->wheel += .25f * t->spring[i];
        if (force > 0) t->rock = fmaxf(t->rock, lift);
        sum += force;
        pitch += force * nose[i];
        roll += force * left[i];
        grip += fminf(t->load[i], 1.35f);
        stop = fmaxf(stop, -gap - BUMP);
    }
    t->grip = fminf(1, .25f * grip);
    if (!dt) return;
    float drag = work / fmaxf(fabsf(t->speed), 1.4f);
    t->speed = approach(t->speed, 0, fminf(.18f * fabsf(t->speed), drag));
    bool falling = t->airborne;
    float normal_v = (t->heave - t->speed * t->grade - t->slide * t->bank) / s.normal;
    float impact = falling ? fmaxf(0, -normal_v) : 0;
    t->airborne = sum < .05f;
    t->airtime = t->airborne ? t->airtime + dt : 0;
    if (t->airborne) {
        t->pitch_v -= .36f * dt;
        t->pitch_v *= 1 - .18f * dt;
        t->roll_v *= 1 - .14f * dt;
    } else {
        /* Force couples at the two axles, plus weight transfer under
         * acceleration and cornering. Opposite corners can unload. */
        t->pitch_v += dt * (pitch * .25f / 1.28f + .23f * accel * t->grip);
        t->roll_v += dt * (roll * .25f / .78f + .66f * t->speed * yaw_rate * t->grip);
        if (impact > 4) {
            float j = fminf(32, impact * .84f) / s.normal;
            t->heave += j;
            t->speed -= t->grade * j;
            t->slide -= t->bank * j;
            t->pitch_v += limit(pitch * .003f, -.55f, .55f);
            t->roll_v += limit(roll * .005f, -.85f, .85f);
        }
    }
    t->heave += dt * (sum * .25f - G);
    t->y += dt * t->heave;
    /* Only bottomed-out suspension and the skid plate have rigid stops.
     * Do not convert positional correction into launch velocity. */
    float floor = s.centre + s.rock - .30f;
    if (s.rock > 0 || t->rock > 0) {
        /* The steel undertray has length and width. Keep its two ends
         * and outer rails clear of tall shoulders between the axles. */
        float angle = limit(cr * sp - t->grade, -.22f, .22f);
        float bank = limit(sr - t->bank, -.3f, .3f);
        for (int side = -1; side <= 1; side += 2) {
            float a = 1.25f * side, b = .54f * side;
            /* Fill the gap from the centre to each end of the plate.
             * The rounded contacts overlap as the peak passes underneath. */
            float mid = world_rock_lift(t->x + .5f * a * fx, t->z + .5f * a * fz);
            floor = fmaxf(floor, s.centre + mid - .40f - .5f * a * angle);
            float end = world_rock_lift(t->x + a * fx, t->z + a * fz);
            float rail = world_rock_lift(t->x + b * fz, t->z - b * fx);
            if (end > .22f) floor = fmaxf(floor, s.centre + end - .34f - a * angle);
            if (rail > .28f) floor = fmaxf(floor, s.centre + rail - .37f - b * bank);
        }
    }
    if (stop > 0 && s.normal < 1.8f)
        floor = fmaxf(floor, t->y + fminf(.12f, .58f * stop) - dt * t->heave);
    if (t->y < floor) {
        t->y = floor;
        if (s.rock > .2f || t->rock > .2f) {
            /* Keep winching and a little driveline bite while the plate drags. */
            t->airborne = false;
            t->airtime = 0;
            t->grip = fmaxf(t->grip, .12f);
        }
        t->heave = fmaxf(t->heave, fminf(0, t->grade * t->speed + t->bank * t->slide));
    }
    rotate_body(t, dt);
    if ((!t->airborne && (fabsf(s.roll) > .865f || fabsf(s.pitch) > 1.08f)) || fabsf(t->roll) > 1.26f ||
        fabsf(t->pitch) > 1.43f ||
        (impact > 7 && (fabsf(t->roll - s.roll) > .85f || fabsf(t->pitch - s.pitch) > 1.02f))) {
        t->tipped = true;
        t->winching = false;
        if (!t->airborne) {
            t->roll_v += 1.4f * s.roll;
            t->pitch_v += s.pitch;
        }
    }
}

void park(Truck *t, float x, float z, float yaw) {
    *t =
        (Truck){.x = x, .z = z, .yaw = yaw, .low = t->low, .distance = t->distance, .lights = t->lights};
    suspension(t, 0, 0, 0);
}
void recover(Truck *t) {
    TrailPoint p = nearest_trail(t->x, t->z);
    park(t, p.x, t->z, atanf(p.dx_dz));
}

static float traction(Truck *t, Controls pad, float dt) {
    if (t->airborne) return 0;
    float slope2 = t->grade * t->grade + t->bank * t->bank;
    float gravity = G / (1 + slope2);
    if (t->tipped) {
        /* Friction can arrest a wreck on level ground, not on a cliff. */
        /* Gravity is already resolved against the contact normal in tumble. */
        float skid = .65f * gravity * dt;
        t->speed = approach(t->speed, 0, skid);
        t->slide = approach(t->slide, 0, skid);
        return 0;
    }
    WorldSample a = world_sample(t->x, t->z);
    float grip = (1 - .32f * a.moisture * (1 - a.trail)) * (1 - .43f * fminf(1, t->depth));
    float cap = (t->low ? 7 : 18) * (t->low ? .7f + .3f * grip : grip);
    float throttle = limit(pad.throttle, -1, 1);
    float target = throttle * (throttle < 0 ? 5 : cap);
    float torque = (t->low ? 12.8f : 6.4f) * grip;
    target *= 1 - .19f * fminf(1, t->rock);
    float drive = t->grip * (1 - .28f * fminf(1, t->rock));
    float resistance = pad.brake ? 16.f : throttle == 0 ? (t->low ? 7.f : 2.8f) : torque;
    float downhill = t->grade * gravity * dt;
    if (pad.brake)
        t->speed = approach(t->speed - downhill, 0, resistance * drive * dt);
    else {
        t->speed = approach(t->speed, target, resistance * drive * dt) - downhill;
        if (!throttle && fabsf(t->speed) < .12f && fabsf(t->grade) < .28f) t->speed = 0;
    }
    t->slide = approach(t->slide - t->bank * gravity * dt, 0, .9f * grip * gravity * dt);
    float turn = -t->steer * limit(t->speed * .29f, -1.5f, 1.5f) / (1 + .045f * fabsf(t->speed));
    return turn * fminf(1, t->grip * 1.65f);
}

static DriveResult step(Truck *t, Controls pad, float dt) {
    float x = t->x, z = t->z, old = t->speed, turn = 0;
    t->steer = approach(t->steer, limit(pad.steer, -1, 1), dt * 5);
    t->brake = pad.brake;
    bool pull = pad.winch && !t->tipped && !t->airborne;
    if (!pull)
        t->winching = false;
    else if (!t->winching)
        t->winching = world_nearest_tree(x, z, 23, &t->anchor_x, &t->anchor_z);
    if (t->winching) {
        float dx = t->anchor_x - x, dz = t->anchor_z - z, d = hypotf(dx, dz);
        t->speed = t->slide = 0;
        if (d > 1.8f) {
            float fraction = fminf(d - 1.8f, dt * 4) / d;
            t->x += dx * fraction;
            t->z += dz * fraction;
        }
    } else {
        turn = traction(t, pad, dt);
        t->speed = limit(t->speed, -34, 34);
        t->slide = limit(t->slide, -30, 30);
        t->yaw = remainderf(t->yaw + turn * dt, TAU);
        float fx = sinf(t->yaw), fz = cosf(t->yaw);
        t->x += dt * (fx * t->speed + fz * t->slide);
        t->z += dt * (fz * t->speed - fx * t->slide);
    }
    DriveResult result = pull && !t->winching ? NO_ANCHOR : NORMAL;
    float ground = world_height(t->x, t->z);
    if (ground < -.85f)
        result = SUBMERGED;
    else if (t->y < ground + 6 && world_obstacle(t->x, t->z))
        result = BLOCKED;
    if (result == SUBMERGED || result == BLOCKED) {
        t->x = x;
        t->z = z;
        t->speed = t->slide = 0;
        t->winching = false;
    }
    float distance = hypotf(t->x - x, t->z - z);
    t->distance += distance;
    t->spin = fmodf(t->spin + copysignf(distance / RADIUS, t->speed), TAU);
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
