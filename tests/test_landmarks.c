#include "drive.h"
#include "world.h"
#include "landmarks.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static Vtx mesh[SITE_CAP + 1], later[SITE_CAP + 1];
static int peak;

/* The first mine is visible without leaving the road. A service stop
 * in front of the skip must fall within the cargo delivery radius. */
static void yard(void) {
    Site m = site_at(SITE_MINE, 0);
    float y = world_height(m.x, m.z), eye = world_height(0, 0) + 3;
    for (int i = 1; i < 100; i++) {
        float u = i * .01f;
        assert(world_height(m.x * u, m.z * u) < eye + u * (y + 15 - eye));
    }
    assert(site_blocked(m.x, m.z));
    assert(!site_blocked(m.x, m.z - 13));
    float x = world_trail(82).x + 6;
    assert(world_reserved(x, 82) && !world_obstacle(x, 82));
}

static void meshes(void) {
    for (int r = -1; r <= 1; r++)
        for (int i = 0; i < SITE_COUNT; i++) {
            Site p = site_at(i, r);
            world_warm(p.x, p.z);
            mesh[SITE_CAP].x = 12345;
            int n = sites_model(mesh, p.x, p.z, 0);
            assert(n > 300 && n < SITE_CAP && !(n % 3) && mesh[SITE_CAP].x == 12345);
            if (n > peak) peak = n;
            float min = 1000, top = -1000;
            int boards = 0;
            for (int j = 0; j < n; j++) {
                Vtx a = mesh[j];
                assert(isfinite(a.x + a.y + a.z + a.r + a.g + a.b) && a.a == 1);
                float dx = a.x + world_origin_x() - p.x, dz = a.z + world_origin_z() - p.z;
                if (fabsf(dx) < 22 && fabsf(dz) < 18) {
                    min = fminf(min, a.y);
                    top = fmaxf(top, a.y);
                }
                if (i == SITE_BRIDGE && fabsf(dx) < BRIDGE_LENGTH * .5f &&
                    fabsf(fabsf(dz) - BRIDGE_WIDTH * .5f) < .001f && a.y == BRIDGE_HEIGHT)
                    boards++;
            }
            float ground = world_height(p.x, p.z);
            assert(min <= ground + .01f && top > ground + 1);
            if (i == SITE_BRIDGE) assert(boards >= 500 && min < 0);
            int changed = sites_model(later, p.x, p.z, 1.7f);
            assert(changed == n);
            if (i == SITE_TOWER || i == SITE_CAMP || i == SITE_FALLS)
                assert(memcmp(mesh, later, sizeof(Vtx) * n) != 0);
            assert(!world_clipped());
        }
    assert(!sites_model(mesh, 5000, 0, 0));
}

/* Cruise from the road to the far bank and back under real suspension,
 * using the ordinary terrain, props and both sets of guardrails. */
static void cross_bridge(int region, int dir) {
    Site p = site_at(SITE_BRIDGE, region);
    float near = world_trail(p.z).x, far = p.x + 37;
    float start = dir > 0 ? near : far, end = dir > 0 ? far : near;
    world_warm(start, p.z);
    Truck t = {.low = true};
    park(&t, start, p.z, dir * 1.57079633f);
    for (int k = 0; k < 2400 && (end - t.x) * dir > 0; k++) {
        if (!(k % 2)) world_update(t.x, t.z);
        assert(drive_step(&t, (Controls){.throttle = 1}, 1.f / 30) == NORMAL);
        assert(!site_blocked(t.x, t.z) && !t.floating && !t.tipped && t.depth == 0);
        if (fabsf(t.x - p.x) < 25) assert(fabsf(t.y - BRIDGE_HEIGHT) < .17f);
    }
    assert((end - t.x) * dir <= 0 && !world_clipped());
}

static void approach(Truck *t, float x, float z) {
    for (int k = 0; k < 900; k++) {
        float dx = x - t->x, dz = z - t->z;
        if (hypotf(dx, dz) < 3.2f) return;
        float a = remainderf(atan2f(dx, dz) - t->yaw, 6.2831853f);
        float steer = fminf(1, fmaxf(-1, -2.5f * a));
        if (!(k % 2)) world_update(t->x, t->z);
        assert(drive_step(t, (Controls){.throttle = .77f, .steer = steer}, 1.f / 30) == NORMAL);
        assert(!site_blocked(t->x, t->z) && !t->floating && !t->tipped);
    }
    assert(0 && "landmark approach stalled");
}

