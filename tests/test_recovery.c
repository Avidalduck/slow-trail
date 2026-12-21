/* A world slot is a starting point, not a biome. Recover on the route
 * at the truck's actual position, including canyons far from spawn. */
#include "rally.h"
#include "rig.h"
#include "world.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

static Truck wreck(float x, float z) {
    return (Truck){.x = x,
                   .z = z,
                   .tipped = true,
                   .roll = 3.14f,
                   .speed = -7,
                   .low = true,
                   .drag = true,
                   .lights = true,
                   .locks = 2,
                   .rig = RIG_PICKUP,
                   .kit = KIT_TYRES,
                   .parts = PART_LIGHT,
                   .livery = 7,
                   .distance = 735};
}

static void landing(Truck t, float bowl, uint32_t seed) {
    assert(world_seed() == seed && fabsf(t.z - bowl) < 265 && world_redrock(t.x, t.z) > .3f);
    assert(!t.tipped && !t.airborne && !t.floating && !t.speed && t.depth <= .45f);
    assert(t.low && t.drag && t.lights && t.locks == 2 && t.rig == RIG_PICKUP);
    assert(t.kit == KIT_TYRES && t.parts == PART_LIGHT && t.livery == 7 && t.distance == 735);
    world_warm(t.x, t.z);
    assert(!world_obstacle(t.x, t.z) && !world_canyon_blocked(t.x, t.z) && !site_blocked(t.x, t.z));
    for (int f = 0; f < 30; ++f)
        drive_step(&t, (Controls){0}, 1.f / 30);
    assert(!t.tipped && !t.floating && isfinite(t.y) && fabsf(t.roll) < 1.26f);
}

static void canyon(uint32_t seed, int pocket) {
    world_init(seed, true);
    float bowl;
    world_pocket(pocket, NULL, &bowl);
    const int offsets[] = {-145, -45, -18, 0, 55, 74, 108, 142, 155, 250};
    for (unsigned j = 0; j < sizeof offsets / sizeof *offsets; ++j) {
        float dz = offsets[j], x = world_mesa_x(pocket, dz);
        Truck t = wreck(x + (j % 2 ? 4 : -3), bowl + dz);
        assert(world_redrock(t.x, t.z) > 0);
        world_warm(t.x, t.z);
        assert(recover(&t));
        landing(t, bowl, seed);
        assert(fabsf(t.z - (bowl + dz)) <= (dz == 250 ? 96 : 36));
        if (dz == -45) {
            assert(fabsf(t.z - (bowl + dz)) <= 6 && fabsf(t.x - x) <= 8);
            Truck away = t;
            for (int f = 0; f < 90; ++f)
                drive_step(&away, (Controls){.throttle = 1}, 1.f / 60);
            assert(!away.tipped && away.z > t.z + 1);
        }
        float px = t.x, pz = t.z;
        assert(recover(&t) && t.x == px && t.z == pz);
    }

    /* Everyone resets at once, before anyone has received a new pose. */
    const NetPose *room[NET_PLAYERS + 1] = {0};
    for (int offset = 0; offset <= 250; offset += 125) {
        Truck placed[NET_PLAYERS + 1];
        for (int seat = 1; seat <= NET_PLAYERS; ++seat) {
            Truck t = wreck(world_mesa_x(pocket, offset), bowl + offset);
            assert(rally_park(&t, seat, room, 0, NULL));
            landing(t, bowl, seed);
            for (int other = 1; other < seat; ++other)
                assert(fabsf(t.z - placed[other].z) >= 5.99f);
            placed[seat] = t;
        }
    }
    world_free();
}

int main(void) {
    canyon(3110514735u, 0);
    canyon(71, -2);
    canyon(348729u, 3);
    puts("Redrock recovery: 30 rollovers, repeat resets, drive-offs and 36 simultaneous convoy "
         "placements passed.");
}
