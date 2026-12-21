#include "drive.h"
#include "model.h"
#include "save.h"
#include "world.h"
#include "rally.h"
#include "../source/world.c"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned vertices, draws, peak;
static Vtx model[MODEL_CAP + 1];
static void inspect(const Vtx *data, int n) {
    assert(data && n > 0 && n % 3 == 0);
    for (int k = 0; k < n; k += 7) {
        Vtx a = data[k];
        assert(isfinite(a.x + a.y + a.z + a.r + a.g + a.b + a.a));
        assert(fabsf(a.x) < 6000 && fabsf(a.z) < 6000);
        assert(a.g >= 0 && a.r >= 0 && a.b >= 0);
        /* The position/colour shader draws a fully opaque world. */
        assert(a.a == 1);
    }
    vertices += n;
    draws++;
}
static void check_mesh(float x, float z, float angle) {
    vertices = draws = 0;
    world_draw(x, z, sinf(angle), cosf(angle), 1800, 23, inspect);
    assert(draws > 0 && draws <= TILE_COUNT + 1);
    assert(vertices == (unsigned)world_tris() * 3);
    assert(world_clipped() == 0);
    if (vertices > peak) peak = vertices;
}
static void streaming(void) {
    const float path[] = {0,   -.01f, 0,     30,   30.01f,  -32,      70.2f, -90,
                          977, 1030,  -1350, 2000, 1000000, -1000000, 0};
    for (int profile = 0; profile < 2; profile++) {
        world_init(71, profile);
        int tiles = (profile ? 7 : 6) * 36;
        for (unsigned i = 0; i < sizeof(path) / sizeof(float); i++) {
            float x = path[i], z = path[i] * .73f;
            world_update(x, z);
            int left = world_pending(), attempts = 0;
            assert(left >= 0 && world_ready_count() + left == tiles);
            while (left) {
                world_update(x, z);
                assert(world_pending() < left);
                assert(left - world_pending() <= (profile ? 3 : 2));
                left = world_pending();
                assert(++attempts <= tiles);
            }
            assert(world_ready_count() == tiles);
            assert(fabsf(world_origin_x() - x) < 1024 && fabsf(world_origin_z() - z) < 1024);
            for (int k = 0; k < 8; k++)
                check_mesh(x, z, k * .78539816f);
        }
        world_free();
        world_free();
        assert(world_ready_count() == 0);
    }
    printf("Streamed both detail profiles, 240 camera sweeps, peak %u vertices\n", peak);
}
static void cabins(void) {
    float x, z, a, b;
    world_init(71, true);
    world_warm(0, 0);
    world_home(&x, &z);
    assert(world_cabin_count() == 1 && world_obstacle(x, z));
    assert(world_touch_cabin(x, z, 1, &a, &b) && a == x && b == z);
    world_remember_cabin(x, z);
    assert(world_cabin_count() == 1);
    for (int i = 1; i <= 100; i++)
        world_remember_cabin(i * 300, i * 300);
    assert(world_cabin_count() == MAX_CABINS);
    world_cabin_at(0, &a, &b);
    assert(x == a && z == b);
    world_cabin_at(MAX_CABINS - 1, &a, &b);
    assert(a == 30000 && b == 30000);
    world_cabin_at(-1, &a, &b);
    assert(!a && !b);
    world_set_cabins(&x, &z, -1);
    assert(!world_cabin_count());
    int kind = 0;
    assert(!world_spot_animal(0, 0, 0, 0, 0, 0, 0, &kind));
    assert(!strcmp(world_animal_name(0), "deer"));
    assert(!strcmp(world_animal_name(1), "rabbit"));
    assert(!strcmp(world_animal_name(2), "bird"));
    assert(!strcmp(world_animal_name(3), "fox"));
    assert(!strcmp(world_animal_name(4), "goat"));
    assert(!strcmp(world_animal_name(5), "elk"));
    assert(!strcmp(world_animal_name(6), "owl"));
    assert(!strcmp(world_animal_name(7), "bear"));
    assert(!strcmp(world_animal_name(8), "marmot"));
    assert(!strcmp(world_animal_name(LYNX), "lynx"));
    assert(!strcmp(world_animal_name(BALD_EAGLE), "eagle"));
    assert(!strcmp(world_animal_name(BIGFOOT), "Bigfoot"));
    assert(BIGFOOT == 11 && BIGHORN_RAM == 12);
    assert(!strcmp(world_animal_name(BIGHORN_RAM), "ram"));
    assert(!strcmp(world_animal_name(MOOSE), "moose"));
    assert(!strcmp(world_animal_name(RACCOON), "raccoon"));
    assert(!strcmp(world_animal_name(GREAT_BLUE_HERON), "heron"));
    assert(world_animal_count() == 128);
    world_free();
}
static void wildlife(void) {
    /* The location roll is independent of the local species lottery. */
    unsigned count[ANIMAL_KINDS] = {0}, total = 0;
    for (unsigned n = 0; n < 1000000; n++) {
        if (!occupied_tile(n, 0, 0)) continue;
        int k = resident(MEADOW, (n / 100) % 10000, n / 100);
        assert(k >= 0 && k < ANIMAL_KINDS && (species[k].habitats & MEADOW));
        count[k]++;
        total++;
    }
    assert(total == 220000 && count[BIGFOOT] * 10000 == total);
    int fliers = 0, peak_mesh = 0;
    static Vtx hidden[MODEL_CAP + 1];
    for (int k = 0; k < ANIMAL_KINDS; k++) {
        if ((species[k].habitats & MEADOW) && k != BIGFOOT) assert(count[k] > count[BIGFOOT]);
        assert(*world_animal_note(k) && *world_animal_fact(k) && *world_animal_rarity(k));
        assert(world_animal_secret(k) == (k == BIGFOOT));
        if (world_animal_flying(k)) fliers++;
        assert(startle_range(k, 0) == startle_range(k, .5f));
        assert(startle_range(k, 0) < startle_range(k, 8));
        assert(startle_range(k, 18) == startle_range(k, -18));
        assert(startle_range(k, 18) < PHOTO_RANGE);
        for (int j = 0; j < ANIMAL_KINDS; j++) {

            if (wariness(k) >= wariness(j)) continue;
            if (count[k] && count[j]) assert(count[k] > count[j]);
            assert(startle_range(k, 0) < startle_range(j, 0));
            assert(startle_range(k, 18) < startle_range(j, 18));
        }
        for (int pose = 0; pose < 16; pose++) {
            float t = .17f * pose, face = .39f * pose;
            model[MODEL_CAP].x = hidden[MODEL_CAP].x = 123456;
            int detailed = animal_mesh(model, k, .4f, t, 0, 0, 0, face, true, false, false);
            int distant = animal_mesh(hidden, k, .4f, t, 0, 0, 0, face, false, false, false);
            assert(distant > 0 && distant < detailed && detailed < ANIMAL_CAP);
            if (detailed > peak_mesh) peak_mesh = detailed;
            int n = world_gallery(model, MODEL_CAP, k, t, 0, 0, 0, face);
            hidden[0].x = 123456;
            int m = world_mystery(hidden, MODEL_CAP, k, t, 0, 0, 0, face);
            assert(n > detailed && n < MODEL_CAP);
            if (world_animal_secret(k)) {
                /* Hidden legendary entries must not write even an unsubmitted silhouette. */
                assert(!m && hidden[0].x == 123456);
                assert(!animal_mesh(hidden, k, .4f, t, 0, 0, 0, face, true, true, true));
                inspect(model, n);
                continue;
            }
            assert(n == m);
            assert(model[MODEL_CAP].x == 123456 && hidden[MODEL_CAP].x == 123456);
            inspect(model, n);
            int shades = 0;
            for (int v = 0; v < detailed; v++) {
                assert(model[v].x == hidden[v].x && model[v].y == hidden[v].y &&
                       model[v].z == hidden[v].z);
                assert(hidden[v].r == hidden[0].r && hidden[v].g == hidden[0].g &&
                       hidden[v].b == hidden[0].b);
                if (v && model[v].r != model[v - 1].r) shades++;
            }
            assert(shades > 20);
        }
    }
    assert(fliers == 40);
    assert(world_gallery(model, 100, 0, 0, 0, 0, 0, 0) == 0);
    assert(world_gallery(model, MODEL_CAP, -1, 0, 0, 0, 0, 0) ==
           world_gallery(hidden, MODEL_CAP, VALLEY_DEER, 0, 0, 0, 0, 0));

    /* Seed 110 has a clear flat sight line to a legendary encounter.
     * A quiet approach keeps it in frame. Noise sends it outside 30 m
     * and a streaming round-trip must not respawn it at the original spot. */
    world_init(110, true);
    float x = -2.2321f, z = -1284.847f, y = world_height(x, z) + 1.8f;
    world_warm(x, z);
    int kind = -1;
    float initial = world_photo_range(x, y, z, 0, 0, 1, 0, &kind);
    assert(kind == BIGFOOT && initial > 18 && initial < 22);
    for (int i = 0; i < 90; i++)
        world_wildlife_step(1.f / 30, .5f);
    assert(world_photo_range(x, y, z, 0, 0, 1, 0, &kind) == initial && kind == BIGFOOT);
    for (int i = 0; i < 6; i++)
        world_wildlife_step(1.f / 30, 18);
    assert(world_photo_range(x, y, z, 0, 0, 1, 0, &kind) == initial && kind == BIGFOOT);
    for (int i = 0; i < 24; i++)
        world_wildlife_step(1.f / 30, 18);
    assert(world_photo_range(x, y, z, 0, 0, 1, 0, &kind) > initial + 2 && kind == BIGFOOT);
    for (int i = 0; i < 90; i++)
        world_wildlife_step(1.f / 30, 18);
    assert(!world_spot_animal(x, y, z, 0, 0, 1, 0, &kind) || kind != BIGFOOT);
    world_warm(x, z - 200);
    world_warm(x, z);
    assert(!world_spot_animal(x, y, z, 0, 0, 1, 0, &kind) || kind != BIGFOOT);
    world_free();
    printf(
        "128 wildlife meshes, 127 silhouettes, 1 secret, peak %d vertices, rarity and escape passed\n",
        peak_mesh);
}
/* Freeze the original photography fixtures independently of the distribution.
 * Coordinates and phases are the relevant seed 71 encounter positions from
 * version 8.0. Real spawn, framing and guide coverage run in test_ranges. */
