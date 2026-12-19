#include "convoy.h"
#include "world.h"
#include <math.h>

void convoy_reset(Convoy *c) {
    *c = (Convoy){.warp = c->warp + 1, .release = .35f};
}

NetPose convoy_pose(const Convoy *c, const Truck *t, bool ping, bool fixed, bool staging) {
    uint8_t flags = staging ? NET_STAGING : fixed ? NET_FIXED : c->power;
    if (t->tipped) flags |= NET_WRECK;
    if (t->airborne || t->floating) flags |= NET_UNGROUNDED;
    if (t->lights) flags |= NET_LIGHTS;
    if (c->towing && !staging && !fixed) flags |= NET_TOW;
    NetPose p = {.x = t->x,
                 .y = t->y,
                 .z = t->z,
                 .yaw = t->yaw,
                 .speed = fixed ? 0 : t->speed,
                 .ping = ping,
                 .pitch = t->pitch,
                 .roll = t->roll,
                 .slide = fixed ? 0 : t->slide,
                 .flags = flags,
                 .warp = c->warp,
                 .steer = t->steer,
                 .spin = t->spin,
                 .rig = t->rig,
                 .kit = t->kit,
                 .locks = t->locks};
    for (int i = 0; i < 4; ++i) {
        p.spring[i] = t->spring[i];
        p.phase[i] = t->phase[i];
    }
    return p;
}

/* Draw the driver's wheel and body pose together. Re-parking a copy
 * would straighten the steering and reset all four springs every frame. */
void convoy_truck(Truck *out, const NetPose *p) {
    *out = (Truck){.x = p->x,
                   .y = p->y,
                   .z = p->z,
                   .yaw = p->yaw,
                   .speed = p->speed,
                   .pitch = p->pitch,
                   .roll = p->roll,
                   .slide = p->slide,
                   .steer = p->steer,
                   .spin = p->spin,
                   .rig = p->rig,
                   .kit = p->kit,
                   .locks = p->locks,
                   .lights = (p->flags & NET_LIGHTS) != 0,
                   .tipped = (p->flags & NET_WRECK) != 0};
    for (int i = 0; i < 4; ++i) {
        out->spring[i] = p->spring[i];
        out->phase[i] = p->phase[i];
    }
}

typedef struct {
    float x, z;
} Vec;
static float dot(Vec a, Vec b) {
    return a.x * b.x + a.z * b.z;
}
static Vec scale(Vec a, float k) {
    return (Vec){a.x * k, a.z * k};
}
static Vec side(Vec f) {
    return (Vec){f.z, -f.x};
}
static Vec forward(float yaw) {
    return (Vec){sinf(yaw), cosf(yaw)};
}
static float extent(Vec axis, Vec f) {
    return 1.72f * fabsf(dot(axis, f)) + .97f * fabsf(dot(axis, side(f)));
}
static float bound(float x, float limit) {
    return fmaxf(-limit, fminf(x, limit));
}

/* Sweep relative translation on all four separating axes. A side impact
 * keeps tangent velocity. Crossing at different heights is allowed. */
