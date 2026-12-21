/* X and the rollover tap stay on site. Cabin and legacy save placement
 * still use a separate road search, including far from spawn. */
#include "formation.h"
#include "rally.h"
#include "rig.h"
#include "surface.h"
#include "world.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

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

static Truck exact(float x, float z, float yaw, bool below, unsigned kit) {
    Truck t = wreck(x, z);
    t.kit = kit;
    t.drag = false;
    t.grime = .65f;
    t.coat = 1;
    t.snow = .7f;
    t.wetness = .9f;
    world_warm(x, z);
    park_on_layer(&t, x, z, yaw, below);
    t.tipped = t.airborne = t.winching = t.towed = true;
    t.roll = -3.1f;
    t.pitch = 1.4f;
    t.y += 1;
    t.roll_v = t.heave = t.pitch_v = t.speed = t.slide = -5;
    t.anchor_x = t.spin = t.spring_v[3] = t.torque[2] = t.slip[0] = 1;
    for (int attempt = 0; attempt < 2; ++attempt) {
        assert(right_truck(&t, 0, NULL, NULL));
        assert(t.x == x && t.z == z && t.yaw == yaw && t.distance == 735);
        assert(!t.tipped && !t.airborne && !t.towed && !t.winching && !t.anchor_x);
        assert(!t.speed && !t.slide && !t.heave && !t.pitch_v && !t.roll_v && !t.spin);
        assert(t.kit == kit && t.low && !t.drag && t.lights && t.locks == 2 && t.rig == RIG_PICKUP);
        assert(t.parts == PART_LIGHT && t.livery == 7 && t.coat == 1 && t.grime == .65f);
        assert(t.snow == .7f && t.wetness == .9f && isfinite(t.y) && fabsf(t.roll) < 1.26f);
        for (int i = 0; i < 4; ++i) {
            assert(!t.slip[i] && !t.torque[i] && !t.spring_v[i]);
            assert(t.spring[i] >= -.205f && t.spring[i] <= .265f);
        }
        for (int frame = 0; frame < 90; ++frame)
            drive_step(&t, (Controls){.steer = .3f}, 1.f / 30);
        assert(t.brake && !t.tipped && !t.airborne && t.x == x && t.z == z && t.yaw == yaw);
    }
    return t;
}

static void slopes(void) {
    world_init(71, true);
    const unsigned kit = KIT_LIFT | KIT_TYRES | KIT_CARGO | KIT_RACK;
    Truck t = exact(-151.2f, 710, -1.57079633f, false, kit);
    assert(t.grade > .4f && t.bank > .1f && t.grip > .7f);
    Truck pulled = t;
    pulled.towed = true;
    drive_step(&pulled, (Controls){0}, 1.f / 30);
    assert(!pulled.recovery_brake && !pulled.brake);
    for (int frame = 0; frame < 60; ++frame)
        drive_step(&t, (Controls){.throttle = 1}, 1.f / 60);
    assert(!t.recovery_brake && !t.tipped && t.x < -151.5f);
    t = exact(-189.2f, 710, -1.57079633f, false, 0);
    assert(t.grade > .9f && fabsf(nearest_trail(t.x, t.z).x - t.x) > 80);
    float x, z;
    world_crawl_line(CRAWL_PRIMER, 0, .15f, &x, &z);
    t = exact(x, z, 0, false, kit);
    assert(t.rock > .2f && t.grip > .4f);
    /* A loaded truck across the slope would tip next frame. */
    t = wreck(-189.2f, 710);
    t.kit = kit;
    assert(right_truck(&t, 0, NULL, NULL));
    assert(t.yaw == 0 && hypotf(t.x + 189.2f, t.z - 710) <= 5.01f);
    drive_step(&t, (Controls){.brake = true}, 1.f / 60);
    assert(!t.tipped);
    /* No stable surface within five metres of this wall. Never commit
     * a partial placement or quietly lose several hundred metres. */
    t = wreck(-229, 89);
    Truck original = t;
    assert(!right_truck(&t, 0, NULL, NULL) && !memcmp(&original, &t, sizeof t));
    world_warm(0, 0);
    assert(world_nearest_tree(0, 0, 23, &x, &z));
    t = wreck(x, z);
    t.yaw = .46f;
    assert(right_truck(&t, 0, NULL, NULL));
    assert(!world_obstacle(t.x, t.z) && t.yaw == .46f && hypotf(t.x - x, t.z - z) <= 5.01f);
    world_free();
}

