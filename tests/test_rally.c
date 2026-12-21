/* An arrival can see only the anchor on its first tick. Check separation
 * without giving the next simulated client the positions just chosen. */
#include "rally.h"
#include "rig.h"
#include "world.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static int arrivals, furthest;
static Truck starting_truck(void) {
    return (Truck){.rig = RIG_PICKUP,
                   .lights = true,
                   .parts = PART_LIGHT | PART_SNORKEL,
                   .kit = KIT_LIFT | KIT_TYRES,
                   .drag = true,
                   .distance = 123};
}

static void clear(const Truck *t) {
    assert(t->rig == RIG_PICKUP && t->parts == (PART_LIGHT | PART_SNORKEL) &&
           t->kit == (KIT_LIFT | KIT_TYRES));
    assert(t->lights && t->drag && t->distance == 123);
    assert(isfinite(t->y) && isfinite(t->yaw) && t->speed == 0 && !t->tipped && !t->airborne);
    assert(t->depth <= .45f && fabsf(t->bank) <= .56f && fabsf(t->grade) <= .75f);
    assert(!world_obstacle(t->x, t->z) && !world_canyon_blocked(t->x, t->z));
    assert(!site_blocked(t->x, t->z) && world_rock_lift(t->x, t->z) <= .3f);
}

static void arrival(int target, float x, float z, float yaw) {
    NetPose anchor = {.id = 10, .x = x, .z = z, .yaw = yaw};
    const NetPose *seen[NET_PLAYERS + 1] = {0};
    seen[target] = &anchor;
    Truck placed[NET_PLAYERS + 1] = {0};
    for (int i = 1; i <= NET_PLAYERS; i++) {
        if (i == target) continue;
        Truck t = starting_truck();
        assert(rally_park(&t, i, seen, target, NULL));
        clear(&t);
        float d = hypotf(t.x - x, t.z - z);
        assert(d >= 4.8f);
        if (x == 0 && z == 0) assert(d < 15);
        if (d > furthest) furthest = (int)ceilf(d);
        for (int j = 1; j < i; j++) {
            if (j == target) continue;
            if (hypotf(t.x - placed[j].x, t.z - placed[j].z) < 4.8f) {
                fprintf(stderr, "overlap P%d/P%d by P%d at %.2f %.2f, yaw %.2f\n", i, j, target, x, z,
                        yaw);
                assert(0);
            }
        }
        placed[i] = t;
        arrivals++;
    }
}
static void staggered(void) {
    NetPose p[NET_PLAYERS + 1] = {{0}};
    const NetPose *seen[NET_PLAYERS + 1] = {0};
    Truck t = starting_truck(), before = t;
    assert(!rally_park(&t, 2, seen, 1, NULL));
    assert(!rally_park(&t, 1, seen, 1, NULL));
    assert(!rally_park(&t, 0, seen, 1, NULL));
    assert(!rally_park(&t, 4, seen, 5, NULL));
    p[1].flags = NET_STAGING;
    seen[1] = &p[1];
    assert(!rally_park(&t, 2, seen, 1, NULL));
    assert(memcmp(&t, &before, sizeof t) == 0);
    p[1].flags = NET_FIXED;
    Site wreck = {0, -6};
    int order[] = {4, 2, 3, 2};
    for (int k = 0; k < 4; k++) {
        int i = order[k];
        seen[i] = NULL;
        assert(rally_park(&t, i, seen, 1, &wreck));
        clear(&t);
        assert(hypotf(t.x - wreck.x, t.z - wreck.z) >= 4.8f);
        for (int j = 1; j <= NET_PLAYERS; j++)
            if (seen[j]) assert(hypotf(t.x - p[j].x, t.z - p[j].z) >= 4.8f);
        p[i] = (NetPose){.x = t.x, .z = t.z};
        seen[i] = &p[i];
    }
    seen[4] = NULL;
    park(&t, 0, 0, 0);
    assert(rally_park(&t, 4, seen, 0, &wreck));
    clear(&t);
    for (int j = 1; j < 4; j++)
        assert(hypotf(t.x - p[j].x, t.z - p[j].z) >= 4.8f);
}
// All four consoles can recall a camp between two radio updates. No
// client gets to see another driver at the destination before parking.
static void same_tick(float z) {
    const NetPose *seen[NET_PLAYERS + 1] = {0};
    Truck placed[NET_PLAYERS + 1] = {0};
    NetPose poses[NET_PLAYERS + 1] = {0};
    for (int i = 1; i <= NET_PLAYERS; i++) {
        float oz = z - 50.f - 6.f * i;
        poses[i] = (NetPose){.x = world_trail(oz).x, .z = oz};
        seen[i] = &poses[i];
    }
    TrailPoint road = world_trail(z);
    for (int i = 1; i <= NET_PLAYERS; i++) {
        seen[i] = NULL;
        Truck t = starting_truck();
        park(&t, road.x, z, atanf(road.dx_dz));
        assert(rally_park(&t, i, seen, 0, NULL));
        clear(&t);
        for (int j = 1; j < i; j++)
            assert(hypotf(t.x - placed[j].x, t.z - placed[j].z) >= 5.99f);
        placed[i] = t;
        seen[i] = &poses[i];
    }
    for (int i = 1; i <= NET_PLAYERS; i++)
        poses[i] = (NetPose){.x = placed[i].x, .z = placed[i].z};
    for (int i = 1; i <= NET_PLAYERS; i++) {
        seen[i] = NULL;
        Truck t = placed[i];
        t.tipped = true;
        assert(right_truck(&t, i, seen, NULL));
        assert(t.x == placed[i].x && t.z == placed[i].z);
        seen[i] = &poses[i];
    }
}

