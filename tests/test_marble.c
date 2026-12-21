#include "formation.h"
#include "rally.h"
#include "save.h"
#include "controls.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

/* Changing the section cache order, crossing an old river district
 * or blending into the next band must not move a column or the road. */
static void foundations(void) {
    unsigned plans[3] = {0}, seed = 71;
    for (int j = 0; j < 48; j++, seed = 1664525u * seed + 1013904223u) {
        terrain_seed(seed);
        for (int band = -60; band <= 60; band++) {
            Precinct p = world_precinct(band);
            plans[p.key % 3]++;
            float z = precinct_z(p);
            for (int u = -18; u <= 18; u += 6)
                for (int v = -22; v <= 22; v += 4) {
                    world_precinct(band + 8);
                    assert(fabsf(world_height(p.x + u, z + v) - p.y) < .01f);
                }
            float seam = band * 1200.f;
            assert(fabsf(world_height(p.x, seam - .004f) - world_height(p.x, seam + .004f)) < .2f);
            if (band % 3) continue;
            for (int u = 44; u <= 116; u += 2)
                for (int v = -3; v <= 3; v += 3)
                    assert(fabsf(world_height(p.x + u, p.z + v) - GATE_DECK) < .01f);
            assert(world_ground_sample(p.x + 80, p.z).height < -2);
            assert(fabsf(world_height(p.x - 87.01f, p.z) - world_height(p.x - 86.99f, p.z)) < .2f);
        }
    }
    for (int i = 0; i < 3; i++)
        assert(plans[i] > 1500);
    puts("5,808 seeded courts, approaches, band edges and two-level bridge foundations passed");
}

static int peak;
static void stream(float x, float z) {
    world_update(x, z);
    const Vtx *v;
    int n = formations_mesh(&v);
    assert(n > 0 && n % 3 == 0 && n < 24000);
    if (n > peak) peak = n;
    for (int i = 0; i < n; i += 23) {
        assert(isfinite(v[i].x + v[i].z + v[i].y + v[i].r + v[i].g + v[i].b));
        assert(fabsf(v[i].x + world_origin_x() - x) < 485);
        assert(fabsf(v[i].z + world_origin_z() - z) < 485);
    }
}

/* The road, the water beneath it and the piers occupy the same
 * 2D map cells. Check the actual controls and on-disk representation. */
static void ford(Precinct p, int offset, int hz) {
    float x = p.x + 80 + offset;
    world_warm(x, p.z - 40);
    Truck t = {.drag = true, .low = true, .lights = true};
    park(&t, x, p.z - 40, 0);
    DriveModes mode = {0};
    int next = -8;
    bool pier = false;
    int axis = 0;
    for (int j = 0; j < 48 * hz && t.z < p.z + 41; j++) {
        if (!(j % (hz / 5))) {
            float u = x - t.x;
            float steer = -7.4f * (u * cosf(t.yaw) - 6 * sinf(t.yaw)) / (u * u + 36);
            axis = (int)copysignf(18 + roundf(138 * fminf(1, fabsf(steer))), steer);
        }
        Controls pad =
            drive_controls(&mode, (DrivePad){.a = true, .circle_x = axis}, &t, false, 1.f / hz);
        DriveResult result = drive_step(&t, pad, 1.f / hz);
        world_update(t.x, t.z);
        assert(!t.tipped);
        if (result == BLOCKED) {
            pier = true;
            break;
        }
        if (next > 8 || t.z < p.z + .5f * next) continue;
        assert(t.floating);
        SaveData water = snapshot(&t, .35);
        assert(save_lights(&water) && save_drag(&water) && save_under_bridge(&water));
        Truck resumed = {.drag = true};
        park_on_layer(&resumed, water.x, water.z, water.yaw, save_under_bridge(&water));
        for (int k = 0; k < hz; k++)
            drive_step(&resumed, (Controls){0}, 1.f / hz);
        assert(resumed.floating && fabsf(resumed.y - t.y) < .12f && !resumed.tipped);
        next++;
    }
    if (offset)
        assert(!pier && next == 9 && t.z >= p.z + 41);
    else
        assert(pier && t.floating && t.z < p.z - 4);
}
static void deck(Precinct p, int dir) {
    Truck t = {.low = true};
    world_warm(p.x + 80, p.z);
    park(&t, p.x + 80 - 38 * dir, p.z, dir * 1.57079633f);
    for (int j = 0; j < 1400 && (t.x - p.x - 80) * dir < 38; j++) {
        assert(drive_step(&t, (Controls){.throttle = 1}, 1.f / 30) == NORMAL);
        world_update(t.x, t.z);
        assert(!t.floating && !t.tipped && fabsf(t.y - GATE_DECK) < .3f);
        SaveData drive = snapshot(&t, .5);
        assert(!save_under_bridge(&drive) && !save_drag(&drive));
    }
    assert((t.x - p.x - 80) * dir >= 38);
}

/* Trucks arriving from off-camera should stay put even when the target
 * is straddling a stone. Check after two seconds of suspension settling. */
static void meet(Precinct p, float x, float z, float yaw) {
    NetPose host = {.x = x, .z = z, .yaw = yaw, .id = 100};
    const NetPose *room[NET_PLAYERS + 1] = {NULL, &host};
    for (int driver = 2; driver <= 4; driver++) {
        Truck t = {.drag = true, .low = true};
        assert(rally_park(&t, driver, room, 1, NULL));
        world_warm(t.x, t.z);
        assert(!formations_wall(t.x, t.z, t.y, sinf(t.yaw), cosf(t.yaw)));
        float y = t.y;
        for (int j = 0; j < 60; j++)
            drive_step(&t, (Controls){0}, 1.f / 30);
        assert(fabsf(t.y - y) < .5f && !t.tipped && !t.floating && fabsf(t.roll) < 1.26f);
        assert(!world_obstacle(t.x, t.z));
        if (z == p.z + 4) {
            assert(recover(&t));
            assert(!t.tipped && isfinite(t.y));
        }
    }
}
int main(void) {
    foundations();
    world_init(71, true);
    Precinct p = world_precinct(0);
    assert(formations_solid(p.x + 80, p.z + 2.7f));
    assert(!formations_solid(p.x + 80, p.z));
    for (int hz = 15; hz <= 60; hz *= 2)
        for (int i = -1; i <= 1; i++)
            ford(p, 9 * i, hz);
    deck(p, 1);
    deck(p, -1);
    for (int v = 0; v <= 174; v += 2) {
        float x = world_gate_line(p, v);
        meet(p, x, p.z + v, atan2f(world_gate_line(p, v + 1) - x, 1));
    }
    for (int u = 14; u <= 158; u += 2)
        meet(p, p.x + u, p.z, -1.57079633f);
    for (int b = -6; b <= 6; b++) {
        Precinct c = world_precinct(b);
        for (int j = -40; j <= 40; j += 10)
            stream(c.x + j, precinct_z(c) + j);
        if (b % 3) continue;
        for (int v = 0; v <= 172; v += 8)
            stream(world_gate_line(c, v), c.z + v);
        for (int u = 0; u <= 160; u += 8)
            stream(c.x + u, c.z);
    }
    printf("6 swims, 102 water resumes, 3 pier stops, both deck directions, 483 Meet placements, peak "
           "%d vertices\n",
           peak);
    world_free();
}
