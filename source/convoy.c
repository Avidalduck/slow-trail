#include "convoy.h"
#include "world.h"
#include <math.h>
#include <stddef.h>

void convoy_reset(Convoy *c) {
    /* Reject old cables even if every packet announcing the move is lost.
     * A held Y must not transfer to a different truck or a tree. */
    *c = (Convoy){.id = c->id, .warp = c->warp + 1, .key_down = c->key_down, .hitch = c->key_down};
}

void convoy_pause(Convoy *c) {
    if (!c->paused) convoy_reset(c);
    c->paused = true;
}

NetPose convoy_pose(const Convoy *c, const Truck *t, bool ping, bool fixed, bool staging) {
    uint8_t flags = staging ? NET_STAGING : fixed ? NET_FIXED : c->power;
    if (t->tipped) flags |= NET_WRECK;
    if ((t->airborne && (!c->towing || t->airtime > .32f)) || t->floating) flags |= NET_UNGROUNDED;
    if (t->lights) flags |= NET_LIGHTS;
    bool tow = c->towing && !staging && !fixed;
    if (tow) flags |= NET_TOW;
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
                 .id = c->id,
                 .tow = tow ? c->target : 0,
                 .tow_id = tow ? c->target_id : 0,
                 .tow_warp = tow ? c->target_warp : 0,
                 .steer = t->steer,
                 .spin = t->spin,
                 .rig = t->rig,
                 .kit = t->kit,
                 .parts = t->parts,
                 .livery = t->livery,
                 .brake = t->brake,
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
                   .parts = p->parts,
                   .livery = p->livery,
                   .brake = p->brake,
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
static void bump(ConvoyContact *last, Truck *t, const NetPose *p, Vec start, float start_y,
                 bool higher_slot) {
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
        float overlap = reach - fabsf(a);
        if (overlap < depth) {
            depth = overlap;
            near = scale(axis, a < 0 || (a == 0 && higher_slot) ? -1 : 1);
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
        /* Already touching at the start. Use that face unless the pair
         * has separated. A delayed rear hit can otherwise push a truck
         * sideways when the next sample lands inside its bumper. */
        if (exit < 1) return;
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
    bool first = last->tension <= .22f;
    bool stale = !first && incoming > 1.85f;
    if (stale) incoming = 1.85f;
    float closing = incoming - own;
    if (closing > 0) {
        float impulse = closing * ((p->flags & NET_FIXED) ? 1.06f : .59f);
        /* Allow a full stop, but cap the extra kick from a moving truck.
         * Two parked trucks struck from opposite ends can otherwise pass
         * through one another before the relay reports either impact. */
        if (!(p->flags & NET_FIXED)) impulse = fminf(impulse, fmaxf(0, -own) + 10.f);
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
            /* When both trucks approach, allow half a 15 Hz sample of
             * correction for motion still in flight. */
            float margin = .15f + fminf(local, incoming) / 30.f;
            shift = fminf(shift, margin + push * local / (local + incoming));
            if (stale) shift = fminf(shift, .15f);
        }
        float x = t->x + normal.x * shift, z = t->z + normal.z * shift;
        if (!world_obstacle(x, z)) {
            t->x = x;
            t->z = z;
            drive_ground(t);
        }
    }
    last->touching = true;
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
    float target = fminf(5.5f, fmaxf(0, (d - 4.2f) * 2.f));
    float slope = fmaxf(0, a * t->grade + b * t->bank);
    float load = fminf(target, dt * (9.81f * slope / (1 + slope * slope) + t->resistance));
    float impulse = bound(target + load - rate, dt * 32.f);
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

static float distance2(const NetPose *a, const NetPose *b) {
    float x = a->x - b->x, y = a->y - b->y, z = a->z - b->z;
    return x * x + y * y + z * z;
}

/* Resolve the complete set of claims in slot order. For simultaneous
 * claims the lowest puller number wins. Each endpoint can be used once,
 * including when a driver tries to tow the truck already pulling them. */
static void winches(Convoy *c, Controls *pad, const NetPose *fleet[], int self) {
    bool busy[NET_PLAYERS + 1] = {0};
    c->puller = c->candidate = 0;
    for (int i = 1; i <= NET_PLAYERS; ++i) {
        c->line[i] = 0;
        const NetPose *a = fleet[i];
        if (!a || busy[i] || !(a->flags & NET_TOW) ||
            (a->flags & (NET_FIXED | NET_WRECK | NET_UNGROUNDED)) || (i == self && !pad->winch))
            continue;
        int j = a->tow;
        if (j < 1 || j > NET_PLAYERS || j == i || busy[j]) continue;
        const NetPose *b = fleet[j];
        if (!b || (b->flags & NET_FIXED) || b->id != a->tow_id || b->warp != a->tow_warp) continue;
        float reach = winch_range(a->kit) + 2.f;
        if (distance2(a, b) > reach * reach) continue;
        busy[i] = busy[j] = true;
        c->line[i] = j;
        if (j == self) c->puller = i;
    }

    /* Preview and latch the nearest available truck. An exact tie goes
     * to the lower slot. While Y stays down we only validate that latch. */
    const NetPose *local = fleet[self];
    if (!busy[self] && (!c->key_down || !pad->winch) && !(local->flags & (NET_WRECK | NET_UNGROUNDED))) {
        float reach = winch_range(local->kit), best = reach * reach;
        for (int j = 1; j <= NET_PLAYERS; ++j) {
            const NetPose *p = fleet[j];
            if (j == self || busy[j] || !p || (p->flags & NET_FIXED)) continue;
            float d = distance2(local, p);
            if (d < best || (d == best && !c->candidate)) {
                best = d;
                c->candidate = j;
            }
        }
        if (pad->winch) c->line[self] = c->candidate;
    }

    c->target = c->line[self];
    c->towing = c->target != 0;
    c->towed = c->puller != 0;
    c->target_id = c->towing ? fleet[c->target]->id : 0;
    c->target_warp = c->towing ? fleet[c->target]->warp : 0;
    c->key_down = pad->winch;
    c->hitch = pad->winch && (c->hitch || c->towing || c->towed);
    if (c->hitch) pad->winch = false;
    if (c->towing) {
        pad->brake = true;
        pad->throttle = 0;
    }
}

DriveResult convoy_step_group(Convoy *c, Truck *t, Controls pad, const NetPose *peers[NET_PLAYERS + 1],
                              int self, float dt) {
    if (!isfinite(dt) || dt <= 0) return NORMAL;
    dt = fminf(dt, .1f);
    if (self < 1 || self > NET_PLAYERS) {
        self = 1;
        peers = NULL;
    }
    NetPose local = convoy_pose(c, t, false, false, false);
    const NetPose *fleet[NET_PLAYERS + 1] = {0};
    fleet[self] = &local;
    c->paused = c->touching = false;
    uint8_t tracked = 0;
    for (int i = 1; i <= NET_PLAYERS; ++i) {
        const NetPose *p = peers ? peers[i] : NULL;
        if (i == self || !p || (p->flags & NET_STAGING)) continue;
        fleet[i] = p;
        ConvoyContact *last = &c->previous[i];
        /* Never sweep from a previous occupant, a stale sample or the
         * other end of a fast-travel jump. Reset that pair's impulse too. */
        if (!(c->tracked & (1u << i)) || last->id != p->id || last->warp != p->warp)
            *last = (ConvoyContact){.x = p->x, .y = p->y, .z = p->z, .id = p->id, .warp = p->warp};
        tracked |= 1u << i;
        c->touching |= last->touching;
    }
    c->tracked = tracked;
    winches(c, &pad, fleet, self);
    c->power = pad.throttle > 0 ? NET_GAS : pad.throttle < 0 ? NET_REVERSE : 0;
    t->towed = c->towed || c->touching;
    c->touching = false;

    /* Integrate the local truck for exactly dt, regardless of headcount.
     * Feed a single cable into the ordinary 60 Hz recovery substeps. */
    DriveResult result = NORMAL;
    if (c->towed && !pad.brake) {
        int n = (int)ceilf(60 * dt);
        for (int i = 0; i < n; i++) {
            if (!t->airborne || t->airtime < .32f) reel(t, fleet[c->puller], dt / n);
            DriveResult r = drive_step(t, pad, dt / n);
            if (r != NORMAL) result = r;
        }
    } else
        result = drive_step(t, pad, dt);

    for (int i = 1; i <= NET_PLAYERS; ++i) {
        const NetPose *p = fleet[i];
        if (!p || i == self) continue;
        /* The contact pose already covers the age of the last sample.
         * Allow a tick for integration, a little radio latency and one
         * extra frame when the host relays between guests. */
        NetPose predicted = *p;
        Vec f = forward(p->yaw), l = side(f);
        float relay = self > 1 && i > 1 ? dt : 0;
        float ahead = fminf(.15f, dt + .0167f + relay);
        /* A fast truck climbing a grade can look low enough to pass
         * underneath us. Limit the estimate near crests and jumps. */
        if (!(p->flags & NET_WRECK)) {
            float rise = p->speed * sinf(p->pitch) + p->slide * sinf(p->roll);
            predicted.y += bound(ahead * rise, 1.5f);
        }
        predicted.x += ahead * (p->speed * f.x + p->slide * l.x);
        predicted.z += ahead * (p->speed * f.z + p->slide * l.z);
        ConvoyContact *last = &c->previous[i];
        last->touching = false;
        bump(last, t, &predicted, (Vec){local.x, local.z}, local.y, self > i);
        last->x = predicted.x;
        last->y = predicted.y;
        last->z = predicted.z;
        if (last->touching) last->tension = .4f;
        last->tension = fmaxf(0, last->tension - dt);
        c->touching |= last->touching;
    }
    return result;
}

DriveResult convoy_step(Convoy *c, Truck *t, Controls pad, const NetPose *p, bool guest, float dt) {
    const NetPose *peers[NET_PLAYERS + 1] = {0};
    peers[guest ? 1 : 2] = p;
    return convoy_step_group(c, t, pad, peers, guest ? 2 : 1, dt);
}
