#include "landmarks.h"
#include "weather.h"
#include "naos.h"
#include "drive.h"
#include "surface.h"
#include "world.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

/* Probe identical seeds on both sides of the origin. Heights, material
 * boundaries and names must agree after cache eviction and world changes. */
static void survey(int climate) {
    static const uint32_t seeds[] = {71, 813059, 0, UINT32_MAX};
    const char *zones[12] = {0};
    int types[SURF_ICE + 1] = {0}, labels = 0, samples = 0, together = 0;
    biome_set(climate);
    for (int i = 0; i < 4; ++i) {
        terrain_seed(seeds[i]);
        assert(biome_world() == climate);
        for (int z = -2400; z <= 3600; z += 12) {
            TrailPoint trail = world_trail(z);
            assert(fabsf(world_height(trail.x, z) - trail.height) < .001f);
            for (int x = -930; x <= 630; x += 12) {
                WorldSample s = world_sample(x, z);
                assert(isfinite(s.height) && fabsf(s.height - world_height(x, z)) < .001f);
                assert(s.moisture >= 0 && s.moisture <= 1 && s.rock >= 0 && s.rock <= 1);
                float depth = world_water(x, z) - s.height;
                Surface dry = surface_at(s, depth, 0, 0), storm = surface_at(s, depth, 1, 1);
                assert(dry.kind == storm.kind && dry.grip > 0 && dry.drag >= 0);
                if (climate == BIOME_REDROCK)
                    assert(dry.kind == SURF_ROCK || dry.kind == SURF_SAND || dry.kind == SURF_WATER);
                if (climate == BIOME_FROST) {
                    assert(depth <= 0 && (dry.kind == SURF_ICE || dry.kind == SURF_SNOW));
                    if (dry.kind == SURF_ICE) assert(dry.grip < .35f && dry.drag < .1f);
                }
                if (climate != BIOME_PINE) assert(world_bog(x, z) == 0);
                if (climate != BIOME_FROST) assert(dry.kind != SURF_SNOW && dry.kind != SURF_ICE);
                types[dry.kind]++;
                samples++;
                const char *name = biome_name(x, z);
                together += !strcmp(name, biome_name(x + 1, z));
                int j = 0;
                while (j < labels && strcmp(zones[j], name))
                    j++;
                if (j == labels) {
                    assert(labels < 12);
                    zones[labels++] = name;
                }
            }
        }
    }
    assert(labels >= 5 && together > samples * .93f);
    if (climate == BIOME_PINE)
        assert(types[SURF_MUD] > samples / 50 && types[SURF_WATER] > samples / 100);
    if (climate == BIOME_REDROCK)
        assert(types[SURF_SAND] > samples / 4 && types[SURF_ROCK] > samples / 4 &&
               types[SURF_WATER] > 0 && types[SURF_WATER] < samples / 100);
    if (climate == BIOME_FROST) assert(types[SURF_ICE] > samples / 50);
    printf("World %d, %d samples, %d regions, %.1f%% neighbouring matches\n", climate + 1, samples,
           labels, 100. * together / samples);
}

static int blue;
static float plane;
static void inspect(const Vtx *v, int n) {
    assert(n % 3 == 0);
    for (int i = 0; i < n; ++i) {
        assert(isfinite(v[i].x + v[i].y + v[i].z + v[i].r + v[i].g + v[i].b));
        if (v[i].y == plane && v[i].b - v[i].r > .22f) blue++;
    }
}

static void drive_ice(uint32_t seed) {
    biome_set(BIOME_FROST);
    world_init(seed, true);
    float z = 1440, start = world_pass(z).x;
    plane = world_height(start + 67, z);
    assert(plane > 300 && !strcmp(biome_name(start + 67, z), "Ice lake"));
    world_warm(start + 67, z);
    assert(world_ready_count() == TILE_COUNT && !world_pending());
    blue = 0;
    world_draw(start + 67, z, 0, 1, 900, 0, inspect);
    assert(blue > 100 && !world_clipped());
    int i = (int)roundf((start + 67) / 1.5f);
    assert(world_grid_height(i, 960) == plane);
    world_warm(start, z);
    Truck t = {.low = true};
    park(&t, start, z, 1.5707963f);
    for (int frame = 0; frame < 780; ++frame) {
        world_update(t.x, t.z);
        drive_step(&t, (Controls){.throttle = 1}, 1 / 60.f);
        assert(!t.tipped && !t.floating && t.depth == 0);
    }
    assert(t.x > start + 48 && t.surface == SURF_ICE && t.friction[0] < .35f);
    assert(fabsf(t.y - plane) < .1f && !world_clipped());
    world_free();
}