static void bump(Convoy *c, Truck *t, const NetPose *p, const NetPose *last, Vec start, float start_y,
                 bool guest) {
    Vec end = {t->x - p->x, t->z - p->z};
    start.x -= last->x;
    start.z -= last->z;
    if ((fabsf(end.x) > 5 && start.x * end.x > 0 && fabsf(start.x) > 5) ||
        (fabsf(end.z) > 5 && start.z * end.z > 0 && fabsf(start.z) > 5))
        return;
    Vec f = forward(t->yaw), g = forward(p->yaw);
    Vec axes[] = {f, side(f), g, side(g)}, normal = {0}, near = {0};
    float enter = 0, exit = 1, depth = 100;
    /* A few cm of compliance keep a low-speed shove engaged between
     * wireless updates. Never use the interpolated display pose here. */
    for (int i = 0; i < 4; i++) {
        Vec axis = axes[i];
        float reach = extent(axis, f) + extent(axis, g) + .055f;
        float a = dot(start, axis), b = dot(end, axis), speed = b - a;
        float overlap = reach - fabsf(b);
        if (overlap < depth) {
            depth = overlap;
            near = scale(axis, b < 0 || (b == 0 && guest) ? -1 : 1);
        }
        if (fabsf(speed) < .00001f) {
            if (overlap < 0) return;
            continue;
        }
        float lo = (-reach - a) / speed, hi = (reach - a) / speed;
        if (fminf(lo, hi) > enter) {
            enter = fminf(lo, hi);
            normal = scale(axis, speed > 0 ? -1.f : 1.f);
        }
        exit = fminf(exit, fmaxf(lo, hi));
        if (enter > exit) return;
    }
    if (enter == 0) {
        if (depth < 0) return;
        normal = near;
    }
    /* Close to an end-on corner the overlap depth on both axes is
     * almost identical, and the peers may pick perpendicular normals.
     * Resolve on the diagonal in that case. */
    if (fabsf(dot(f, g)) < .5f) {
        Vec hit = {start.x + (end.x - start.x) * enter, start.z + (end.z - start.z) * enter};
        float along = dot(f, hit), across = dot(g, hit);
        if (along * t->speed < 0 && across * p->speed > 0) {
            Vec u = scale(f, copysignf(1, along)), v = scale(g, copysignf(1, across));
            Vec axis = {u.x + v.x, u.z + v.z};
            normal = scale(axis, 1 / sqrtf(dot(axis, axis)));
        }
    }
    float y0 = start_y - last->y, y1 = t->y - p->y;
    float dy = y0 + (y1 - y0) * enter, out = y0 + (y1 - y0) * exit;
    float clearance = 1.93f + .6f * (fabsf(sinf(t->pitch)) + fabsf(sinf(p->pitch)));
    if (dy * out > 0 && fminf(fabsf(dy), fabsf(out)) > clearance) return;

    float push = extent(normal, f) + extent(normal, g) - dot(end, normal);
    float longitudinal = dot(normal, f), lateral = dot(normal, side(f));
    float incoming = p->speed * dot(g, normal) + p->slide * dot(side(g), normal);
    float own = t->speed * longitudinal + t->slide * lateral;
    float pedal = (p->flags & NET_GAS) ? 1.f : (p->flags & NET_REVERSE) ? -1.f : 0;
    if (!(p->flags & NET_FIXED) && pedal * dot(g, normal) > .25f)
        incoming = fmaxf(incoming, 1.85f * pedal * dot(g, normal));
    /* At 15 Hz several consecutive frames may report the pre-impact
     * velocity. Only pass along one fast impulse until the pair parts.
     * Preserve steady pedal pressure to push a stationary truck. */
    bool first = c->tension <= .22f;
    bool stale = !first && incoming > 1.85f;
    if (stale) incoming = 1.85f;
    float closing = incoming - own;
    if (closing > 0) {
        float impulse = closing * ((p->flags & NET_FIXED) ? 1.06f : .59f);
        t->speed += impulse * longitudinal;
        t->slide += impulse * lateral;
        if (first) {
            t->pitch_v += bound(.055f * impulse * longitudinal, .65f);
            t->roll_v += bound(.075f * impulse * lateral, .8f);
        }
    }
    if (push > 0) {
        /* Never shove a truck through a tree or building.
         * Share persistent overlap unless the other driver is fixed. */
        float shift = enter > 0 || (p->flags & NET_FIXED) ? push : .60f * push;
        if (incoming > 0 && !(p->flags & NET_FIXED)) {
            float local = fmaxf(0, -own);
            shift = fminf(shift, .15f + push * local / (local + incoming));
            if (stale) shift = fminf(shift, .15f);
        }
        float x = t->x + normal.x * shift, z = t->z + normal.z * shift;
        if (!world_obstacle(x, z)) {
            t->x = x;
            t->z = z;
        }
    }
    c->touching = true;
}

/* The driver holding Y plants their wheels and reels in the other hitch.
 * Reel speed eases off near the bumpers. Apply force along the cable,
 * keeping lateral motion, tyre contacts, braking and world collisions. */
