#include "drive.h"
#include "formation.h"
#include "rig.h"
#include "surface.h"
#include "world.h"
#include <math.h>

#define G 9.81f
#define TAU 6.283185307f
#define BUMP .205f
#define DROOP .265f
#define DRAFT .62f
static const float left[4] = {.84f, -.84f, .84f, -.84f};
static const float nose[4] = {1.06f, 1.06f, -1.06f, -1.06f};

static float limit(float x, float lo, float hi) {
    return fmaxf(lo, fminf(hi, x));
}
static float approach(float x, float target, float step) {
    return x + limit(target - x, -step, step);
}

typedef struct {
    WorldSample patch[4];
    float terrain[4], wet[4], bog[4], centre, rock, normal, pitch, roll;
} Footprint;

static float marsh(WorldSample s, float x, float z) {
    return s.trail < .5f && s.rock < .55f && s.height >= 0 && biome_world() != BIOME_FROST
               ? world_bog(x, z)
               : 0;
}

/* Fixed wheel footprint for the underlying tangent plane. Keep the grade
 * separate from rock contacts: a tyre climbing a stone isn't a cliff. */
static Footprint sample(Truck *t, float fx, float fz, bool below) {
    Footprint s;
    /* The bow can float before the rear axle leaves the bank. Build
     * the support plane from the higher of bed and buoyant draft. */
    for (int i = 0; i < 4; i++) {
        float x = t->x + nose[i] * fx + left[i] * fz, z = t->z + nose[i] * fz - left[i] * fx;
        s.patch[i] = below ? world_ground_sample(x, z) : world_sample(x, z);
        s.bog[i] = marsh(s.patch[i], x, z);
        float ground = s.patch[i].height;
        s.terrain[i] = fmaxf(ground, -DRAFT);
        s.wet[i] = limit((-ground - DRAFT) * 3, 0, 1);
    }
    float *h = s.terrain;
    t->grade = ((h[0] - h[2]) + (h[1] - h[3])) / 4.24f;
    t->bank = ((h[0] - h[1]) + (h[2] - h[3])) / 3.36f;
    s.normal = sqrtf(1 + t->grade * t->grade + t->bank * t->bank);
    s.roll = atanf(t->bank);
    s.pitch = atan2f(t->grade, sqrtf(1 + t->bank * t->bank));
    WorldSample under = below ? world_ground_sample(t->x, t->z) : world_sample(t->x, t->z);
    float bed = under.height;
    t->surface = surface_at(under, -bed, t->wetness, t->snow).kind;
    if (t->surface != SURF_SNOW && t->surface != SURF_ICE && marsh(under, t->x, t->z) > .2f)
        t->surface = SURF_MUD;
    s.centre = fmaxf(bed, -DRAFT);
    s.rock = world_rock_lift(t->x, t->z);
    t->depth = fmaxf(0, -fmaxf(bed, t->y - .25f));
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
static void tumble(Truck *t, const Footprint *s, float dt) {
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
        if (fabsf(t->pitch_v) + fabsf(t->roll_v) < 2.5f && fabsf(s->roll) < .76f &&
            fabsf(s->pitch) < .98f) {
            const float pi = TAU * .5f;
            if (fabsf(p) < .32f && fabsf(r) < .32f)
                t->tipped = false;
            else if (fabsf(fabsf(p) - pi) < .32f && fabsf(fabsf(r) - pi) < .32f) {
                /* Both axes have gone over together. The truck is back
                 * on its wheels, facing the opposite way. Change the
                 * heading frame without changing pose or world velocity. */
                t->yaw = remainderf(t->yaw + pi, TAU);
                t->pitch = remainderf(t->pitch + pi, TAU);
                t->roll = remainderf(pi - t->roll, TAU);
                t->roll_v = -t->roll_v;
                t->speed = -t->speed;
                t->slide = -t->slide;
                t->grade = -t->grade;
                t->bank = -t->bank;
                t->tipped = false;
            }
        }
    }
    for (int i = 0; i < 4; i++) {
        t->load[i] = 0;
        t->mud[i] = t->sink[i] = 0;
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

/* A patch bears the tyre for less time at speed. Use last step's corner
 * load to compact it, then add shear from excess tread travel. The hole
 * stays under a stalled wheel and rolls out over about half a metre. */
static void settle(Truck *t, int i, float soil, float dt) {
    float travel = fabsf(t->speed) + fabsf(t->slide);
    float shear = fminf(1, t->slip[i] * (t->low ? 1.5f : 3.f));
    float pressure = fminf(1.5f, t->load[i]);
    float cut = (.10f + .16f * shear) * soil * pressure / (1 + .28f * travel);
    if (t->kit & KIT_TYRES) cut *= .72f;
    float rate = 1.7f + 2 * travel;
    t->sink[i] += (fminf(.26f, cut) - t->sink[i]) * fminf(.4f, rate * dt);
}

static float weight_height(unsigned kit, float clearance) {
    float rise = clearance + ((kit & KIT_RACK) ? .09f : 0) + ((kit & KIT_CARGO) ? .055f : 0);
    return 1 + rise / TRUCK_PIVOT;
}

static void suspension(Truck *t, float dt, float accel, float yaw_rate) {
    float fx = sinf(t->yaw), fz = cosf(t->yaw);
    Footprint s = sample(t, fx, fz, under_viaduct(t->x, t->y, t->z));
    float tyre = tyre_radius(t->kit), extension = lift_height(t->kit);
    float clearance = extension + (tyre - .42f);
    if (!dt) {
        t->pitch = s.pitch;
        t->roll = s.roll;
        t->y = s.centre + .02f + clearance +
               (fminf(s.normal, 1.55f) - 1) * (.02f + clearance + TRUCK_PIVOT);
        t->depth = fmaxf(0, -s.centre);
    }
    t->floating = !t->tipped && s.centre < (t->floating ? -.41f : -.56f) && t->y < -.15f;
    if (t->tipped) {
        tumble(t, &s, dt);
        return;
    }
    /* On a hard downward approach, integrate gravity before sampling
     * contact so a tyre cannot travel through the ground for one frame. */
    bool landing =
        t->heave < -2 && (t->airborne || t->heave - t->grade * t->speed - t->bank * t->slide < -2);
    if (landing) {
        t->heave -= G * dt;
        t->y += dt * t->heave;
    }
    float cp = cosf(t->pitch), sp = sinf(t->pitch), cr = cosf(t->roll), sr = sinf(t->roll);
    bool over_rock = false;
    float axis = fmaxf(.7f, (cr + t->bank * sr) * cp + t->grade * sp);
    float tilt = sr - t->bank * cr;
    float radius = .165f * fabsf(tilt) + tyre * sqrtf(fmaxf(0, s.normal * s.normal - tilt * tilt));
    /* On a V both tyre shoulders ride higher than the centre of the
     * tread. Estimate this missing crossfall from the lower wheel path
     * and the measured height under the chassis. */
    float lhs = .5f * (s.terrain[0] + s.terrain[2]);
    float rhs = .5f * (s.terrain[1] + s.terrain[3]);
    radius += (.165f / .84f) * limit(fminf(lhs, rhs) - s.centre - .02f, 0, .52f);
    TyrePlane plane = {sr, cr, radius};
    float sum = 0, pitch = 0, roll = 0, stop = 0, grip = 0, work = 0;
    unsigned seated = 0;
    t->wheel = t->rock = t->resistance = 0;
    for (int i = 0; i < 4; i++) {
        /* Transform each hub about the same pivot used by truck_model.
         * Shift the contact patch with body angle and suspension travel. */
        float dy = .4f - extension - TRUCK_PIVOT - t->spring[i];
        float along = nose[i] * cp - dy * sp;
        float across = left[i] * cr - (dy * cp + nose[i] * sp) * sr;
        float x = t->x + along * fx + across * fz, z = t->z + along * fz - across * fx;
        float ground = s.terrain[i] + (along - nose[i]) * t->grade + (across - left[i]) * t->bank;
        float lift = world_tyre_contact(x, z, ground, fx, fz, tyre, &plane);
        /* A boulder can carry a wheel above the mud or water beneath it. */
        WorldSample patch = s.patch[i];
        if (lift > .02f) {
            over_rock = true;
            s.bog[i] = 0;
            patch.rock = 1;
            patch.trail = 0;
        }
        Surface contact = surface_at(patch, -patch.height - lift, t->wetness, t->snow);
        /* Steep slopes shed deep soil and leave a slick film. A marsh
         * can also extend over grass and sand along the riverbank. */
        float bog = s.bog[i], soil = bog;
        if (surface_ground(patch) == SURF_MUD) {
            float moisture = .34f + 1.4f * (patch.moisture - .76f) + .12f * t->wetness;
            soil = fmaxf(soil, moisture * limit((1.06f - s.normal) * 25, 0, 1));
        }
        if (bog > 0) {
            contact.grip += bog * (.49f - .08f * t->wetness - contact.grip);
            contact.drag += bog * (1.45f + .42f * t->wetness - contact.drag);
        }
        if (soil > 0)
            settle(t, i, soil, dt);
        else
            t->sink[i] = 0;
        float buried = t->sink[i] / tyre;
        bool loose = soil > 0 || contact.kind == SURF_MUD || contact.kind == SURF_SAND ||
                     contact.kind == SURF_SNOW;
        bool tread = (t->kit & KIT_TYRES) && loose;
        t->friction[i] = (contact.grip + (tread ? .14f : 0)) * (1 - .47f * buried);
        float hub = t->y + TRUCK_PIVOT + left[i] * sr + (dy * cp + nose[i] * sp) * cr;
        float gap = t->spring[i] + (hub - ground - lift - radius + t->sink[i]) / axis;
        float force = corner(t, i, gap + s.wet[i] * DROOP, dt) * (1 - s.wet[i]);
        t->load[i] = force / G;
        t->mud[i] = force > 0 ? soil : 0;
        if (gap <= t->spring[i] + .004f && !s.wet[i]) seated |= 1u << i;
        float drag = contact.drag + buried * (2.6f + 4 * buried);
        if ((t->parts & PART_SNORKEL) && contact.kind == SURF_WATER) drag *= .7f;
        t->resistance += .25f * fminf(t->load[i], 1.5f) * drag * (tread ? .62f : 1);
        if (s.wet[i] > 0 && gap < .25f) {
            /* Displaced water supports this corner of the hull. Damp
             * heave, pitch and roll independently of the unloaded tyre. */
            float v = t->heave + nose[i] * t->pitch_v + left[i] * t->roll_v;
            force += s.wet[i] * limit(G - 36 * gap - 7 * v, 0, 7 * G);
        }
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
    float height = weight_height(t->kit, clearance);
    if (t->airborne) {
        t->pitch_v -= .36f * dt;
        t->pitch_v *= 1 - .18f * dt;
        t->roll_v *= 1 - .14f * dt;
    } else {
        /* Force couples at the two axles, plus weight transfer under
         * acceleration and cornering. Opposite corners can unload. */
        float coupling = (t->floating ? .65f : t->grip) * height;
        /* The bed load moves the centre of mass aft. */
        float cargo = (t->kit & KIT_CARGO) ? .09f * G : 0;
        t->pitch_v += dt * ((pitch * .25f + cargo) / 1.28f + .23f * accel * coupling);
        t->roll_v += dt * (roll * .25f / .78f + .66f * t->speed * yaw_rate * coupling);
        if (impact > 4) {
            float j = fminf(32, impact * .84f) / s.normal;
            t->heave += j;
            t->speed -= t->grade * j;
            t->slide -= t->bank * j;
            t->pitch_v += limit(pitch * .003f, -.55f, .55f);
            t->roll_v += limit(roll * .005f, -.85f, .85f);
        }
    }
    t->heave += dt * (sum * .25f - (landing ? 0 : G));
    if (!landing) t->y += dt * t->heave;
    /* Only bottomed-out suspension and the skid plate have rigid stops.
     * Do not convert positional correction into launch velocity. */
    float floor = s.centre + s.rock - .30f;
    /* The skid plate can support all four unloaded wheels above a rock. */
    if (s.rock > 0 || t->rock > 0 || (over_rock && t->airborne)) {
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
    /* A tray end can rest on a rock even when both axles droop.
     * Distinguish that support from suspension stop correction. */
    bool plate_support = t->y < floor && floor > s.centre - .1f;
    if (stop > 0 && s.normal < 1.8f)
        floor = fmaxf(floor, t->y + (landing ? stop * axis : fminf(.12f, .58f * stop) - dt * t->heave));
    if (t->y < floor) {
        t->y = floor;
        if (plate_support || s.rock > .2f || t->rock > .2f) {
            /* On the skid plate, a relaxed spring can carry almost no
             * body weight. The wheel and axle still bear their own
             * unsprung weight, but only where the tyre meets the rock. */
            t->airborne = false;
            t->airtime = 0;
            if (t->grip < .12f) {
                for (int i = 0; i < 4; i++)
                    if (seated & (1u << i)) t->load[i] = fmaxf(t->load[i], .22f);
                t->grip = .12f;
            }
        }
        t->heave = fmaxf(t->heave, fminf(0, t->grade * t->speed + t->bank * t->slide));
    }
    rotate_body(t, dt);
    if ((!t->airborne && (fabsf(t->bank) * height > 1.174f || fabsf(s.pitch) > 1.08f)) ||
        fabsf(t->roll) > 1.26f || fabsf(t->pitch) > 1.43f ||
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
    park_on_layer(t, x, z, yaw, false);
}
void park_on_layer(Truck *t, float x, float z, float yaw, bool below) {
    /* Initial suspension chooses the layer from this datum, then
     * computes the actual parked height and spring travel. */
    *t = (Truck){.y = below ? 0 : GATE_DECK,
                 .x = x,
                 .z = z,
                 .yaw = yaw,
                 .low = t->low,
                 .distance = t->distance,
                 .lights = t->lights,
                 .drag = t->drag,
                 .rig = t->rig,
                 .kit = t->kit,
                 .locks = t->locks,
                 .wetness = t->wetness,
                 .snow = t->snow,
                 .grime = t->grime,
                 .coat = t->coat,
                 .livery = t->livery,
                 .parts = t->parts};
    suspension(t, 0, 0, 0);
}

bool settle_recovery(Truck *t, bool offset) {
    /* Park aligns the body to the soil. On a slab or ledge the loaded
     * tyres can put it on a very different plane. Exercise the actual
     * roll limits (including roof load) with horizontal motion held.
     * Level, evenly loaded ground only needs the first step. */
    /* A tiny move from the first safe bank angle can cross the tip
     * threshold again. Give an offset a little room to drive away. */
    float clearance = lift_height(t->kit) + (tyre_radius(t->kit) - .42f);
    if (offset && fabsf(t->bank) * weight_height(t->kit, clearance) > 1.13f) return false;
    bool rough = t->rock > .02f || world_rock_lift(t->x, t->z) > .25f;
    for (int i = 0; i < 4; ++i)
        if (!t->floating && fabsf(t->load[i] - 1) > .65f) rough = true;
    for (int i = 1;; ++i) {
        suspension(t, 1.f / 60, 0, 0);
        if (t->tipped) return false;
        if (rough && i < 48) continue;
        if (!t->airborne && (t->floating || t->grip >= .15f) && fabsf(t->heave) <= .6f &&
            fabsf(t->roll_v) <= .65f && fabsf(t->pitch_v) <= .65f)
            break;
        if (!rough || i >= 72) return false;
    }
    t->speed = t->slide = t->heave = t->pitch_v = t->roll_v = 0;
    for (int i = 0; i < 4; ++i)
        t->spring_v[i] = 0;
    t->brake = t->recovery_brake = true;
    return true;
}

static bool locked(const Truck *t, int i) {
    return t->locks >= (i < 2 ? 2 : 1);
}

/* Work in force / vehicle mass throughout the transfer case. A clutch
 * differential can bias torque towards the planted tyre only as far as
 * its preload plus a multiple of the weaker tyre's available reaction.
 * Locking removes this limit and constrains both half-shafts to one RPM. */
static float powertrain(Truck *t, float demand, float mass, float pedal, float dt) {
    float capacity[4], axle[2];
    float radius = tyre_radius(t->kit);
    float requested = fabsf(demand);
    for (int i = 0; i < 4; i++) {
        /* load is expressed in units of one static corner. Limit the
         * useful impulse from bottoming out on a sharp stone. */
        capacity[i] = .25f * 1.2f * G * fminf(t->load[i], 1.8f) * t->friction[i];
    }
    /* Clutch ramps add clamping force under power. */
    float preload = (1250 + 1100 * pedal) / (mass * radius);
    for (int j = 0; j < 2; j++) {
        int a = j * 2, b = a + 1;
        if (!locked(t, a)) {
            int strong = capacity[a] > capacity[b] ? a : b;
            capacity[strong] = fminf(capacity[strong], preload + 1.35f * capacity[strong ^ 1]);
        }
        axle[j] = capacity[a] + capacity[b];
    }
    /* Start at 50:50, feeding unused torque to the opposite axle.
     * Never create force at a hanging tyre, even with both diffs locked. */
    float delivered = 0;
    for (int j = 0; j < 2; j++) {
        int a = j * 2, b = a + 1;
        float ask = fmaxf(.5f * requested, requested - axle[1 - j]);
        float used = fminf(axle[j], ask);
        float share = limit(.5f * used, used - capacity[b], capacity[a]);
        if (locked(t, a) && axle[j] > 0) share = used * (capacity[a] / axle[j]);
        delivered += used;
        float spin = limit((ask - used) / fmaxf(ask, 1), 0, 1);
        /* Low gearing meters excess wheel speed, especially in crawl.
         * Apply it to the axle so a locked pair stays synchronized. */
        if (t->low && t->mud[a] > 0 && t->mud[b] > 0) spin *= .10f + .50f * pedal;
        for (int i = a; i <= b; i++) {
            float push = i == a ? share : fminf(capacity[b], used - share);
            t->torque[i] = copysignf(push * mass * radius, demand);
            /* The free side can race away, while a spool turns both
             * wheels together. Keep rotational slip separate from travel. */
            float slip = locked(t, i) ? spin : spin * limit(2 * (1 - push / fmaxf(.01f, used)), 0, 1);
            t->slip[i] = slip;
            t->phase[i] =
                remainderf(t->phase[i] + copysignf(slip * (t->low ? 6 : 12) * dt / radius, demand), TAU);
        }
    }
    return copysignf(delivered, demand);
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
    if (t->floating) {
        /* Paddle at walking pace. Water resists high entry speed much
         * more strongly than a gentle approach. Allow a rescue cable
         * to tow faster than the wheels can propel the truck. */
        float target = pad.brake ? 0 : pad.throttle * (pad.throttle < 0 ? 1.5f : 2.2f);
        float resistance = pad.brake ? 5 : target == 0 ? 1.3f : 2.2f;
        float excess = fmaxf(0, fabsf(t->speed) - (t->towed ? 4.f : 2.2f));
        t->speed = approach(t->speed, target, dt * (resistance + 3 * excess));
        t->slide = approach(t->slide, 0, dt * (1.5f + 2 * fabsf(t->slide)));
        return -t->steer * limit(t->speed * .32f, -.85f, .85f);
    }
    if (t->drag && !pad.throttle && !pad.brake && !t->towed && t->grip > .05f) {
        /* Automatic braking brings a coasting truck to rest. Static
         * traction holds it there until either pedal takes over. */
        float strength = limit(t->grip * 1.8f, .55f, 1);
        if (t->surface == SURF_ICE) strength *= .27f;
        t->brake = true;
        t->speed = approach(t->speed - t->grade * gravity * dt, 0, 10 * strength * dt);
        t->slide = approach(t->slide - t->bank * gravity * dt, 0, 10 * strength * dt);
        return -t->steer * limit(t->speed * .29f, -1.5f, 1.5f) / (1 + .045f * fabsf(t->speed));
    }
    float contact = 0, normal = 0, scrub = 0, rut = 0;
    for (int i = 0; i < 4; i++) {
        float load = fminf(1.5f, t->load[i]);
        contact += load * t->friction[i];
        normal += load;
        rut += load * t->sink[i];
        if (i % 2 && locked(t, i)) {
            float bind = fminf(load * t->friction[i], t->load[i - 1] * t->friction[i - 1]);
            scrub += (i < 2 ? .26f : .12f) * fminf(1, bind);
        }
    }
    float grip = normal > .001f ? contact / normal : 0;
    float throttle = limit(pad.throttle, -1, 1);
    float cap = t->low ? 7 * (.7f + .3f * grip) : 18 * grip;
    float target = throttle * (throttle < 0 ? 5 : cap);
    float mass = t->rig == RIG_SCOUT ? 1480 : t->rig == RIG_PICKUP ? 2120 : 1800;
    if (t->kit & KIT_CARGO) mass += 260;
    if (t->kit & KIT_RACK) mass += 55;
    float ratio = t->rig == RIG_PICKUP ? 1.1f : t->rig == RIG_SCOUT ? .93f : 1;
    float engine = (t->low ? 12.8f : 6.4f) * ratio * (1800 / mass) * (.42f / tyre_radius(t->kit));
    /* Retain the grade-dependent torque falloff in each range. */
    float uphill = throttle < 0 ? -t->grade : t->grade;
    float stall = limit((uphill - (t->low ? .80f : .55f)) / .20f, 0, 1);
    engine *= 1 - .90f * stall * stall * (3 - 2 * stall);
    target *= 1 - .19f * fminf(1, t->rock);
    float downhill = t->grade * gravity * dt;
    float resistance = t->resistance + 1.7f * scrub * fabsf(t->steer);
    if (pad.brake || !throttle) {
        float brake = (pad.brake ? 16.f : t->low ? 7.f : 2.8f) * t->grip * grip;
        if (pad.brake || t->low)
            t->speed = approach(t->speed - downhill, 0, (brake + resistance) * dt);
        else {
            t->speed = approach(t->speed, 0, (brake + resistance) * dt) - downhill;
            if (fabsf(t->speed) < .12f && fabsf(t->grade) < .28f) t->speed = 0;
        }
    } else {
        float demand = limit((target - t->speed) / dt, -engine, engine);
        float force = powertrain(t, demand, mass, fabsf(throttle), dt);
        t->speed = approach(t->speed + force * dt - downhill, 0, resistance * dt);
    }
    /* The walls of a deep rut oppose sliding across a cambered bank. */
    t->slide = approach(t->slide - t->bank * gravity * dt, 0, (.9f * grip * gravity + 1.5f * rut) * dt);
    float turn = -t->steer * limit(t->speed * .29f, -1.5f, 1.5f) / (1 + .045f * fabsf(t->speed));
    float agility = t->rig == RIG_SCOUT ? 1.1f : t->rig == RIG_PICKUP ? .91f : 1;
    return turn * agility * (1 - scrub) * fminf(1, t->grip * 1.65f);
}

static DriveResult step(Truck *t, Controls pad, float dt) {
    float x = t->x, z = t->z, old = t->speed, turn = 0;
    t->steer = approach(t->steer, limit(pad.steer, -1, 1), dt * 5);
    /* Give the driver a stable moment to choose a line even with drag
     * off. A pedal, cable or push immediately returns control to physics. */
    if (pad.throttle || pad.brake || pad.winch || t->towed || t->speed || t->slide || t->tipped ||
        t->airborne)
        t->recovery_brake = false;
    t->brake = pad.brake || t->recovery_brake;
    if (t->recovery_brake) return NORMAL;
    for (int i = 0; i < 4; i++)
        t->slip[i] = t->torque[i] = 0;
    bool pull = pad.winch && !t->tipped && !t->airborne;
    if (!pull)
        t->winching = false;
    else if (!t->winching)
        t->winching = world_nearest_tree(x, z, winch_range(t->kit), &t->anchor_x, &t->anchor_z);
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
        /* On ice the chassis can turn faster than the tyres redirect
         * its motion. Resolve the old velocity in the new heading frame.
         * Tyre friction scrubs off the lateral component in traction. */
        if (t->surface == SURF_ICE && turn) {
            float c = cosf(turn * dt), s = sinf(turn * dt), v = t->speed;
            t->speed = c * v + s * t->slide;
            t->slide = c * t->slide - s * v;
        }
        t->speed = limit(t->speed, -34, 34);
        t->slide = limit(t->slide, -30, 30);
        t->yaw = remainderf(t->yaw + turn * dt, TAU);
        float fx = sinf(t->yaw), fz = cosf(t->yaw);
        t->x += dt * (fx * t->speed + fz * t->slide);
        t->z += dt * (fz * t->speed - fx * t->slide);
    }
    DriveResult result = pull && !t->winching ? NO_ANCHOR : NORMAL;
    float ground = world_height(t->x, t->z);
    /* A drop can put the previous position inside a tree or cabin. Block
     * entry from outside but let the truck drive or be towed back out. */
    if (under_viaduct(t->x, t->y, t->z)) {
        if (viaduct_pier(t->x, t->z) && !viaduct_pier(x, z)) result = BLOCKED;
    } else if (t->y < ground + 6 && world_obstacle(t->x, t->z) && !world_obstacle(x, z))
        result = BLOCKED;
    float ux = sinf(t->yaw), uz = cosf(t->yaw);
    if (formations_wall(t->x, t->z, t->y, ux, uz) && !formations_wall(x, z, t->y, ux, uz))
        result = BLOCKED;
    if (result == BLOCKED) {
        t->x = x;
        t->z = z;
        t->speed = t->slide = 0;
        t->winching = false;
    }
    float distance = hypotf(t->x - x, t->z - z);
    t->distance += distance;
    t->spin = fmodf(t->spin + copysignf(distance / tyre_radius(t->kit), t->speed), TAU);
    if (turn != 0 && !t->floating) {
        /* The outside tyre follows the larger radius in a turn. */
        for (int i = 0; i < 4; i++)
            if (!locked(t, i))
                t->phase[i] = remainderf(t->phase[i] - left[i] * turn * dt / tyre_radius(t->kit), TAU);
    }
    suspension(t, dt, limit((t->speed - old) / dt, -15, 12), turn);
    if (t->depth > .1f) {
        t->grime = fmaxf(0, t->grime - dt * .7f);
        if (t->grime < .05f) t->coat = 0;
    } else if (!t->airborne && !t->floating) {
        float dirt = 0, rolling = fminf(1, .5f * fabsf(t->speed));
        for (int i = 0; i < 4; i++)
            dirt = fmaxf(dirt, t->mud[i] * fminf(1, rolling + 2 * t->slip[i]));
        if (dirt > 0 || (rolling && t->surface == SURF_MUD)) {
            t->coat = 1;
            t->grime = fminf(1, t->grime + dt * (.28f * rolling + .9f * dirt));
        } else if (rolling && t->surface == SURF_SAND) {
            t->coat = 2;
            t->grime = fminf(1, t->grime + dt * .22f);
        }
    }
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
