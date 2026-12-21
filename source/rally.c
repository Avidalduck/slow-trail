#include "rally.h"
#include "world.h"
#include "formation.h"
#include <math.h>
#include <stddef.h>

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
    // repeated resets stay put. Any lateral offset within a row is safe.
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
    bool warmed = false;
    for (int k = 0; k < 13; k++) {
        float tz = nearest + span * (k % 2 ? (k + 1) / 2 : -k / 2);
        TrailPoint p = nearest_trail(x, tz);
        if (!warmed) {
            world_warm(p.x, tz);
            warmed = true;
        }
        if (try_park(t, p.x, tz, atanf(p.dx_dz), peers, wreck)) return true;
    }
    world_warm(t->x, t->z);
    return false;
}