static void levels(int climate) {
    biome_set(climate);
    world_init(71, true);
    Precinct p = world_precinct(0);
    float x = p.x + 89;
    Truck deck = exact(x, p.z, .81f, false, 0);
    assert(!deck.floating && fabsf(deck.y - GATE_DECK) < .1f);
    Truck river = exact(x, p.z, -.42f, true, KIT_TYRES);
    assert(under_viaduct(x, river.y, p.z) && !viaduct_pier(x, p.z));
    if (climate == BIOME_FROST) {
        assert(river.surface == SURF_ICE && !river.floating && river.depth == 0);
        for (int i = 0; i < 4; ++i)
            assert(!river.mud[i] && !river.sink[i] && river.friction[i] < .3f);
        river.speed = 6;
        drive_step(&river, (Controls){.steer = 1, .throttle = 1}, .1f);
        assert(fabsf(river.slide) > .05f && !river.recovery_brake);
        river.drag = true;
        float before = river.speed;
        drive_step(&river, (Controls){0}, .1f);
        assert(river.speed < before && river.speed > before - .4f);
    } else {
        assert(river.floating && river.depth > .5f && river.surface == SURF_WATER);
        drive_step(&river, (Controls){.throttle = -1}, .1f);
        assert(river.speed < 0 && !river.recovery_brake);
    }
    world_free();
    biome_set(-1);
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

    /* Separate road parking still reserves one row per convoy seat. */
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

static void repeated_ledge(void) {
    /* An offset on the outer slab was within 3 m of the crash, but 3.06 m
     * above its own bed. Resetting again used to move the truck twice. */
    biome_set(BIOME_REDROCK);
    world_init(71, true);
    float x, z;
    world_crawl_line(0, 0, .2f, &x, &z);
    x += 8 * sinf(163 * .8f);
    z += 8 * cosf(163 * .217f);
    world_warm(x, z);
    Truck t = {.kit = KIT_TYRES | KIT_LIFT, .rig = RIG_PICKUP, .snow = 1, .wetness = 1};
    park(&t, x, z, remainderf(163 * .49f, 6.2831853f));
    t.tipped = true;
    t.roll = 3.14f;
    assert(right_truck(&t, 0, NULL, NULL));
    Truck first = t;
    assert(hypotf(t.x - x, t.z - z) <= 5 && !t.tipped);
    assert(right_truck(&t, 0, NULL, NULL));
    assert(t.x == first.x && t.z == first.z && t.y == first.y && t.yaw == first.yaw);
    world_free();
    biome_set(-1);
}

/* This pocket has opposing rock faces. Ordinary recovery can stand
 * upright in it. The optional second press must find a usable way out. */
static void pocket(void) {
    biome_set(BIOME_REDROCK);
    world_init(71, true);
    Truck t = {.low = true, .drag = true};
    world_warm(-337.92062f, 2189.45410f);
    park(&t, -337.92062f, 2189.45410f, 6.12054873f);
    for (int i = 0; i < 150; ++i) drive_step(&t, (Controls){.throttle = .70f}, 1.f / 30);
    Truck before = t;
    assert(!unstick_truck(&t, 0, NULL, NULL));
    assert(right_truck(&t, 0, NULL, NULL));
    assert(t.recovery_brake && t.x == before.x && t.z == before.z);
    Truck parked = t;
    assert(unstick_truck(&t, 0, NULL, NULL));
    float delta = hypotf(t.x - parked.x, t.z - parked.z);
    assert(delta > 1.9f && delta < 5.01f && fabsf(t.y - parked.y) <= 3);
    assert(t.distance == before.distance && t.yaw == before.yaw && t.recovery_brake);
    assert(!t.tipped && !t.airborne && !t.speed && !t.slide);
    float best = 0;
    for (int i = -1; i <= 1; i += 2) {
        Truck drive = t;
        for (int j = 0; j < 30; ++j)
            drive_step(&drive, (Controls){.throttle = i * .7f}, 1.f / 60);
        if (!drive.tipped && !drive.airborne)
            best = fmaxf(best, hypotf(drive.x - t.x, drive.z - t.z));
        assert(!unstick_truck(&drive, 0, NULL, NULL));
    }
    assert(best > .55f);
    /* A convoy mate occupies the preferred escape. Don't stack the trucks. */
    NetPose other = {.x = t.x, .z = t.z, .y = t.y, .yaw = t.yaw};
    const NetPose *peers[NET_PLAYERS + 1] = {[2] = &other};
    Truck convoy = parked;
    if (unstick_truck(&convoy, 1, peers, NULL))
        assert(hypotf(convoy.x - t.x, convoy.z - t.z) > 1.9f);
    else
        assert(!memcmp(&convoy, &parked, sizeof parked));
    printf("Sandstone pocket, second X moved %.2f m, clear run %.2f m\n", delta, best);
    world_free();
    biome_set(-1);
}

int main(void) {
    pocket();
    repeated_ledge();
    slopes();
    levels(BIOME_PINE);
    levels(BIOME_FROST);
    levels(BIOME_REDROCK);
    canyon(3110514735u, 0);
    canyon(71, -2);
    canyon(348729u, 3);
    puts("In-place recovery on slopes, slabs, water, ice and bridges, blocked spots, 30 canyon "
         "road recoveries and 36 convoy arrivals passed.");
}
