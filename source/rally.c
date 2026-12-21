#include "rally.h"
#include "world.h"
#include "formation.h"
#include <math.h>
#include <stddef.h>

/* Use the convoy's bumper and side clearances. Two trucks parked abreast
 * can be much closer than the buffer used for a blind Meet arrival. */
static bool overlaps(const Truck *t, const NetPose *p, const Truck *start) {
    float dx = p->x - t->x, dz = p->z - t->z;
    if (dx * dx + dz * dz > 4.8f * 4.8f || fabsf(p->y - t->y) > 3.2f) return false;
    /* Completely coincident wrecks have no separating direction. Leave
     * room for the other driver's simultaneous turn onto their wheels. */
    if (fabsf(start->x - p->x) < .5f && fabsf(start->z - p->z) < .5f) return true;
    float a = fabsf(cosf(p->yaw - t->yaw)), b = fabsf(sinf(p->yaw - t->yaw));
    float length = 1.72f * (1 + a) + .97f * b + .055f;
    float width = .97f * (1 + a) + 1.72f * b + .055f;
    for (int i = 0; i < 2; ++i) {
        float yaw = i ? p->yaw : t->yaw, fx = sinf(yaw), fz = cosf(yaw);
        if (fabsf(dx * fx + dz * fz) > length || fabsf(dx * fz - dz * fx) > width) return false;
    }
    return true;
}

static float recovery_floor(float x, float z, bool below) {
    return fmaxf(0, below ? world_ground_sample(x, z).height : world_height(x, z));
}

static bool try_right(Truck *t, float x, float z, bool below, float bed, int self,
                      const NetPose *peers[], const Site *wreck) {
    if (wreck && hypotf(x - wreck->x, z - wreck->z) < 4.8f) return false;
    if (world_canyon_blocked(x, z) || site_blocked(x, z)) return false;
    float fx = sinf(t->yaw), fz = cosf(t->yaw);
    /* The viaduct kerbs don't block the river, and its piers don't
     * block the deck. Check both ends of the chassis for trees, too. */
    for (int i = -1; i <= 1; ++i) {
        float u = x + i * fx, v = z + i * fz;
        if (below ? viaduct_pier(u, v) : world_obstacle(u, v)) return false;
    }
    Truck next = *t;
    park_on_layer(&next, x, z, t->yaw, below);
    if (below != under_viaduct(x, next.y, z) || fabsf(next.y - bed) > 3 ||
        formations_wall(x, z, next.y, fx, fz))
        return false;
    if (peers)
        for (int i = 1; i <= NET_PLAYERS; ++i) {
            const NetPose *p = peers[i];
            if (i == self || !p || (p->flags & NET_STAGING)) continue;
            if (overlaps(&next, p, t)) return false;
        }
    /* A nudge onto a tall boulder has to pass the height test from
     * both spots, including a second reset at the new position. */
    bool moved = x != t->x || z != t->z;
    if (!settle_recovery(&next, moved) || fabsf(next.y - bed) > 3 ||
        (moved && fabsf(next.y - recovery_floor(x, z, below)) > 3) ||
        formations_wall(x, z, next.y, fx, fz))
        return false;
    *t = next;
    return true;
}

bool right_truck(Truck *t, int self, const NetPose *peers[NET_PLAYERS + 1], const Site *wreck) {
    if (!t || self < 0 || self > NET_PLAYERS || !isfinite(t->x) || !isfinite(t->z) || !isfinite(t->y) ||
        !isfinite(t->yaw))
        return false;
    world_warm(t->x, t->z);
    bool below = under_viaduct(t->x, t->y, t->z);
    float bed = recovery_floor(t->x, t->z, below);
    if (try_right(t, t->x, t->z, below, bed, self, peers, wreck)) return true;

    /* Same yaw, same layer. Search a few metres in the loaded tiles,
     * favouring different directions for simultaneous convoy recoveries.
     * Never send a failed attempt to a distant trail or down a cliff. */
    static const float radius[] = {.25f, .5f, 1, 1.5f, 2, 2.5f, 3, 3.5f, 4, 5};
    static const float dir[] = {1, .70710678f, 0, -.70710678f, -1, -.70710678f, 0, .70710678f};
    for (unsigned k = 0; k < sizeof radius / sizeof *radius; ++k)
        for (int j = 0; j < 8; ++j) {
            int d = 2 * self + j;
            float x = t->x + radius[k] * dir[d % 8], z = t->z + radius[k] * dir[(d + 6) % 8];
            if (try_right(t, x, z, below, bed, self, peers, wreck)) return true;
        }
    return false;
}

/* The second X is an explicit request to leave a pocket. Test the exit
 * on a copy so failed searches cannot move the truck or earn distance. */
