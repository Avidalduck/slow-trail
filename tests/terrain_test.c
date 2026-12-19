/* Standalone host checks.
 * cc -O2 -std=c11 -Isource tests/terrain_test.c source/terrain.c -lm -o terrain_test
 */
#include "terrain.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static uint32_t seed;
static float location;

#define CHECK(test)                                                                                     \
    do {                                                                                                \
        if (!(test)) {                                                                                  \
            fprintf(stderr, "terrain_test line %d, seed %lu, z %.3f failed %s\n", __LINE__,             \
                    (unsigned long)seed, location, #test);                                              \
            exit(EXIT_FAILURE);                                                                         \
        }                                                                                               \
    } while (0)

static void select_world(uint32_t value) {
    seed = value;
    terrain_seed(value);
}

static void check_surface(void) {
    /* Reusing a z row after changing worlds must never return stale data. */
    select_world(71);
    float x = world_trail(-83).x;
    WorldSample a = world_sample(-430, -83);
    select_world(0);
    CHECK(world_trail(-83).x != x);
    CHECK(world_sample(-430, -83).height != a.height);
    select_world(71);
    WorldSample b = world_sample(-430, -83);
    CHECK(a.height == b.height && a.trail == b.trail);
    CHECK(a.rock == b.rock && a.moisture == b.moisture);

    float peak = 0;
    for (int j = -160; j <= 160; ++j) {
        float z = location = j * 6.0f;
        for (int i = -160; i <= 160; ++i) {
            WorldSample p = world_sample(i * 6.0f, z);
            CHECK(isfinite(p.height));
            CHECK(fabsf(p.height - world_height(i * 6.0f, z)) < .001f);
            CHECK(p.rock >= 0 && p.rock <= 1);
            CHECK(p.trail >= 0 && p.trail <= 1);
            CHECK(p.moisture >= 0 && p.moisture <= 1);
            peak = fmaxf(peak, p.height);
        }
    }
    CHECK(peak > 430);
    CHECK(world_trail(800).height - world_trail(160).height > 110);
    printf("Seed 71 high point on a 6 m grid within +/-960 m = %.1f m\n", peak);

    /* Exercise both sides of the origin, bends and pass boundaries. */
    select_world(UINT32_MAX);
    for (int i = -64; i <= 64; ++i) {
        for (int k = 0; k < 2; ++k) {
            float z = location = k ? 96.0f * i : 160.0f + 640.0f * i;
            const float eps = .015625f;
            CHECK(fabsf(world_trail(z - eps).x - world_trail(z + eps).x) < .10f);
            CHECK(fabsf(world_river_x(z - eps) - world_river_x(z + eps)) < .20f);
            for (int j = -10; j <= 10; ++j) {
                float x0 = j * 57.0f;
                CHECK(fabsf(world_height(x0, z - eps) - world_height(x0, z + eps)) < .5f);
            }
        }
    }
}

/* Sample the same diagonal as the renderer's nearest triangle grid. */
static float mesh_height(float x, float z) {
    const float step = 1.5f;
    float x0 = floorf(x / step) * step, z0 = floorf(z / step) * step;
    float u = (x - x0) / step, v = (z - z0) / step;
    float a = world_height(x0, z0), c = world_height(x0 + step, z0 + step);
    if (u > v) return a * (1 - u) + world_height(x0 + step, z0) * (u - v) + c * v;
    return a * (1 - v) + world_height(x0, z0 + step) * (v - u) + c * u;
}

/* Advance 20 m along the plan-view centreline. Check the terrain between
 * a 2 m eye and that point. This excludes camera framing, trees and props. */
static void check_preview(TrailPoint p, float z) {
    float distance = 0, end_z = z;
    TrailPoint previous = p;
    while (distance < 20) {
        TrailPoint next = world_trail(end_z + 1);
        float step = hypotf(next.x - previous.x, 1);
        end_z += fminf(1, (20 - distance) / step);
        distance += step;
        previous = next;
    }
    TrailPoint target = world_trail(end_z);
    for (int i = 1; i < 20; ++i) {
        float t = i * .05f;
        float eye = p.height + 2;
        float h = world_height(p.x + t * (target.x - p.x), z + t * (end_z - z));
        CHECK(h < eye + t * (target.height - eye) + .05f);
    }
}

static void check_route(void) {
    float grade = 0, cross = 0, radius = 10000, mesh_error = 0;
    for (int k = 0; k < 16; ++k) {
        select_world(71u + k * 898753u);
        TrailPoint start = world_trail(0);
        CHECK(start.x == 0 && start.dx_dz == 0);
        for (int i = -10000; i < 10000; ++i) {
            float z = location = i * .5f;
            TrailPoint p = world_trail(z);
            TrailPoint before = world_trail(z - .25f), after = world_trail(z + .25f);
            float nz = 1 / hypotf(1, p.dx_dz), nx = nz * p.dx_dz;
            float g = fabsf(after.height - before.height) * 2 * nz;
            float curvature = fabsf(after.dx_dz - before.dx_dz) * 2 * nz * nz * nz;
            CHECK(g < .42f && curvature < 1.0f / 12.0f);
            grade = fmaxf(grade, g);
            if (curvature > 0) radius = fminf(radius, 1 / curvature);
            CHECK(p.height > 10 && p.height < 151);
            CHECK(fabsf(world_height(p.x, z) - p.height) < .001f);
            WorldSample left = world_sample(p.x - 1.75f * nz, z + 1.75f * nx);
            WorldSample right = world_sample(p.x + 1.75f * nz, z - 1.75f * nx);
            CHECK(left.trail > .98f && right.trail > .98f);
            float camber = fabsf(left.height - right.height) / 3.5f;
            CHECK(camber < .05f);
            cross = fmaxf(cross, camber);
            if (i % 10 == 0) {
                check_preview(p, z);
                float error = fabsf(mesh_height(p.x, z) - p.height);
                CHECK(error < .10f);
                mesh_error = fmaxf(mesh_error, error);
            }
        }
    }
    printf("160 km in Z, max grade %.3f, max camber %.3f, min radius %.2f m, "
           "max track mesh error %.3f m\n",
           grade, cross, radius, mesh_error);
}

static void check_crossings(void) {
    float grade = 0, depth = 0;
    for (int k = 0; k < 32; ++k) {
        select_world(71u + k * 413159u);
        for (int i = -64; i <= 64; ++i) {
            float ford = world_ford_z(160 + i * 1280.0f);
            location = ford;
            CHECK(world_ford_z(ford) == ford);
            CHECK(world_ford_z(ford - 500) == ford);
            CHECK(world_ford_z(ford + 500) == ford);
            CHECK(world_height(world_river_x(ford + 60), ford + 60) < -2);
            for (int lane = -8; lane <= 8; lane += 4) {
                float z = location = ford + lane;
                float start = world_trail(z).x, river = world_river_x(z);
                CHECK(world_height(river, z) < -.1f && river > start + 40);
                float h = world_height(start, z);
                for (float x = start + 1; x <= river + 60; x += 1) {
                    float next = world_height(x, z);
                    float slope = fabsf(next - h);
                    float water = world_water(x, z) - next;
                    CHECK(slope < .65f && water < .35f);
                    grade = fmaxf(grade, slope);
                    depth = fmaxf(depth, water);
                    h = next;
                }
            }
        }
    }
    printf("4128 fords, max approach grade %.3f, max crossing depth %.3f m\n", grade, depth);
}

/* Measure gradients over a 2 m footprint, roughly the length between
 * axles. Keep a few steep faces for drops while limiting vertical walls. */
static float slope(float x, float z) {
    float dx = world_height(x + 1, z) - world_height(x - 1, z);
    float dz = world_height(x, z + 1) - world_height(x, z - 1);
    return .5f * hypotf(dx, dz);
}

static void check_mountains(void) {
    select_world(71);
    int alpine = 0, steep = 0, walls = 0, summits = 0;
    float worst = 0;
    for (int j = -1000; j <= 3000; j += 3) {
        float z = location = j;
        for (int x = -1000; x <= 1000; x += 3) {
            float height = world_height(x, z);
            if (height < 250) continue;
            if (height > 460) ++summits;
            float grade = slope(x, z);
            ++alpine;
            if (grade > 1) ++steep;
            if (grade > 2) ++walls;
            worst = fmaxf(worst, grade);
        }
    }
    /* Increasing the isolated tallest point should not pass the volume
     * check. Count area on the shoulders and above the old ridge. */
    CHECK(alpine > 260000 && summits > 30000);
    CHECK(steep > alpine / 4);
    CHECK(worst < 3 && walls * 100 < alpine);
    printf("Above 250 m, %d of %d samples over 2:1 grade, max %.2f. %d samples above 460 m\n", walls,
           alpine, worst, summits);
}

static void check_spur(void) {
    float worst = 0, highest = 0;
    for (int k = 0; k < 8; ++k) {
        select_world(71u + k * 898753u);
        float peak = 0;
        int climbs = 0, faces = 0, cuts = 0, difficult = 0, saddles = 0;
        for (int i = 0; i <= 3000; ++i) {
            float z = location = i - (k % 2 ? 3600 : 0);
            TrailPoint p = world_spur(z), main = world_pass(z);
            WorldSample a = world_sample(p.x, z);
            CHECK(a.trail > 0 && fabsf(a.height - world_height(p.x, z)) < .001f);
            if (i < 460 || i > 2550) CHECK(p.x == main.x);
            float n = 1 / hypotf(1, p.dx_dz), t = n * p.dx_dz;
            float grade = .5f * fabsf(world_height(p.x + t, z + n) - world_height(p.x - t, z - n));
            CHECK(grade < .60f);
            worst = fmaxf(worst, grade);
            if (main.x - p.x < 45) continue;
            /* Out on the spur a low-range line must exist. A direct
             * shortcut across the hillside should remain a challenge. */
            CHECK(nearest_trail(p.x + 1, z).x == p.x);
            CHECK(a.trail > .30f && a.trail < .5f);
            CHECK(fabsf(a.height - p.height) < .21f);
            CHECK(fabsf(world_height(p.x + n, z - t) - world_height(p.x - n, z + t)) < .20f);
            peak = fmaxf(peak, a.height);
            if (grade > .40f) ++climbs;
            /* Compare straight uphill cuts at different latitudes. The
             * faces must interrupt a direct climb while lower saddles
             * and the continuous traverse stay available. */
            if (i % 8 == 0 && main.x - p.x > 80) {
                float steepest = 0;
                for (float x = p.x; x < main.x; x += 3)
                    steepest = fmaxf(steepest, slope(x, z));
                ++cuts;
                if (steepest > 1.17f) ++difficult;
                if (steepest < 1.f) ++saddles;
            }
            if (slope(p.x - 22 * n, z + 22 * t) > .65f || slope(p.x + 22 * n, z - 22 * t) > .65f)
                ++faces;
        }
        CHECK(peak > 450 && climbs > 150 && faces > 30);
        CHECK(cuts > 100 && difficult > 2 * cuts / 3 && saddles > 5);
        highest = fmaxf(highest, peak);
    }
    printf("8 ridge traverses, max grade %.3f, high point %.1f m\n", worst, highest);
}

int main(void) {
    check_surface();
    check_mountains();
    check_spur();
    check_route();
    check_crossings();
    return EXIT_SUCCESS;
}
