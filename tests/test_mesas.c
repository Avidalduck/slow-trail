#include "drive.h"
#include "landmarks.h"
#include "world.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

/* A pocket lookup can occupy the very same Section slots as a terrain
 * query. Exercise the cold path first, then evict both caches in between
 * physics, material and render queries at identical coordinates. */
static void resample(int p, float x, float z) {
    world_mesa_x(p + 4, 0);
    float h = world_height(x, z);
    WorldSample draw = world_ground_sample(x, z);
    world_mesa_x(p - 4, 0);
    WorldSample drive = world_sample(x, z);
    assert(h == draw.height && h == drive.height);
    assert(draw.rock == drive.rock && draw.moisture == drive.moisture);
    assert(draw.rock >= 0 && draw.rock <= 1 && draw.moisture >= 0 && draw.moisture <= 1);
}

/* The first and later washes must fit between a moving river and the
 * high ground even when a bridge or ford shares the same latitude. */
static void washes(void) {
    float peak = 0, lean = 0;
    int count = 0;
    for (int k = 0; k < 12; k++) {
        terrain_seed(71u + 413159u * k);
        for (int p = -24; p <= 24; p++) {
            float cx, cz;
            world_pocket(p, &cx, &cz);
            resample(p, cx, cz);
            resample(p, cx + 44, cz - 36);
            float y = world_height(cx, cz);
            assert(y > 19 && y < 25 && world_canyon(cx, cz) == 1);
            assert(world_mesa_line(p, 155).height > y + 34);
            for (int t = -150; t <= 155; t++) {
                float z = cz + t;
                TrailPoint a = world_mesa_line(p, t);
                float x = a.x, f = 1 / hypotf(1, a.dx_dz), n = f * a.dx_dz;
                float g = fabsf(world_height(x + n, z + f) - world_height(x - n, z - f)) * .5f;
                float b = fabsf(world_height(x + f, z - n) - world_height(x - f, z + n)) * .5f;
                peak = fmaxf(peak, g);
                lean = fmaxf(lean, b);
                assert(g < .9f && b < .82f && a.height > 16);
                assert(world_mesa_x(p, t) == x && world_redrock(x, z) > .95f);
                assert(!world_canyon_blocked(x, z) && !site_blocked(x, z));
                assert(!world_redrock(world_trail(z).x, z) && !world_redrock(world_river_x(z), z));
                if (t >= 66 && t <= 84) {
                    /* The slot bottom follows an actual mesh column. */
                    float left = world_height(x + 1.5f, z), right = world_height(x - 1.5f, z);
                    assert(remainderf(x, 1.5f) == 0 && a.dx_dz == 0);
                    assert((left + right) * .5f - a.height > .62f);
                }
            }
            /* The arch and tower block their own footprints, but the old
             * invisible walls must not stop a driver on the first bench. */
            assert(world_canyon_blocked(cx + 28, cz - 6));
            for (int sign = -1; sign <= 1; sign += 2) {
                assert(world_canyon_blocked(cx + sign * 7, cz - 18));
                assert(!world_canyon_blocked(cx + sign * 11, cz));
            }
            unsigned owned = 0;
            for (int i = 0; i < 3; i++) {
                float x, z;
                int item, found;
                world_crate_spot(p, i, &x, &z, &item);
                assert(fabsf(world_height(x, z) - y) < .5f && !world_canyon_blocked(x, z));
                assert(world_nearest_crate(x, z, 3.4f, owned, NULL, NULL, &found) && found == item);
                owned |= item;
            }
            assert(owned == (PART_LIGHT | PART_PAINT | PART_SNORKEL));
            count++;
        }
    }
    printf("%d washes, peak centre grade %.2f and camber %.2f\n", count, peak, lean);
}

/* Real relief on both sides of the wash. An uninterrupted ramp cannot
 * satisfy the alternating ledge/flat check, nor can a few prop boxes. */
static void ledges(void) {
    float cx, cz;
    world_pocket(0, &cx, &cz);
    float y = world_height(cx, cz), high = y;
    int lips = 0, bench = 0;
    bool steep = false;
    for (int i = 1; i <= 94; i++) {
        float h = world_height(cx + i, cz);
        float step = h - world_height(cx + i - 1, cz);
        if (step > 1.5f && !steep) {
            lips++;
            steep = true;
        }
        if (fabsf(step) < .35f && h > y + 8) {
            bench++;
            steep = false;
        }
        high = fmaxf(high, h);
    }
    assert(lips >= 3 && bench >= 12 && high > y + 52);

    static Vtx mesh[SITE_CAP], later[SITE_CAP];
    world_warm(cx, cz);
    int count = sites_model(mesh, cx, cz, 0);
    assert(count > 600 && count < SITE_CAP && count % 3 == 0);
    assert(sites_model(later, cx, cz, 1) == count && memcmp(mesh, later, count * sizeof(Vtx)));
    float opening = 100;
    for (int i = 0; i < count; i++) {
        float x = mesh[i].x + world_origin_x() - cx, z = mesh[i].z + world_origin_z() - cz;
        if (fabsf(x) < 3 && fabsf(z + 18) < 3) opening = fminf(opening, mesh[i].y - y);
    }
    assert(opening > 5 && opening < 9);
}

/* Branch before the arch. Drive both ways along the oblique bedding
 * plane with the stock wagon, no lockers, steering assist or winch. */
static void side_climb(int p, int sign, int hz) {
    float x, z;
    world_pocket(p, &x, &z);
    z -= 31;
    Truck t = {.low = true};
    float u = sign > 0 ? 0 : 89;
    world_warm(x + u, z + .4f * u);
    park(&t, x + u, z + .4f * u, atan2f(sign, .4f * sign));
    float start = t.y;
    for (int k = 0; k < hz * 42; k++) {
        if (k % (hz / 15) == 0) world_update(t.x, t.z);
        assert(drive_step(&t, (Controls){.throttle = .5f}, 1.f / hz) == NORMAL);
        assert(!t.tipped && !t.floating && !world_canyon_blocked(t.x, t.z) && !site_blocked(t.x, t.z));
        if (sign > 0 ? t.x >= x + 89 : t.x < x) break;
    }
    assert(t.distance > 95 && t.distance < 97 && sign * (t.y - start) > 30 && !world_clipped());
}

int main(void) {
    washes();
    world_init(71, true);
    ledges();
    for (int i = 0; i < 3; i++)
        for (int dir = -1; dir <= 1; dir += 2)
            side_climb(i - 1, dir, 15 << i);
    world_free();
    puts("Sandstone arch clearance, crate access, benches and six side climbs passed");
}
