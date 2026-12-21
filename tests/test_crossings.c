/* A bridge must be accessible on both levels. Exercise approaches,
 * exits and reset through the normal controls and streaming system. */
#include "controls.h"
#include "formation.h"
#include "rally.h"
#include "save.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

static void survey(void) {
    for (int seed = 1; seed <= 5; seed += 2) {
        terrain_seed(seed * 71);
        for (int d = -2; d <= 2; d++)
            for (int i = 0; i < CROSSCUT_COUNT; i++) {
                Crosscut c = world_cut(d, i);
                assert(c.west < c.x - CUT_HALF && c.x + CUT_HALF < c.east);
                assert(fabsf(world_height(c.x, c.z) - c.y) < .01f);
                assert(fabsf(world_ground_sample(c.x, c.z).height - c.y + 8) < .01f);
                assert(world_cut_rail(c.x, c.z + CUT_WIDTH - .2f));
                assert(!world_cut_rail(c.x, c.z));
                for (float x = c.west - 5; x < c.east + 5; x += .75f) {
                    float h = world_height(x, c.z);
                    float grade = (world_height(x + .75f, c.z) - h) / .75f;
                    float bank = (world_height(x, c.z + .84f) - world_height(x, c.z - .84f)) / 1.68f;
                    assert(fabsf(grade) < 1.28f && fabsf(bank) < .85f);
                }
            }
    }
}

static void restart(Crosscut c, bool below) {
    Truck t = {.low = true};
    world_warm(c.x, c.z);
    park_on_layer(&t, c.x, c.z, below ? 0 : 1.57079633f, below);
    SaveData save = snapshot(&t, .5);
    assert(save_under_bridge(&save) == below);
    t.tipped = true;
    t.roll = 3.14159265f;
    assert(right_truck(&t, 0, NULL, NULL));
    assert(!t.tipped && t.x == c.x && t.z == c.z);
    assert(fabsf(t.y - (c.y - (below ? 8 : 0))) < .2f);
}

static void drive(Crosscut c, int dir, bool below) {
    float x = below ? c.x : dir > 0 ? c.west - 5 : c.east + 5;
    float yaw = below ? (dir > 0 ? 0 : 3.14159265f) : dir * 1.57079633f;
    float target = below ? 30 : c.east - c.west + 8;
    Truck t = {.low = true, .drag = true};
    DriveModes mode = {.crawl = true};
    world_warm(x, c.z);
    park_on_layer(&t, x, c.z, yaw, below);
    float mark = 0;
    int last = 0;
    for (int i = 0; i < (2 * target + 10) * 30; i++) {
        if (!(i % 3)) world_update(t.x, t.z);
        Controls pad = drive_controls(&mode, (DrivePad){.a = true}, &t, false, 1.f / 30);
        assert(drive_step(&t, pad, 1.f / 30) == NORMAL);
        assert(!t.tipped && !world_clipped());
        assert(fabsf(below ? t.x - x : t.z - c.z) < 1.88f);
        if (!below && fabsf(t.x - c.x) < CUT_HALF - 3) assert(fabsf(t.y - c.y) < .25f);
        float progress = dir * (below ? t.z - c.z : t.x - x);
        if (progress > mark + .06f) {
            mark = progress;
            last = i;
        }
        assert(i - last < 60);
        if (progress >= target) {
            if (below) assert(t.y > c.y - .3f && !under_viaduct(t.x, t.y, t.z));
            return;
        }
    }
    assert(0 && "crossing time limit");
}

/* The driver must be able to leave the turning shelf too. Mirror this
 * line through the four possible combinations of ramp and bridge end.
 * Pure pursuit only changes steering once every four frames. */
static void rejoin(Crosscut c, int exit, int end) {
    static const float path[][2] = {
        {0, 21}, {0, 24}, {1.7f, 28}, {5, 30}, {9, 30.5f}, {13.5f, 29}, {16.3f, 26}, {17.8f, 21},
        {18, 14}, {18, 8}, {18, 5}, {19.6f, 2}, {23, 0}, {28, 0}, {34, 0}, {40, 0}
    };
    enum { POINTS = sizeof(path) / sizeof(*path) };
    world_warm(c.x, c.z);
    Truck t = {.low = true, .drag = true};
    park_on_layer(&t, c.x, c.z, exit > 0 ? 0 : 3.14159265f, true);
    Controls pad = {.throttle = .28f};
    int j = 0;
    for (int i = 0; i < 2400; i++) {
        float x = end * (t.x - c.x), z = exit * (t.z - c.z);
        while (j < POINTS && hypotf(x - path[j][0], z - path[j][1]) < 4) j++;
        if (j == POINTS) {
            assert(!under_viaduct(t.x, t.y, t.z) && world_sample(t.x, t.z).trail > .5f);
            return;
        }
        if (i % 4 == 0) {
            world_update(t.x, t.z);
            float dx = end * (path[j][0] - x), dz = exit * (path[j][1] - z);
            float steer = -7.5f * (dx * cosf(t.yaw) - dz * sinf(t.yaw)) / (dx * dx + dz * dz);
            pad.steer = fminf(1, fmaxf(-1, steer));
        }
        assert(drive_step(&t, pad, 1.f / 30) == NORMAL && !t.tipped && !world_clipped());
    }
    assert(0 && "unable to rejoin the road");
}

int main(void) {
    for (int world = BIOME_PINE; world <= BIOME_FROST; world++) {
        biome_set(world);
        survey();
        world_init(71, true);
        for (int i = 0; i < CROSSCUT_COUNT; i++) {
            Crosscut c = world_cut(0, i);
            for (int exit = -1; exit <= 1; exit += 2)
                for (int end = -1; end <= 1; end += 2) rejoin(c, exit, end);
            for (int level = 0; level <= 1; level++) {
                restart(c, level);
                for (int dir = -1; dir <= 1; dir += 2) drive(c, dir, level);
            }
        }
        world_free();
    }
    puts("270 grade surveys, 36 on-site resets, 36 full bridge traverses and 36 exits plus 72 returns passed");
    return 0;
}
