#include "controls.h"
#include "surface.h"
#include "weather.h"
#include "world.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

/* Measure the route with the public tyre and terrain entry points, on
 * both sides of the world origin. The lip should be a real drop. */
static void inspect(int region) {
    float begin = RIM_START + region * RIM_REPEAT;
    assert(world_rim_x(begin) == world_trail(begin).x);
    assert(world_rim_x(begin + RIM_SPAN) == world_trail(begin + RIM_SPAN).x);
    float peak = 0, narrow = 0;
    for (int j = 0; j <= (int)RIM_SPAN; ++j) {
        float z = begin + j, x = world_rim_x(z);
        float y = world_height(x, z);
        assert(isfinite(y) && y > 0 && fabsf(world_ground_sample(x, z).height - y) < .001f);
        assert(fabsf(y - world_height(world_rim_x(z + 1), z + 1)) < 1.2f);
        peak = fmaxf(peak, y - world_trail(z).height);
        if (j >= 360 && j <= 420) {
            assert(!strcmp(biome_name(x, z), world_rim_name()));
            assert(y > world_trail(z).height + 50);
            assert(fabsf(y - world_height(x + .8f, z)) < .5f);
            assert(fabsf(y - world_height(x - .8f, z)) < .5f);
            if (y - world_height(x + 12, z) > 14 && y - world_height(x - 12, z) > 8)
                narrow++;
        }
    }
    assert(peak > 55 && narrow > 15);
}

/* Hold A in low. Pick the steering angle five times per second using
 * a point four metres ahead. Only the start position is prescribed. */
static void drive(int direction) {
    float z = RIM_START + (direction > 0 ? 0 : RIM_SPAN), x = world_rim_x(z);
    float finish = z + direction * RIM_SPAN;
    world_warm(x, z);
    Truck t = {.low = true, .drag = true};
    park(&t, x, z, atan2f(world_rim_x(z + direction) - x, direction));
    DriveModes mode = {0};
    DrivePad pad = {.a = true};
    for (int frame = 0; (finish - t.z) * direction > 0; ++frame) {
        assert(frame < 30 * 440);
        world_update(t.x, t.z);
        if (!(frame % 6)) {
            float dz = direction * 4, dx = world_rim_x(t.z + dz) - t.x;
            float lateral = cosf(t.yaw) * dx - sinf(t.yaw) * dz;
            float turn = fminf(1, fabsf(7.5f * lateral / (dx * dx + dz * dz)));
            pad.circle_x = (int)copysignf(18 + roundf(138 * turn), -lateral);
        }
        float dt = 1.f / 30;
        drive_step(&t, drive_controls(&mode, pad, &t, false, dt), dt);
        assert(!t.tipped && !t.floating && !world_clipped());
        assert(fabsf(t.x - world_rim_x(t.z)) < 2.3f);
    }
}

/* A moving truck could pass the first lip but stall after a photo stop.
 * Retest steep seeds at rest on the actual front/rear axle grade. */
static void restart(unsigned seed, float z) {
    world_init(seed, true);
    float x = world_rim_x(z);
    world_warm(x, z);
    float angle = atanf(2 * (world_rim_x(z + .25f) - world_rim_x(z - .25f)));
    for (int wet = 0; wet <= 1; ++wet) {
        for (int crawl = 0; crawl <= 1; ++crawl) {
            Truck t = {.low = true, .drag = true, .wetness = wet, .snow = wet};
            park(&t, x, z, angle);
            DriveModes mode = {.crawl = crawl};
            DrivePad pad = {.a = true};
            for (int f = 0; f < 180 && t.z < z + 5; ++f) {
                float dt = 1.f / 30;
                drive_step(&t, drive_controls(&mode, pad, &t, false, dt), dt);
                assert(!t.tipped && !t.floating);
            }
            assert(t.z >= z + 5);
        }
    }
    world_free();
}

int main(void) {
    for (int biome = BIOME_PINE; biome <= BIOME_FROST; ++biome) {
        biome_set(biome);
        for (unsigned seed = 0; seed < 8; ++seed) {
            terrain_seed(71 + seed * 784031u);
            for (int band = -2; band <= 2; ++band) inspect(band);
        }
        world_init(71, true);
        drive(1);
        drive(-1);
        world_free();
        restart(5488288u, 602.5f);
        restart(170134798u, 603.25f);
        restart(434353245u, 603.75f);
        restart(397503788u, 602.75f);
    }
    puts("120 rim surveys, six full climbs and 48 standing starts passed.");
}