static void camera_subjects(float z) {
    herd_count = 0;
    if (z == 0 || z == 30) {
        remember_animal(28.6871338f, -17.3382568f, VALLEY_DEER, 3.825f);
        remember_animal(33.1182861f, -4.63439941f, VALLEY_DEER, 2.075f);
        remember_animal(9.81628418f, .08972168f, VALLEY_DEER, 3);
        remember_animal(20.0848389f, 12.7716064f, BULL_ELK, 2.7f);
        if (z == 30) remember_animal(22.3883057f, 71.4678955f, MEADOW_RABBIT, 5.625f);
    } else if (z == 234) {
        remember_animal(-54.5635986f, 244.341431f, MEADOW_RABBIT, 5.1f);
        remember_animal(-42.991333f, 253.386841f, MEADOW_RABBIT, .9f);
    } else if (z == 408) {
        remember_animal(-29.6466064f, 419.060669f, MARMOT, 2.4f);
        remember_animal(-41.2371826f, 427.131958f, VALLEY_DEER, .075f);
        remember_animal(-21.9781494f, 434.591675f, RED_FOX, 3.55f);
    } else if (z == 173) {
        remember_animal(25.4205322f, 174.6698f, BALD_EAGLE, .725f);
    }
}
/* Match the actual 3DS view direction and draw order. Tests force the
 * same world pose at each lens setting to isolate the field of view. */