/* A radio snapshot can show players shoulder to shoulder or even in
 * the same spot after a delayed impact. Each sees only the old poses. */
static void right_convoy(void) {
    Truck base = starting_truck();
    world_warm(0, 0);
    park(&base, 0, 0, 0);
    base.tipped = base.towed = base.winching = true;
    base.roll = 3.1f;
    NetPose p = {.y = base.y, .flags = NET_FIXED};
    const NetPose *seen[NET_PLAYERS + 1] = {NULL, &p, &p, &p, &p};
    Truck placed[NET_PLAYERS + 1];
    for (int seat = 1; seat <= NET_PLAYERS; ++seat) {
        Truck t = base;
        seen[seat] = NULL;
        assert(right_truck(&t, seat, seen, NULL));
        assert(!t.towed && !t.winching && !t.tipped && t.yaw == base.yaw);
        float d = hypotf(t.x, t.z);
        assert(d >= 4.8f && d <= 5.01f);
        for (int j = 1; j < seat; ++j)
            assert(hypotf(t.x - placed[j].x, t.z - placed[j].z) >= 4.8f);
        placed[seat] = t;
        seen[seat] = &p;
    }
    p.x = 2.2f;
    Truck t = base;
    assert(right_truck(&t, 1, seen, NULL) && t.x == 0 && t.z == 0);
    p.x = 0;
    p.flags = NET_STAGING;
    assert(right_truck(&t, 1, seen, NULL) && t.x == 0 && t.z == 0);
    Site wreck = {0, 0};
    assert(right_truck(&t, 0, NULL, &wreck) && hypotf(t.x, t.z) >= 4.8f);
    assert(!right_truck(&t, NET_PLAYERS + 1, seen, NULL));
}

// When each player chooses a different truck, positions relative to
// those targets can coincide. Combine every driver's independent result
// for "stay", three Meet choices and the Home cabin, all in one tick.
static void mixed(void) {
    NetPose poses[NET_PLAYERS + 1] = {{0}};
    const NetPose *seen[NET_PLAYERS + 1] = {0};
    Truck result[NET_PLAYERS + 1][NET_PLAYERS + 2] = {0};
    for (int i = 1; i <= NET_PLAYERS; i++) {
        poses[i].z = -6.f * (i - 1);
        seen[i] = &poses[i];
    }
    for (int i = 1; i <= NET_PLAYERS; i++) {
        seen[i] = NULL;
        for (int target = 1; target <= NET_PLAYERS + 1; target++) {
            Truck t = starting_truck();
            if (target == i)
                park(&t, poses[i].x, poses[i].z, 0);
            else if (target > NET_PLAYERS) {
                park(&t, world_trail(24).x, 24, 0);
                assert(rally_park(&t, i, seen, 0, NULL));
            } else
                assert(rally_park(&t, i, seen, target, NULL));
            result[i][target] = t;
        }
        seen[i] = &poses[i];
    }
    for (int set = 0; set < 625; set++) {
        int choice = set;
        Truck selected[NET_PLAYERS + 1];
        for (int i = 1; i <= NET_PLAYERS; i++) {
            Truck t = result[i][1 + choice % 5];
            choice /= 5;
            for (int j = 1; j < i; j++)
                assert(hypotf(t.x - selected[j].x, t.z - selected[j].z) >= 4.8f);
            selected[i] = t;
        }
    }
}

int main(void) {
    unsigned seeds[] = {71, 3579, 1827361};
    for (int k = 0; k < 3; k++) {
        world_init(seeds[k], k != 1);
        world_warm(0, 0);
        right_convoy();
        mixed();
        staggered();
        same_tick(24);
        same_tick(-3576);
        same_tick(3624);
        same_tick(0);
        same_tick(9.5f);
        for (int slot = 1; slot <= NET_PLAYERS; slot++) {
            arrival(slot, 0, 0, 0);
            float z = slot * 142 - 300;
            arrival(slot, world_trail(z).x, z, .8f);
            arrival(slot, world_river_x(z), z, 1.6f);
            for (int line = 0; line < 3; line++) {
                float x;
                world_crawl_line(line, 0, .24f * slot, &x, &z);
                arrival(slot, x, z, -.61f * slot);
            }
        }
        world_free();
    }
    printf("Rally: %d simultaneous arrivals, furthest %d m, staggered joins, occupied resets and "
           "invalid targets passed.\n",
           arrivals, furthest);
}
