#include "drive.h"
#include "model.h"
#include "save.h"
#include "world.h"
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
        assert(a.g >= 0 && a.r >= 0 && a.b >= 0 && a.a == 1);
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
    assert(world_animal_count() == 9);
    assert(strstr(world_animal_note(2), "Bird") && strstr(world_animal_note(6), "Bird"));
    assert(strstr(world_animal_note(7), "Animal"));
    {
        Vtx posed[480];
        int bird, bear;
        for (int k = -1; k <= 9; k++) {
            int n = world_gallery(posed, 480, k, 1.2f, 3, 1, 5, 0);
            assert(n >= 24 && n % 3 == 0);
            inspect(posed, n);
        }
        bird = world_gallery(posed, 480, 2, 0.4f, 0, 0, 0, 0);
        bear = world_gallery(posed, 480, 7, 0.4f, 0, 0, 0, 0);
        assert(bird != bear && world_gallery(posed, 100, 0, 0, 0, 0, 0, 0) == 0);
    }
    world_free();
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
    for (int j = 0; j < 60; j++)
        if (drive_step(&a, gas, 1.f / 30) == SUBMERGED) deep = true;
    assert(deep && a.depth <= .85f);
    dist = a.distance;
    recover(&a);
    assert(a.speed == 0 && a.distance == dist && a.depth == 0 && a.x == world_trail(a.z).x);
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
        inspect(model, m);
    }
    world_free();
    puts("257 paired truck and sky mesh checks passed");
}
int main(void) {
    streaming();
    cabins();
    motion();
    graphics();
    return 0;
}