static PhotoFrame viewfinder(float z, float yaw, float pitch, float zoom, bool peer) {
    float x = world_trail(z).x, y = world_height(x, z) + 1.82f;
    float fx = sinf(yaw), fz = cosf(yaw), cp = cosf(pitch);
    world_warm(x, z);
    camera_subjects(z);
    world_draw(x, z, fx, fz, 1800, 1, inspect);
    if (peer) {
        Truck truck = {0};
        park(&truck, x + 3, z - .55f, 0);
        truck.y = y - .92f;
        int n = truck_model(model, &truck, true, false);
        world_photo_peer(model, n);
    }
    PhotoFrame frame = world_photo_frame(x, y, z, fx * cp, sinf(pitch), fz * cp, 1, zoom);
    int seen = 0, species_count = 0;
    for (int i = 0; i < ANIMAL_KINDS; i++) {
        seen += frame.number[i];
        if (frame.number[i]) {
            assert(frame.range[i] > 0 && frame.range[i] <= PHOTO_FAR);
            species_count++;
        } else
            assert(!frame.range[i]);
    }
    assert(seen == frame.animals && frame.count == species_count);
    assert(frame.count
               ? frame.primary >= 0 && frame.primary < ANIMAL_KINDS && frame.number[frame.primary]
               : frame.primary == -1);
    return frame;
}
static void photography(void) {
    world_init(71, true);
    PhotoFrame pair = viewfinder(0, 1.296f, 0, 1, false);
    assert(pair.count == 2 && pair.number[VALLEY_DEER] == 1 && pair.number[BULL_ELK] == 1);
    assert(pair.primary == BULL_ELK && pair.range[VALLEY_DEER] < pair.range[BULL_ELK]);
    /* The deer is well outside the old center cone, then falls outside a 2x crop.
     * At 4x the elk's body center is off-screen but antlers remain in frame. */
    PhotoFrame zoom = viewfinder(0, 1.296f, 0, 2, false);
    assert(zoom.count == 1 && zoom.primary == BULL_ELK && zoom.range[BULL_ELK] == pair.range[BULL_ELK]);
    assert(viewfinder(0, 1.296f, 0, 4, false).number[BULL_ELK]);
    assert(!viewfinder(0, 1.404f, .5f, 1, false).count);
    /* The second truck hides the nearer deer, then leaves the frame. A
     * second, distant deer in this direction is hidden by the scenery. */
    PhotoFrame covered = viewfinder(0, 1.296f, 0, 1, true);
    assert(covered.count == 1 && covered.primary == BULL_ELK);
    assert(!viewfinder(0, 1.6f, 0, 2, true).count);
    PhotoFrame open = viewfinder(0, 1.6f, 0, 2, false);
    assert(open.animals == 1 && open.primary == VALLEY_DEER);
    /* Optical reach grows with zoom but stops at the animal draw radius. */
    assert(!viewfinder(30, .3f, 0, 1, false).number[MEADOW_RABBIT]);
    assert(!viewfinder(30, .3f, 0, 1.4f, false).number[MEADOW_RABBIT]);
    assert(viewfinder(30, .3f, 0, 2, false).range[MEADOW_RABBIT] > 44);
    PhotoFrame rabbits = viewfinder(234, -.9f, 0, 1, false);
    assert(rabbits.count == 1 && rabbits.number[MEADOW_RABBIT] == 2);
    assert(fabsf(rabbits.range[MEADOW_RABBIT] - 23.73f) < .15f);
    PhotoFrame trio = viewfinder(408, .15f, 0, 1, false);
    assert(trio.count == 3 && trio.number[MARMOT] && trio.number[RED_FOX] && trio.number[VALLEY_DEER]);
    assert(!viewfinder(408, .15f, 0, 4, false).count);
    /* Above the left shoulder, outside a horizontal-only frustum. */
    float x = 23.2f, z = 173.f, pitch = 1.3962634f;
    world_warm(x, z);
    camera_subjects(z);
    world_draw(x, z, 0, 1, 1800, 1.9f, inspect);
    PhotoFrame overhead =
        world_photo_frame(x, world_height(x, z) + 1.8f, z, 0, sinf(pitch), cosf(pitch), 1.9f, 1);
    assert(overhead.number[BALD_EAGLE] == 1);
    assert(!world_photo_frame(0, 10, 0, 0, 0, 1, 0, NAN).count);
    world_free();
    assert(!world_photo_frame(0, 10, 0, 0, 0, 1, 0, 1).count);
    puts("Multi-animal frames, duplicate species, zoom, cropping and occlusion passed");
}