static bool can_leave(Truck t, int direction, bool below) {
    float x = t.x, z = t.z;
    t.low = true;
    for (int i = 0; i < 15; ++i) {
        if (drive_step(&t, (Controls){.throttle = .7f * direction}, 1.f / 30) == BLOCKED) return false;
        if (t.tipped || site_blocked(t.x, t.z) || world_canyon_blocked(t.x, t.z)) return false;
    }
    float travel = (t.x - x) * sinf(t.yaw) + (t.z - z) * cosf(t.yaw);
    return direction * travel > .55f && !t.airborne && under_viaduct(t.x, t.y, t.z) == below;
}

bool unstick_truck(Truck *t, int self, const NetPose *peers[NET_PLAYERS + 1], const Site *wreck) {
    if (!t || !t->recovery_brake || t->tipped || self < 0 || self > NET_PLAYERS ||
        !isfinite(t->x) || !isfinite(t->y) || !isfinite(t->z) || !isfinite(t->yaw))
        return false;
    bool below = under_viaduct(t->x, t->y, t->z);
    float bed = recovery_floor(t->x, t->z, below);
    /* First back up, then look to either side. Keep the same heading,
     * height limits, peer clearance and bridge layer as ordinary recovery. */
    static const int step[] = {0, 1, -1, 2, -2, 3, -3, 4};
    for (float r = 2; r <= 5; r += 1.5f)
        for (int i = 0; i < 8; ++i) {
            float yaw = t->yaw + .78539816f * step[i];
            float x = t->x - r * sinf(yaw), z = t->z - r * cosf(yaw);
            Truck next = *t;
            if (!try_right(&next, x, z, below, bed, self, peers, wreck) ||
                fabsf(next.y - t->y) > 3) continue;
            if (!can_leave(next, -1, below) && !can_leave(next, 1, below)) continue;
            *t = next;
            return true;
        }
    return false;
}

bool resume_stable(Truck *t, bool below) {
    float fx = sinf(t->yaw), fz = cosf(t->yaw);
    if ((!below && world_obstacle(t->x, t->z)) || formations_wall(t->x, t->z, t->y, fx, fz) ||
        fabsf(t->bank) > 1.2f || fabsf(t->grade) > 1.45f)
        return false;
    if (below || biome_world() < 0) return true;
    float lift = world_rock_lift(t->x, t->z);
    for (int i = 0; i < 4; i++) lift = fmaxf(lift, t->tyre_lift[i]);
    if (lift < .02f) return true;
    Truck next = *t;
    if (!settle_recovery(&next, false) || formations_wall(t->x, t->z, next.y, fx, fz))
        return false;
    *t = next;
    return true;
}

bool resume_nearby(Truck *t, bool below) {
    if (right_truck(t, 0, NULL, NULL)) return true;
    if (below || biome_world() < 0) return false;
    /* An old road may now pass through a tower wider than the reset
     * radius. Search around it, retaining heading and preferring the
     * same elevation. The ordinary X reset never takes this path. */
    float bed = recovery_floor(t->x, t->z, false);
    for (int r = 6; r <= 16; r += 2) {
        for (int i = 0; i < 12; ++i) {
            float x = t->x + r * cosf(.52359878f * i);
            float z = t->z + r * sinf(.52359878f * i);
            float y = recovery_floor(x, z, false);
            if (fabsf(y - bed) <= 4 && try_right(t, x, z, false, y, 0, NULL, NULL)) return true;
        }
    }
    return false;
}

static bool open_spot(float x, float z, const NetPose *peers[], const Site *wreck) {
    if (wreck && hypotf(x - wreck->x, z - wreck->z) < 4.8f) return false;
    for (int i = 1; i <= NET_PLAYERS; i++)
        if (peers[i] && hypotf(x - peers[i]->x, z - peers[i]->z) < 4.8f) return false;
    return true;
}
static bool try_park(Truck *t, float x, float z, float yaw, const NetPose *peers[], const Site *wreck) {
    if (!open_spot(x, z, peers, wreck) || world_obstacle(x, z) || site_blocked(x, z) ||
        world_canyon_blocked(x, z) || world_rock_lift(x, z) > .3f)
        return false;
    Truck next = *t;
    park(&next, x, z, yaw);
    if (next.depth > .45f || fabsf(next.grade) > .75f || fabsf(next.bank) > .56f) return false;
    /* Meet can put the two axles on different slabs, even when
     * the centre of the truck is on flat ground. Test the whole rig. */
    float fx = sinf(yaw), fz = cosf(yaw);
    if (formations_wall(x, z, next.y, fx, fz) || next.rock > .28f) return false;
    for (int i = 0; i < 4; i++) {
        float a = i < 2 ? 1.61f : -1.61f, b = i % 2 ? .94f : -.94f;
        float u = x + a * fx + b * fz, v = z + a * fz - b * fx;
        if (next.tyre_lift[i] > .3f || world_rock_lift(u, v) > .4f ||
            fabsf(world_height(u, v) - next.y - a * next.grade - b * next.bank) > .62f)
            return false;
    }
    *t = next;
    return true;
}