static void reel(Truck *t, const NetPose *p, float dt) {
    Vec cable = {p->x - t->x, p->z - t->z}, f = forward(t->yaw);
    float d = sqrtf(dot(cable, cable));
    if (d < .1f) return;
    cable = scale(cable, 1 / d);
    float a = dot(f, cable), b = dot(side(f), cable);
    float rate = t->speed * a + t->slide * b;
    float target = fminf(4.1f, fmaxf(0, (d - 4.2f) * 1.5f));
    float impulse = bound(target - rate, dt * 17.f);
    t->speed += impulse * a;
    t->slide += impulse * b;
    /* A slow recovery pull on level ground rights an overturned chassis
     * gradually. Let the ordinary landing solver decide when tires grip. */
    if (t->tipped && fabsf(t->grade) < .62f && fabsf(t->bank) < .62f && hypotf(t->speed, t->slide) < 6) {
        float pitch = remainderf(atanf(t->grade) - t->pitch, 6.2831853f);
        float r = remainderf(atanf(t->bank) - t->roll, 6.2831853f);
        t->pitch_v += bound(bound(4 * pitch, 1.85f) - t->pitch_v, dt * 26);
        t->roll_v += bound(bound(4 * r, 1.85f) - t->roll_v, dt * 26);
    }
}

DriveResult convoy_step(Convoy *c, Truck *t, Controls pad, const NetPose *p, bool guest, float dt) {
    if (!isfinite(dt) || dt <= 0) return NORMAL;
    dt = fminf(dt, .1f);
    c->release = fmaxf(0, c->release - dt);
    bool warp = p && c->tracked && c->previous.warp != p->warp;
    bool eligible = p && !(p->flags & (NET_FIXED | NET_STAGING)) && !warp;
    float dist2 = 0, reach = winch_range(t->kit);
    if (eligible) {
        float dx = t->x - p->x, dy = t->y - p->y, dz = t->z - p->z;
        dist2 = dx * dx + dy * dy + dz * dz;
        float max_range = fmaxf(reach, winch_range(p->kit)) + 2;
        eligible = dist2 <= max_range * max_range;
    }
    /* Latch at the button edge. A lost partner must never silently
     * retarget the held winch to a roadside tree. Host wins simultaneous Y. */
    if (!pad.winch) c->hitch = false;
    if (pad.winch && !c->key_down) {
        c->hitch = eligible && dist2 <= reach * reach && !t->tipped && !t->airborne;
        c->towing = c->hitch;
    }
    c->key_down = pad.winch;
    if (!eligible || dist2 > (reach + 2) * (reach + 2) || !c->hitch || t->tipped || t->airborne ||
        (guest && (p->flags & NET_TOW)))
        c->towing = false;
    if (c->hitch) pad.winch = false;
    if (c->towing) {
        pad.brake = true;
        pad.throttle = 0;
    }
    float partner_range = eligible ? winch_range(p->kit) + 2 : 0;
    c->towed = eligible && dist2 <= partner_range * partner_range && !c->towing && !c->release &&
               (p->flags & NET_TOW);
    if (c->towed) pad.winch = false;
    c->power = pad.throttle > 0 ? NET_GAS : pad.throttle < 0 ? NET_REVERSE : 0;
    t->towed = c->towed || c->touching;
    c->touching = false;
    Vec start = {t->x, t->z};
    float y = t->y;
    DriveResult result = NORMAL;
    if (c->towed && !pad.brake && !t->airborne) {
        int n = (int)ceilf(60 * dt);
        for (int i = 0; i < n; i++) {
            if (!t->airborne) reel(t, p, dt / n);
            DriveResult r = drive_step(t, pad, dt / n);
            if (r != NORMAL) result = r;
        }
    } else
        result = drive_step(t, pad, dt);
    if (p && !(p->flags & NET_STAGING)) {
        /* Peer coordinates represent the start of this tick. Advance both
         * trucks to the same time, plus one 60 Hz frame for radio latency. */
        NetPose predicted = *p;
        Vec f = forward(p->yaw), l = side(f);
        float ahead = fminf(.08f, dt + .0167f);
        predicted.x += ahead * (p->speed * f.x + p->slide * l.x);
        predicted.z += ahead * (p->speed * f.z + p->slide * l.z);
        const NetPose *last = (!c->tracked || warp) ? p : &c->previous;
        bump(c, t, &predicted, last, start, y, guest);
        c->previous = predicted;
        c->tracked = true;
    } else
        c->tracked = false;
    if (c->touching) c->tension = .4f;
    c->tension = fmaxf(0, c->tension - dt);
    return result;
}
