#include "atlas.h"
#include "rally.h"
#include "save.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static void visit(int id) {
    float z = 24 + id * 300.f;
    world_remember_cabin(world_trail(z).x - 11, z);
}

static void menu(void) {
    CabinMap map;
    AtlasView view = {0, 1220, 4};
    cabin_map_open(&map, view);
    assert(map.count == 1 && map.view.z == 24);
    char name[12];
    cabin_name(name, map.view.z);
    assert(!strcmp(name, "Home"));
    cabin_name(name, -276);
    assert(!strcmp(name, "S01"));
    cabin_name(name, 3024);
    assert(!strcmp(name, "N10"));

    for (int i = 1; i <= 5; ++i) visit(i);
    visit(-1);
    visit(-1);
    cabin_map_open(&map, view);
    assert(map.count == 7 && map.rows[0].index == 4);
    CabinRow quick[3];
    assert(cabin_rows(quick, 3, view.x, view.z) == 3);
    for (int i = 0; i < 3; ++i) assert(quick[i].index == map.rows[i].index);
    cabin_select(&map, 0, 1, -1);
    assert(map.selected == 4);
    cabin_select(&map, 0, 0, 3); /* fourth row on partial page */
    assert(map.selected == 4);
    cabin_select(&map, 0, 0, 2);
    assert(map.selected == 6 && map.view.z == -276 && map.view.stride == 4);
    cabin_select(&map, 1, 0, -1);
    assert(map.selected == 0 && map.view.z == 1224);
    cabin_select(&map, 0, -1, -1);
    assert(map.selected == 4);
    cabin_select(&map, 0, 1, -1);
    assert(map.selected == 0);
    for (int i = 6; i < 40; ++i) visit(i);
    cabin_map_open(&map, view);
    assert(map.count == MAX_CABINS);
    bool seen[MAX_CABINS] = {0};
    for (int i = 0; i < map.count; ++i) {
        const CabinRow *c = &map.rows[map.selected];
        assert(!seen[c->index] && c->x == map.view.x && c->z == map.view.z);
        if (i) assert(map.rows[i - 1].dist <= c->dist);
        seen[c->index] = true;
        cabin_select(&map, 1, 0, -1);
    }
    assert(map.selected == 0 && seen[0]);
}

static void travel(int world) {
    biome_set(world);
    world_init(71 + world, true);
    /* A new world must not inherit the last map's stops. */
    assert(world_cabin_count() == 1);
    for (int i = -3; i <= 6; ++i) visit(i);
    Truck car = {.distance = 4012, .lights = true, .drag = true, .low = true, .locks = 2};
    park(&car, 0, 0, 0);
    SaveData saved = snapshot(&car, .35);
    world_set_cabins(NULL, NULL, 0);
    CabinMap map;
    cabin_map_open(&map, (AtlasView){0, 0, 2});
    cabin_select(&map, -1, 0, -1);
    assert(!map.count && !rally_cabin(&car, 0, 0, NULL, NULL));
    world_set_cabins(saved.cabin_x, saved.cabin_z, saved.cabin_count);
    cabin_map_open(&map, (AtlasView){0, 0, 2});
    assert(map.count == 10);
    for (int i = 0; i < map.count; ++i) {
        Truck before = car;
        cabin_select(&map, 1, 0, -1);
        assert(!memcmp(&car, &before, sizeof car));
        const CabinRow *row = &map.rows[map.selected];
        car.tipped = car.winching = true;
        assert(rally_cabin(&car, row->index, 0, NULL, NULL));
        assert(!car.tipped && !car.winching && !car.speed && !world_obstacle(car.x, car.z));
        assert(car.distance == 4012 && car.lights && car.low && car.locks == 2);
        float x, z;
        assert(world_touch_cabin(car.x, car.z, 13, &x, &z) && x == row->x && z == row->z);
    }
    Truck before = car;
    assert(!rally_cabin(&car, -1, 0, NULL, NULL));
    assert(!rally_cabin(&car, saved.cabin_count, 0, NULL, NULL));
    assert(!memcmp(&car, &before, sizeof car));

    /* All seats confirm the same distant selection before network updates. */
    const NetPose *empty[NET_PLAYERS + 1] = {0};
    Truck parked[NET_PLAYERS + 1];
    for (int i = 1; i <= NET_PLAYERS; ++i) {
        parked[i] = car;
        assert(rally_cabin(&parked[i], 2, i, empty, NULL));
        assert(fabsf(parked[i].z - saved.cabin_z[2]) < 15);
        for (int j = 1; j < i; ++j)
            assert(hypotf(parked[i].x - parked[j].x, parked[i].z - parked[j].z) >= 5.99f);
    }
    assert(biome_world() == world && world_cabin_count() == saved.cabin_count);
    world_free();
}

int main(void) {
    biome_set(BIOME_PINE);
    world_init(71, true);
    menu();
    world_free();
    for (int i = 0; i < 3; ++i) travel(i);
    puts("Cabin map paging, saved visits, 30 solo respawns and simultaneous convoy arrivals passed.");
}
