/* Inspect the generated rock groups, then take both sides of a split
 * using only normal driving inputs. A smooth reserved lane fails even
 * if it still leads to the top. */
#include "../source/world.c"
#include "controls.h"
#include "rally.h"
#include "save.h"
#include "weather.h"
#include <assert.h>
#include <stdio.h>

static float floor_mesh(float x, float z) {
    float u = x / 1.5f, v = z / 1.5f;
    int i = (int)floorf(u), j = (int)floorf(v);
    u -= i;
    v -= j;
    float a = world_grid_height(i, j), c = world_grid_height(i + 1, j + 1);
    float b = world_grid_height(i + (u > v), j + (v >= u));
    return (1 - fmaxf(u, v)) * a + fminf(u, v) * c + fabsf(u - v) * b;
}

static void inspect(float x, float z) {
    world_warm(x, z);
    int tall = 0, count = 0, wide = 0;
    for (int i = 0; i < PER_LEVEL; ++i) {
        const Apron *a = &aprons[i];
        assert(a->count <= 4);
        for (int j = 0; j < a->count; ++j) {
            const Shape *s = &a->stone[j];
            if (fabsf(s->m.x - x) > 20 || fabsf(s->m.z - z) > 20) continue;
            ++count;
            tall += s->m.h > 4;
            wide += s->m.rx > 4 && s->m.rz > 4;
            const uint8_t (*faces)[3] = s->terrace ? terrace_faces : massif_faces;
            for (int f = 0; f < 87; ++f) {
                MassPoint p = s->p[faces[f][0]], q = s->p[faces[f][1]], r = s->p[faces[f][2]];
                assert((q.x - p.x) * (r.z - p.z) > (r.x - p.x) * (q.z - p.z));
            }
            for (int k = 0; k < 8; ++k) {
                MassPoint p = s->p[k], q = s->p[(k + 1) & 7];
                for (int l = 0; l < 12; ++l) {
                    float t = l / 12.f;
                    float y = floor_mesh(p.x + (q.x - p.x) * t, p.z + (q.z - p.z) * t);
                    assert(p.y + (q.y - p.y) * t <= y);
                }
            }
        }
    }
    assert(!world_clipped() && count >= 10 && tall && wide >= 5);
}

typedef struct { float x, z, distance; } Mark;
static Mark path[800];
static int points;

static void add(float x, float z) {
    assert(points < 800);
    float d = 0;
    if (points) {
        Mark prev = path[points - 1];
        d = prev.distance + hypotf(x - prev.x, z - prev.z);
    }
    path[points++] = (Mark){x, z, d};
}

static float distance_to(const Truck *t, int i) {
    return hypotf(path[i].x - t->x, path[i].z - t->z);
}

static void climb(int side, bool summit) {
    points = 0;
    if (summit) {
        float z = 1508;
        for (float x = world_pass(z).x; x > world_spur(z).x; x -= .45f) {
            /* The pass itself curves. Solve the offset at this x. */
            for (int i = 0; i < 5; ++i) {
                float pass = world_pass(z).x;
                z = 1508 + fracture_cross((pass - x) / (pass - world_spur(z).x), side);
            }
            add(x, z);
        }
    } else {
        for (float z = 265; z <= 486; z += .5f)
            add(world_pass(z).x + side * fracture_fork(fracture_crest(z)), z);
    }

    Truck t = {.low = true, .locks = 2, .drag = true};
    DriveModes mode = {.crawl = true};
    world_warm(path[0].x, path[0].z);
    park(&t, path[0].x, path[0].z, atan2f(path[1].x - path[0].x, path[1].z - path[0].z));
    float start = t.y, ridden = 0;
    double now = .35;
    int axis = 0, i = 0;
    const float dt = 1.f / 30;
    for (int frame = 0; frame < 12000; ++frame) {
        int hi = i + 28;
        for (int j = i + 1; j <= hi && j < points; ++j)
            if (distance_to(&t, j) <= distance_to(&t, i)) i = j;
        if (i == points - 1) break;
        assert(distance_to(&t, i) < 6);
        if (frame % 6 == 0) {
            int j = i + 1;
            while (j < points - 1 && path[j].distance - path[i].distance < 4) ++j;
            float dx = path[j].x - t.x, dz = path[j].z - t.z;
            float steer = -7.5f * (dx * cosf(t.yaw) - dz * sinf(t.yaw)) / fmaxf(1, dx * dx + dz * dz);
            axis = (int)copysignf(18 + roundf(138 * fminf(1, fabsf(steer))), steer);
        }
        Weather weather = weather_at(now, t.y, world_seed());
        t.wetness = weather.wetness;
        t.snow = weather.snow;
        Controls c = drive_controls(&mode, (DrivePad){.circle_x = axis, .a = true}, &t, false, dt);
        float d = t.distance;
        assert(drive_step(&t, c, dt) == NORMAL && !t.tipped && !t.floating);
        now = advance_day(now, dt);
        world_update(t.x, t.z);
        assert(!world_clipped());
        if (!t.airborne && t.rock > .2f) ridden += t.distance - d;
    }
    assert(distance_to(&t, points - 1) < 1);
    assert(ridden > t.distance * .4f && t.y - start > (summit ? 110 : 48));
}

static void reload(void) {
    /* Parked 9.1 coordinates now intersecting a tower or sloping slab. */
    static const float spots[][2] = {{-87.751f, 361}, {-346.868f, 745}, {-366.868f, 779},
                                     {-95.751f, 391}, {-81.751f, 365}, {0, 0}};
    for (int i = 0; i < 6; ++i) {
        float x = spots[i][0], z = spots[i][1];
        world_warm(x, z);
        Truck t = {.drag = true, .low = true};
        park(&t, x, z, 0);
        assert(resume_stable(&t, false) || resume_nearby(&t, false));
        assert(t.yaw == 0 && hypotf(t.x - x, t.z - z) <= (z == 0 ? 0 : 16.01f));
        for (int j = 0; j < 90; ++j) drive_step(&t, (Controls){0}, 1.f / 60);
        assert(!t.tipped && isfinite(t.y));
    }
}

int main(void) {
    for (int world = 0; world < 3; ++world) {
        biome_set(world);
        world_init(71, true);
        inspect(world_pass(386).x, 386);
        inspect(world_pass(763).x, 763);
        inspect(world_pass(1508).x - 120, 1508);
        for (int side = -1; side <= 1; side += 2) {
            climb(side, false);
            climb(side, true);
        }
        if (!world) reload();
        world_free();
    }
    puts("Boulder field silhouettes, 12 branching climbs and 6 parked-save checks passed.");
}