static void excursions(uint32_t seed) {
    terrain_seed(seed);
    float river = world_river_x(160);
    Precinct p = world_precinct(0);
    float x = p.x + 80;
    for (int i = 0; i <= 2; i++) {
        biome_set(i);
        assert(world_sample(x, p.z).height == GATE_DECK);
        assert(world_ground_sample(x, p.z).height <= 0);
        for (float u = world_trail(160).x; u < river + 48; u++)
            assert(fabsf(world_height(u, 160) - world_height(u + 1, 160)) < .65f);
        if (i == BIOME_PINE) {
            assert(!strcmp(biome_name(world_trail(216).x + 28, 216), "Wildflowers"));
            assert(world_height(river, 160) < 0);
        } else if (i == BIOME_REDROCK) {
            assert(world_height(x, p.z - 16) < -2);
            assert(!strcmp(biome_name(x, p.z - 16), "Oasis"));
            for (int u = -12; u <= 12; ++u) {
                WorldSample flat = world_sample(river + u, 160);
                assert(flat.height == 0 && surface_ground(flat) == SURF_SAND);
            }
        } else {
            assert(surface_ground(world_ground_sample(x, p.z)) == SURF_ICE);
            assert(surface_ground(world_sample(river, 160)) == SURF_ICE);
        }
    }
}

/* Reusing the same seed provides a control for the shared road network.
 * Physical landforms must still differ substantially between every pair. */
static void relief(void) {
    terrain_seed(71);
    int changed[3] = {0}, n = 0;
    for (int z = -900; z < 2700; z += 30)
        for (int x = -930; x < 730; x += 30) {
            float h[3];
            for (int i = 0; i < 3; i++) {
                biome_set(i);
                h[i] = world_height(x, z);
            }
            for (int i = 0; i < 3; i++)
                changed[i] += fabsf(h[i] - h[(i + 1) % 3]) > 3;
            n++;
        }
    for (int i = 0; i < 3; i++)
        assert(changed[i] > n / 3);
}

/* Visit the same sites in each world, including the sparse far meshes.
 * Rendering and collision must leave the approach centre lines open. */
static void regional_sites(void) {
    static Vtx scene[SITE_CAP + 1], previous[SITE_COUNT][SITE_CAP], other[7500];
    static int counts[SITE_COUNT];
    int peak = 0;
    for (int w = 0; w < 3; w++) {
        biome_set(w);
        world_init(71, true);
        for (int k = 0; k < SITE_COUNT; k++) {
            Site p = site_at(k, 0);
            world_warm(p.x, p.z);
            scene[SITE_CAP].x = 1234;
            int n = sites_model(scene, p.x, p.z, .35f);
            assert(n > 0 && n < SITE_CAP && n % 3 == 0 && scene[SITE_CAP].x == 1234);
            if (n > peak) peak = n;
            for (int j = 0; j < n; j++)
                assert(isfinite(scene[j].x + scene[j].y + scene[j].z));
            if (w) assert(n != counts[k] || memcmp(scene, previous[k], n * sizeof *scene));
            counts[k] = n;
            memcpy(previous[k], scene, n * sizeof *scene);
            if (k == SITE_CAVE)
                for (int i = -12; i < 13; i++)
                    assert(!site_blocked(world_trail(p.z + i).x, p.z + i));
            if (k == SITE_BRIDGE)
                for (int i = -29; i < 30; i++)
                    assert(!site_blocked(p.x + i, p.z));
        }
        static const int lod_cap[] = {7500, 2400, 798};
        for (int key = 0; key < 32; key++) {
            for (int level = 0; level < 3; level++) {
                int n = naos_model(scene, 0, SITE_CAP, 0, 0, 0, key, level);
                assert(n > 0 && n <= lod_cap[level]);
                assert(n == naos_model(other, 0, 7500, 0, 0, 0, key, level));
                assert(!memcmp(scene, other, n * sizeof *scene));
            }
            for (int j = -22; j <= 22; j++)
                assert(!naos_blocked(0, j, key));
            if (w != BIOME_REDROCK)
                for (int i = -1; i <= 1; i += 2)
                    assert(naos_blocked(i * 10, 0, key));
        }
        int snowy = 0;
        for (int i = 0; i < 900; ++i) {
            Weather weather = weather_at(i / 900.f, 480, 71);
            if (w == BIOME_FROST)
                assert(weather.rain == 0);
            else
                assert(weather.snowfall == 0);
            snowy += weather.snowfall > .03f;
        }
        if (w == BIOME_FROST) assert(snowy > 90);
        world_free();
    }
    printf("Regional landmarks, seasonal weather, yard clearance and LOD budgets passed, peak %d site "
           "vertices\n",
           peak);
}
int main(void) {
    regional_sites();
    relief();
    for (int i = 0; i <= 2; i++)
        survey(i);
    for (uint32_t i = 0; i < 32; i++) {
        uint32_t seed = 71 + i * 784031u;
        excursions(seed);
        if (i < 8) drive_ice(seed);
    }
    puts("Biome boundaries, ford, wet oasis, bridge layers and high ice drive passed.");
    return 0;
}