/* Choose the route at the crash site, before snapping to any road. The
 * three mountain roads are across the river from the sandstone wash.
 * Use the actual pocket for this seed, including south of the origin. */
static bool on_trail(Truck *t, float x, float z, float nearest, float span, const NetPose *peers[],
                     const Site *wreck) {
    bool canyon = world_redrock(x, z) > 0;
    float bowl = 0;
    int pocket = 0;
    if (canyon) {
        pocket = world_pocket_near(z + 1200.f);
        world_pocket(pocket, NULL, &bowl);
    }
    float warm_x = 0, warm_z = 0;
    bool warmed = false;
    for (int k = 0; k < (canyon ? 23 : 13); k++) {
        /* First alternate nearby rows. At the outer cliffs keep looking
         * inward toward this arch, still on the same seat's grid. */
        int row = k % 2 ? -(k + 1) / 2 : k / 2;
        if (k >= 13) row = nearest > bowl ? 6 - k : k - 6;
        float tz = nearest + span * row;
        TrailPoint p = canyon ? world_mesa_line(pocket, tz - bowl) : nearest_trail(x, tz);
        if (canyon && world_redrock(p.x, tz) < .5f) continue;
        /* Rock and tree contacts come from streamed near tiles. Reuse them
         * within a row, but reload before probing beyond the near ring. */
        if (!warmed || fabsf(tz - warm_z) > 24 || fabsf(p.x - warm_x) > 24) {
            world_warm(p.x, tz);
            warm_x = p.x;
            warm_z = tz;
            warmed = true;
        }
        float yaw = atanf(p.dx_dz);
        if (try_park(t, p.x, tz, yaw, peers, wreck)) return true;
        if (canyon && (try_park(t, p.x - 2.5f, tz, yaw, peers, wreck) ||
                       try_park(t, p.x + 2.5f, tz, yaw, peers, wreck)))
            return true;
    }
    world_warm(t->x, t->z);
    return false;
}

bool recover(Truck *t) {
    const NetPose *empty[NET_PLAYERS + 1] = {0};
    return on_trail(t, t->x, t->z, t->z, 6, empty, NULL);
}

bool rally_cabin(Truck *t, int index, int self, const NetPose *peers[NET_PLAYERS + 1],
                 const Site *wreck) {
    if (!t || index < 0 || index >= world_cabin_count()) return false;
    float x, z;
    world_cabin_at(index, &x, &z);
    /* Aim for the pullout, not the building. Resolve the spot against
     * loaded scenery and the same slot grid as Meet before moving. */
    Truck next = *t;
    next.x = world_trail(z).x;
    next.z = z;
    const NetPose *empty[NET_PLAYERS + 1] = {0};
    bool ok = self ? rally_park(&next, self, peers, 0, wreck)
                   : on_trail(&next, next.x, z, z, 6, empty, wreck);
    /* A fallback beyond the loaded pullout would leave the driver out
     * of sight of the cabin. Keep the starting position in that case. */
    if (!ok || hypotf(next.x - x, next.z - z) > 42) {
        world_warm(t->x, t->z);
        return false;
    }
    *t = next;
    return true;
}

bool rally_park(Truck *t, int self, const NetPose *peers[NET_PLAYERS + 1], int target,
                const Site *wreck) {
    if (!t || !peers || self < 1 || self > NET_PLAYERS || target < 0 || target > NET_PLAYERS ||
        self == target)
        return false;
    float x = t->x, z = t->z;
    const NetPose *a = target ? peers[target] : NULL;
    if (target) {
        if (!a || (a->flags & NET_STAGING)) return false;
        x = a->x;
        z = a->z;
        world_warm(x, z);
    }
    // All destinations share one world-space grid, even when players
    // pick different Meet targets or a cabin in the same radio interval.
    // Give each slot every fourth 6 m row. Use the nearest row first so
    // repeat trips stay put. Any lateral offset within a row is safe.
    static const int8_t shift[] = {0, -3, 3, -9, 9};
    const float span = 6.f * NET_PLAYERS;
    float nearest = roundf((z - shift[self]) / span) * span + shift[self];
    if (target) {
        // Try each side of the target, with a preference for the rear.
        // On cliffs and deep water widen the search before using the road.
        float side = sinf(a->yaw) > 0 ? -6.f : 6.f;
        float next = nearest > z ? -span : span;
        for (int k = 0; k < 3; k++) {
            float tz = nearest + (k == 0 ? 0 : k == 1 ? next : -next);
            for (int j = 0; j <= (k ? 10 : 6); j++) {
                float tx = x + side * (j % 2 ? (j + 1) / 2 : -j / 2);
                if (try_park(t, tx, tz, a->yaw, peers, wreck)) return true;
            }
        }
    }
    return on_trail(t, x, z, nearest, span, peers, wreck);
}