static void motion(void) {
    world_init(71, true);
    world_warm(0, 0);
    Truck a = {0}, b = {0};
    park(&a, 0, 0, 0);
    for (int i = 0; i < 4; i++)
        assert(fabsf(a.spring[i]) < .2f && fabsf(a.wheel) < .2f);
    b = a;
    Controls gas = {.throttle = 1};
    for (int i = 0; i < 120; i++)
        drive_step(&a, gas, 1.f / 60);
    for (int i = 0; i < 60; i++)
        drive_step(&b, gas, 1.f / 30);
    assert(fabsf(a.z - b.z) < .01f && a.speed > 10);
    float dist = a.distance;
    for (int i = 0; i < 90; i++)
        drive_step(&a, (Controls){.brake = true}, 1.f / 60);
    assert(a.speed == 0 && a.distance > dist);
    dist = a.distance;
    drive_step(&a, gas, NAN);
    drive_step(&a, gas, -1);
    assert(a.distance == dist);
    park(&a, 0, 0, 0);
    a.low = true;
    for (int i = 0; i < 100; i++)
        drive_step(&a, gas, 1.f / 60);
    assert(a.speed < 8.6f && a.speed > 5);
    for (int sign = -1; sign <= 1; sign += 2) {
        park(&a, 0, 0, 0);
        for (int j = 0; j < 45; j++)
            drive_step(&a, (Controls){1, sign, false, false}, 1.f / 60);
        assert(sign * a.yaw < 0 && sign * a.z > 0);
    }
    float x, z;
    assert(world_nearest_tree(0, 0, 23, &x, &z));
    assert(world_obstacle(x, z));
    park(&a, 0, 0, 0);
    drive_step(&a, (Controls){.winch = true}, .1f);
    assert(a.winching && hypotf(a.x - x, a.z - z) < hypotf(x, z));
    drive_step(&a, (Controls){0}, .1f);
    assert(!a.winching);
    world_home(&x, &z);
    park(&a, x, z - 3.5f, 0);
    bool blocked = false;
    for (int i = 0; i < 60; i++)
        if (drive_step(&a, gas, 1.f / 30) == BLOCKED) blocked = true;
    assert(blocked && a.z < z - 2.45f);
    x = world_river_x(0);
    while (world_height(x, 0) < -.8f)
        x -= .25f;
    world_warm(x, 0);
    park(&a, x, 0, 1.57079633f);
    bool deep = false;
    for (int j = 0; j < 60; j++) {
        assert(drive_step(&a, gas, 1.f / 30) == NORMAL);
        if (a.floating) deep = true;
    }
    assert(deep && a.x > x + 1 && a.y > -.9f);
    dist = a.distance;
    float wet_x = a.x, wet_z = a.z, wet_yaw = a.yaw;
    assert(right_truck(&a, 0, NULL, NULL));
    assert(a.speed == 0 && a.distance == dist && a.floating && a.depth > .5f);
    assert(a.x == wet_x && a.z == wet_z && a.yaw == wet_yaw);
    world_free();
    puts("Brakes, reverse, gearbox, steering, winch, obstacles, deep water and recovery passed");
}
static void graphics(void) {
    world_init(71, true);
    for (int i = -128; i <= 128; i++) {
        float z = i * 37.f, x = world_trail(z).x;
        Truck t = {0};
        park(&t, x, z, i * .22f);
        t.spin = i * .7f;
        t.winching = true;
        t.anchor_x = x - 4;
        t.anchor_z = z + 6;
        model[MODEL_CAP].x = 123456;
        int n = truck_model(model, &t, i % 2, i % 3);
        assert(n > 1200 && n < MODEL_CAP && model[MODEL_CAP].x == 123456);
        inspect(model, n);
        int m = sky_model(model, 0, 2, 5, .7f, .8f, .9f, (i + 128) / 256.f);
        assert(m < SKY_CAP);
        int roof = 0;
        for (int j = 0; j < m; j += 3)
            if (model[j].y == 1102 && model[j + 1].y == 1102 && model[j + 2].y == 1102) roof++;
        assert(roof == 24);
        inspect(model, m);
    }
    world_free();
    puts("257 paired truck and sky mesh checks passed");
}
int main(void) {
    streaming();
    cabins();
    wildlife();
    photography();
    motion();
    graphics();
    return 0;
}
