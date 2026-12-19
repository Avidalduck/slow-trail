#include "surface.h"
#include "world.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

enum { KINDS = SURF_WATER + 1 };

static Surface dry(float x, float z) {
    WorldSample s = world_sample(x, z);
    return surface_at(s, -s.height, 0, 0);
}

static void weather(void) {
    const WorldSample examples[KINDS] = {
        [SURF_TRAIL] = {32, 1, 0, .81f},   [SURF_ROCK] = {50, 0, 1, .8f},
        [SURF_MUD] = {9, 0, .1f, .91f},    [SURF_SAND] = {1, 0, .1f, .91f},
        [SURF_SNOW] = {420, 0, .8f, .25f}, [SURF_WATER] = {-.3f, 0, 0, 1},
    };
    Surface base[KINDS];
    for (unsigned i = 0; i < KINDS; ++i) {
        WorldSample s = examples[i];
        base[i] = surface_at(s, -s.height, 0, 0);
        assert(base[i].kind == i);
        for (int rain = 0; rain <= 4; ++rain) {
            Surface prev = base[i];
            for (int snow = 0; snow <= 4; ++snow) {
                Surface a = surface_at(s, -s.height, rain * .25f, snow * .25f);
                assert(a.grip > 0 && a.grip <= prev.grip && a.grip <= 1);
                assert(a.drag >= prev.drag && a.drag < 2);
                if (i == SURF_WATER)
                    assert(a.kind == SURF_WATER);
                else if (snow >= 2)
                    assert(a.kind == SURF_SNOW);
                prev = a;
            }
        }
    }
    assert(base[SURF_TRAIL].grip == 1 && base[SURF_TRAIL].drag == 0);
    assert(base[SURF_ROCK].grip > base[SURF_SNOW].grip);
    assert(base[SURF_SAND].drag > base[SURF_ROCK].drag);
    assert(base[SURF_MUD].drag > base[SURF_SAND].drag);
    assert(surface_at(examples[SURF_ROCK], 0, 1, 0).grip < base[SURF_ROCK].grip);
    assert(surface_at(examples[SURF_MUD], 0, 1, 0).drag > base[SURF_MUD].drag);
}

/* Traverse one-metre samples in strips across the first mountain, valley
 * and river. Single-vertex speckle would fail the neighbour check. */
static void coverage(void) {
    int count[KINDS] = {0}, same[KINDS] = {0}, n = 0;
    for (int z = 0; z <= 3000; z += 4) {
        int previous = -1;
        for (int x = -900; x <= 600; ++x) {
            int k = dry(x, z).kind;
            assert(k >= 0 && k < KINDS);
            count[k]++;
            same[k] += k == previous;
            previous = k;
            ++n;
        }
    }
    printf("Seed 71, %d samples (trail, rock, mud, sand, snow, water)", n);
    for (int k = 0; k < KINDS; ++k) {
        assert(count[k] > n / 100);
        assert(same[k] > .85f * count[k]);
        printf(" %.1f%%", 100. * count[k] / n);
    }
    puts("");
}

static void routes(void) {
    int pass = 0, spur[KINDS] = {0};
    for (int z = 0; z <= 3000; ++z) {
        assert(dry(world_trail(z).x, z).kind == SURF_TRAIL);
        pass += dry(world_pass(z).x, z).kind == SURF_SNOW;
        spur[dry(world_spur(z).x, z).kind]++;
    }
    assert(pass > 600 && spur[SURF_SNOW] > pass);
    assert(spur[SURF_MUD] > 20 && spur[SURF_SAND] > 20 && spur[SURF_ROCK] > 50);
    /* The first crossing has a muddy approach and sand on both banks. */
    float z = world_ford_z(0), river = world_river_x(z);
    int mud = 0, left = 0, right = 0;
    for (float x = world_trail(z).x; x <= river + 55; x += 1) {
        SurfaceKind k = dry(x, z).kind;
        mud += k == SURF_MUD;
        left += k == SURF_SAND && x < river && x > river - 36;
        right += k == SURF_SAND && x > river && x < river + 36;
    }
    assert(dry(river, z).kind == SURF_WATER);
    assert(mud >= 4 && left >= 8 && right >= 8);
    printf("Snow on %d pass and %d ridge samples, sand on both banks at z=%.0f\n", pass, spur[SURF_SNOW],
           z);
}

/* Use the isolated valley boulder from test_rocks. The same apex should
 * sit higher against the larger rolling arc at a 16 cm forward offset. */
static void tyre_sizes(void) {
    const float x = 57.072144f, z = 31.997681f;
    world_init(71, true);
    world_warm(x, z);
    float ground = world_height(x, z), peak = world_rock_lift(x, z);
    float sag = .47f - sqrtf(.47f * .47f - .16f * .16f);
    float fit = world_tyre_lift_sized(x + .16f, z, ground, 1, 0, .47f);
    assert(fabsf(fit - peak + sag) < .001f);
    assert(fit > world_tyre_lift(x + .16f, z, ground, 1, 0));
    for (int i = -200; i <= 200; ++i) {
        float a = x + i * .006f, b = z + i * .008f, h = world_height(a, b);
        float stock = world_tyre_lift(a, b, h, .6f, .8f);
        float large = world_tyre_lift_sized(a, b, h, .6f, .8f, .47f);
        assert(stock == world_tyre_lift_sized(a, b, h, .6f, .8f, .42f));
        assert(large >= stock);
        assert(fabsf(large - world_tyre_lift_sized(a, b, h, -.6f, -.8f, .47f)) < .001f);
    }
    world_free();
}

int main(void) {
    terrain_seed(71);
    weather();
    coverage();
    routes();
    tyre_sizes();
    return 0;
}