/* Exercise the turn at the end of the rail, follow the bank to the
 * falls, and re-enter the water at the ford without respawning. */
static void excursions(void) {
    Site b = site_at(SITE_BRIDGE, 0), f = site_at(SITE_FALLS, 0);
    float ford = world_ford_z(b.z);
    Truck t = {.low = true};
    world_warm(b.x, b.z);
    park(&t, b.x, b.z, 1.57079633f);
    approach(&t, b.x + 36, b.z);
    approach(&t, b.x + 36, b.z + 7);
    for (int j = 17; j <= 43; j += 13)
        approach(&t, world_river_x(b.z + j) + 36, b.z + j);
    approach(&t, f.x - 12, f.z + 2);
    assert(hypotf(t.x - f.x, t.z - f.z) < 14);
    approach(&t, f.x - 12, f.z + 16);
    approach(&t, f.x - 6, ford - 14);
    approach(&t, f.x - 6, ford - 2);
    approach(&t, world_river_x(ford), ford);
    assert(t.depth > .2f);
    Site m = site_at(SITE_MINE, 0), c = site_at(SITE_CAMP, 0);
    world_warm(world_trail(90).x, 90);
    park(&t, world_trail(90).x, 90, 0);
    approach(&t, m.x, m.z - 10);
    assert(hypotf(t.x - m.x, t.z - m.z) < 16);
    world_warm(world_trail(c.z).x, c.z);
    park(&t, world_trail(c.z).x, c.z, -1.57079633f);
    approach(&t, c.x + 6, c.z);
    assert(hypotf(t.x - c.x, t.z - c.z) < 13);
}

static void districts(void) {
    for (int k = 0; k < 12; k++) {
        terrain_seed(71u + 413159u * k);
        for (int r = -24; r <= 24; r++) {
            Site mine = site_at(SITE_MINE, r), tower = site_at(SITE_TOWER, r);
            Site b = site_at(SITE_BRIDGE, r), f = site_at(SITE_FALLS, r);
            Site cave = site_at(SITE_CAVE, r), camp = site_at(SITE_CAMP, r);
            assert(b.z < f.z && f.z < cave.z && cave.z < camp.z);
            assert(b.x == world_river_x(b.z) && world_ford_z(b.z) > b.z + 100);
            assert(world_ground_sample(b.x, b.z).height < -2);
            float ford = world_ford_z(b.z);
            assert(world_height(world_river_x(ford), ford) < 0);
            for (float x = world_trail(b.z).x; x < b.x + 37; x++) {
                WorldSample a = world_sample(x, b.z);
                assert(a.height == world_height(x, b.z) && a.height > 0);
                assert(fabsf(world_height(x + 1, b.z) - a.height) < .6f);
                assert(!site_blocked(x, b.z) && world_reserved(x, b.z));
                if (fabsf(x - b.x) < BRIDGE_LENGTH * .5f) {
                    assert(a.height == BRIDGE_HEIGHT && a.trail == 1);
                    assert(site_blocked(x, b.z + 2.75f) && site_blocked(x, b.z - 2.75f));
                }
            }
            for (int i = -15; i <= 15; i++) {
                float z = mine.z + i;
                assert(!site_blocked(world_trail(z).x, z) && !site_blocked(world_pass(z).x, z));
                z = tower.z + i;
                assert(!site_blocked(world_spur(z).x, z));
                z = cave.z + i;
                assert(!site_blocked(world_trail(z).x, z));
                z = f.z + i;
                assert(!site_blocked(f.x - 12, z) && world_reserved(f.x - 12, z));
            }
            assert(site_blocked(cave.x + 8, cave.z) && site_blocked(f.x, f.z));
            assert(site_blocked(tower.x, tower.z) && world_spur(tower.z).x - tower.x < 19);
            assert(site_blocked(camp.x, camp.z) && !site_blocked(camp.x + 8, camp.z));
        }
    }
}

int main(void) {
    districts();
    world_init(71, true);
    world_warm(0, 82);
    yard();
    meshes();
    excursions();
    for (int r = -1; r <= 1; r++)
        for (int dir = -1; dir <= 1; dir += 2)
            cross_bridge(r, dir);
    world_free();
    printf("Six landmarks in 588 districts, peak %d vertices, six dry bridge crossings\n", peak);
    return 0;
}
