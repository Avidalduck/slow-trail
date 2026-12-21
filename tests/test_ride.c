/*
 * Black-box ride test. drive_step(), truck_model(), world_init/draw() from
 * the shipping build. Replace only the heightfield with a dry flat pad to
 * isolate one visible procedural rock at a time. Do not synthesize any
 * wheels, forces, or contact values. No game state writes after park.
 */
#include <math.h>
#include <stdbool.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <assert.h>
#include "controls.h"
#include "rig.h"
#include "model.h"
#include "world.h"
#include "habitat.h"

enum { N_CASES = 3 };
enum { CREEP, LOW, HIGH, REV, N_MODES };

static const float ground = 10.0f;
static float ramp;
typedef struct {
    float x, z, h;
} Stone;
static Stone stones[N_CASES];
static Stone *selected = NULL;
static Vtx rock_mesh[200];
static int nrock = 0;
void terrain_seed(uint32_t seed) {
    (void)seed;
}
TrailPoint world_trail(float z) {
    (void)z;
    return (TrailPoint){-5000, ground, 0};
}
TrailPoint world_pass(float z) {
    return world_trail(z);
}
TrailPoint nearest_trail(float x, float z) {
    (void)x;
    return world_trail(z);
}
int biome_world(void) {
    return -1;
}
float world_height(float x, float z) {
    (void)x;
    return ground + ramp * fmaxf(-4, fminf(24, z));
}
float world_rim_x(float z) {
    return world_trail(z).x;
}
bool world_spring_bank(float x, float z) {
    (void)x;
    (void)z;
    return false;
}
/* This test supplies its own dry, flat terrain instead of terrain.c. */
unsigned habitat_at(float x, float z, WorldSample a) {
    (void)x;
    (void)z;
    (void)a;
    return MEADOW;
}
float world_river_x(float z) {
    (void)z;
    return 5000;
}
float world_ford_z(float z) {
    (void)z;
    return 5000;
}
float world_water(float x, float z) {
    (void)x;
    (void)z;
    return 0;
}
WorldSample world_sample(float x, float z) {
    if (ramp) return (WorldSample){world_height(x, z), 1, 0, .3f};
    float grass = !selected || hypotf(x - selected->x, z - selected->z) < .01f;
    return (WorldSample){world_height(x, z), 1.f - grass, 1.f, 0};
}
/* Read the triangles that are submitted to the GPU. A rock apex has a
 * three-dimensional pyramid below it that intersects the flat ground.
 * Choose representative heights independently of the physics. */
static void scan(const Vtx *v, int n) {
    static const float ref[] = {.15f, .35f, .7f};
    for (int i = 0; i < n; i += 3) {
        const Vtx *p = v + i;
        if (p[0].y >= ground || p[1].y >= ground || p[2].y <= ground || p[2].y > ground + 1) continue;
        if (p[0].z != p[1].z || p[0].z >= p[2].z || p[0].x >= p[1].x) continue;
        if (fabsf(p[2].x) > 25 || fabsf(p[2].z) > 25) continue;
        Stone s = {p[2].x, p[2].z, p[2].y - ground};
        for (int j = 0; j < N_CASES; j++)
            if (!stones[j].h || fabsf(s.h - ref[j]) < fabsf(stones[j].h - ref[j])) stones[j] = s;
    }
}
static void capture(const Vtx *v, int n) {
    for (int i = 0; i < n; i += 3) {
        const Vtx *p = v + i;
        if (p[2].y <= ground || fabsf(p[2].x - selected->x) > 2 || fabsf(p[2].z - selected->z) > 2)
            continue;
        assert(nrock + 3 < 200);
        memcpy(rock_mesh + nrock, p, 3 * sizeof(Vtx));
        nrock += 3;
    }
}
static void build(void) {
    world_init(7733, true);
    world_warm(0, 0);
    nrock = 0;
    world_draw(0, -64, 0, 1, 256, 0, selected ? capture : scan);
}
static Vtx mesh[MODEL_CAP];
static int treads[MODEL_CAP], nmesh;
static float rest_hub[4], rest_body;
static int hull[MODEL_CAP];
/* Classify the unposed truck's rendered tread faces once, before driving.
 * A separate render for the same truck gives the exact posed triangles. */
static void calibrate(void) {
    Truck t = {0};
    park(&t, 0, 0, 0);
    rest_body = t.y;
    nmesh = truck_model(mesh, &t, false, false);
    int count[4] = {0};
    for (int i = 0; i < nmesh; i += 3) {
        Vtx p = mesh[i];
        treads[i] = -1;
        if (fabsf(p.r - p.g) < 1e-5f && fabsf(p.b - p.r - .025f) < 1e-5f && p.r < .2f &&
            fabsf(p.x) > .64f && fabsf(p.r - .105f) > .001f) {
            int slot = (p.x < 0) + 2 * (p.z < 0);
            treads[i] = slot;
            for (int j = 0; j < 3; j++)
                rest_hub[slot] += mesh[i + j].y;
            count[slot] += 3;
        } else if ((fabsf(p.g - p.r * 57.f / 52.f) < .001f || fabsf(p.g - p.r * 85.f / 213.f) < .001f) &&
                   p.y > ground + .24f && p.y < ground + .7f && fabsf(p.z) < 1.72f)
            hull[i] = true;
    }
    for (int j = 0; j < 4; j++) {
        assert(count[j] == 60);
        rest_hub[j] /= count[j];
        assert(fabsf(rest_hub[j] - ground - .44f) < .08f);
    }
}
/* Compute worst vertical interpenetration. For each pair of triangles,
 * projected overlap is a polygon. Extremal separation occurs at an
 * original vertex inside the other triangle or a pair of crossing edges. */
static float above(const Vtx *a, const Vtx *p, float sign) {
    float x = p->x - a[0].x, z = p->z - a[0].z;
    float bx = a[1].x - a[0].x, bz = a[1].z - a[0].z;
    float cx = a[2].x - a[0].x, cz = a[2].z - a[0].z;
    float det = bx * cz - bz * cx;
    if (fabsf(det) < 1e-8f) return 0;
    float r = (x * cz - z * cx) / det, s = (z * bx - x * bz) / det;
    if (r < 0 || s < 0 || r + s > 1) return 0;
    return sign * (a[0].y + (a[1].y - a[0].y) * r + (a[2].y - a[0].y) * s - p->y);
}
static float clip(const Vtx *a) {
    float worst = 0;
    if (a[0].y > ground + 1 && a[1].y > ground + 1 && a[2].y > ground + 1) return 0;
    for (int k = 0; k < nrock; k += 3) {
        Vtx *b = rock_mesh + k;
        for (int i = 0; i < 3; i++) {
            worst = fmaxf(worst, above(b, a + i, 1));
            worst = fmaxf(worst, above(a, b + i, -1));
            Vtx from = a[i], to = a[(i + 1) % 3];
            float cx = to.x - from.x, cz = to.z - from.z;
            for (int j = 0; j < 3; j++) {
                Vtx other = b[j], end = b[(j + 1) % 3];
                float dx = end.x - other.x, dz = end.z - other.z;
                float det = cx * dz - cz * dx;
                if (fabsf(det) < 1e-8f) continue;
                float x = other.x - from.x, z = other.z - from.z;
                float t = (x * dz - z * dx) / det, u = (x * cz - z * cx) / det;
                if (t < 0 || t > 1 || u < 0 || u > 1) continue;
                worst = fmaxf(worst, other.y + u * (end.y - other.y) - from.y - t * (to.y - from.y));
            }
        }
    }
    return worst;
}
typedef struct {
    float rise[4], clip[4], soil, hull;
} Display;
static Display read_mesh(Truck *t) {
    int n = truck_model(mesh, t, false, false);
    assert(n == nmesh);
    int cnt[4] = {0};
    Display p = {0};
    for (int i = 0; i < n; i += 3) {
        int slot = treads[i];
        if (slot >= 0) {
            for (int j = 0; j < 3; j++) {
                p.rise[slot] += mesh[i + j].y - rest_hub[slot];
                p.soil = fmaxf(p.soil, ground - mesh[i + j].y);
                cnt[slot]++;
            }
            p.clip[slot] = fmaxf(p.clip[slot], clip(mesh + i));
        } else if (hull[i])
            p.hull = fmaxf(p.hull, clip(mesh + i));
    }
    for (int i = 0; i < 4; i++)
        p.rise[i] /= cnt[i];
    return p;
}
/* Four starting offsets prevent a fortuitous peak landing on every frame.
 * At high speed, a small rock can pass between consecutive display frames. */
static void ride(int mode, int fps, int lane, float phase) {
    int reverse = mode == REV, sign = reverse ? -1 : 1;
    int lead = 2 * reverse + (lane < 0), trail = lead ^ 2;
    Truck t = {.low = mode == LOW || mode == CREEP};
    float dt = 1.f / fps;
    float approach = mode == HIGH ? 40.f : mode == CREEP ? 8.f : 15.f;
    float offset = phase * (mode == HIGH ? 18.f : mode == LOW ? 7.f : mode == REV ? 5.f : 1.96f) * dt;
    park(&t, selected->x - .84f * lane, selected->z - sign * (approach + offset), 0);
    float rise[2] = {0}, asym[2] = {0}, compression[2] = {0}, body = 0, roll = 0;
    int ticks[2] = {0};
    int done = 0;
    for (int f = 0; f < fps * 14; f++) {
        Controls pad = {.throttle = mode == CREEP ? .28f : sign};
        assert(drive_step(&t, pad, dt) == NORMAL);
        assert(!t.tipped);
        float z = sign * (t.z - selected->z);
        if (z < -3.7f) continue;
        assert(sign * t.speed > .35f);
        if (!done && z > 3.6f) done = f;
        if (done && f > done + fps * 2) {
            assert(fabsf(t.y - rest_body) < .025f && fabsf(t.pitch) < .025f && fabsf(t.roll) < .025f);
            break;
        }
        if (done) continue;
        Display d = read_mesh(&t);
        assert(d.soil < .08f && d.hull < .085f);
        body = fmaxf(body, t.y - rest_body);
        roll = fmaxf(roll, t.roll * lane);
        for (int k = 0; k < 2; k++) {
            int slot = k ? trail : lead;
            assert(d.clip[slot] < (selected->h < .4f ? .09f : .14f));
            if (d.rise[slot] > rise[k]) {
                rise[k] = d.rise[slot];
                ticks[k] = f;
            }
            float delta = t.spring[slot ^ 1] - t.spring[slot];
            /* When the first impact rolls the truck, the opposite rear
             * corner can have more load than the one climbing the rock. */
            if (k && fabsf(t.roll) > .20f) delta = fabsf(delta);
            asym[k] = fmaxf(asym[k], delta);
            if (t.tyre_lift[slot] > .05f) compression[k] = fmaxf(compression[k], -t.spring[slot]);
        }
    }
    assert(done);
    if (!lane && selected->h < .18f) assert(body < .025f);
    if (lane && mode != HIGH) {
        assert(body > .005f && roll > .004f);
        assert(ticks[0] < ticks[1]);
        for (int k = 0; k < 2; k++)
            assert(rise[k] > .35f * selected->h && asym[k] > .015f && compression[k] > .015f);
    }
}
static void restart(void) {
    for (int dx = -2; dx <= 2; dx++)
        for (int dz = -12; dz <= 12; dz++)
            for (int dir = -1; dir <= 1; dir += 2) {
                Truck t = {.low = true};
                park(&t, selected->x - .42f * dx, selected->z + .15f * dz, 0);
                float start = t.z;
                for (int k = 0; k < 181; k++)
                    drive_step(&t, (Controls){.brake = true}, 1.f / 60);
                assert(t.z == start && !t.tipped);
                for (int k = 0; k < 180; k++)
                    drive_step(&t, (Controls){.throttle = dir}, 1.f / 60);
                assert((t.z - start) * dir > 4 && !t.tipped);
            }
}
/* Sample the entire screen, including points behind the eye in plan
 * view. Only triangles actually submitted by the renderer count. */
static float ray_x[45], ray_z[45];
static bool hit[45];
static void floor_triangles(const Vtx *v, int n) {
    for (int i = 0; i < n; i += 3) {
        const Vtx *p = v + i;
        if (p->y != ground || p[1].y != ground || p[2].y != ground) continue;
        float bx = p[1].x - p->x, bz = p[1].z - p->z;
        float cx = p[2].x - p->x, cz = p[2].z - p->z;
        float area = bx * cz - bz * cx;
        if (fabsf(area) < .01f) continue;
        for (int k = 0; k < 45; k++) {
            if (hit[k]) continue;
            float dx = ray_x[k] - p->x, dz = ray_z[k] - p->z;
            float u = (dx * cz - dz * cx) / area, w = (bx * dz - bz * dx) / area;
            hit[k] = u >= -.0001f && w >= -.0001f && u + w <= 1.0001f;
        }
    }
}

static void overhead(void) {
    for (int i = 0; i < 24; i++) {
        float fx = sinf(i * .26179939f), fz = cosf(i * .26179939f);
        float h = cosf(1.31f), v = sinf(1.31f);
        for (int zoom = 1; zoom <= 4; zoom *= 2) {
            float d = 12.f * zoom;
            float x = -14.7f - d * h * fx, z = 14.8f - d * h * fz;
            world_update(-14.7f, 14.8f);
            for (int k = 0; k < 45; k++) {
                float col = (k % 9 - 4) * .203f, row = (k / 9 - 2) * .2437f;
                float t = d * v / (v - row * h), forward = h + row * v;
                ray_x[k] = x + t * (fx * forward + fz * col) - world_origin_x();
                ray_z[k] = z + t * (fz * forward - fx * col) - world_origin_z();
                hit[k] = false;
            }
            world_draw_eye(x, ground + d * v, z, fx * h, -v, fz * h, 1800, 0, floor_triangles);
            for (int k = 0; k < 45; k++) assert(hit[k]);
        }
    }
    puts("3,240 high-angle screen rays covered at 24 headings, including corners behind the eye");
}

static void steep_starts(void) {
    static const float grades[] = {.75f, 1, 1.35f, 1.60f};
    for (int g = 0; g < 4; g++) {
        ramp = grades[g];
        world_init(7733, true);
        world_warm(0, 0);
        for (int fps = 15; fps <= 60; fps *= 2) {
            for (int rig = 0; rig < RIG_COUNT; rig++) {
                Truck t = {.rig = rig, .kit = KIT_CARGO, .low = true};
                park(&t, 0, 0, 0);
                DriveModes m = {.crawl = true};
                for (int frame = 0; frame < fps * 3; frame++) {
                    Controls a = drive_controls(&m, (DrivePad){.a = true}, &t, false, 1.f / fps);
                    assert(a.throttle == .28f && !a.brake);
                    assert(drive_step(&t, a, 1.f / fps) == NORMAL && !t.tipped);
                    if (!frame) assert(t.torque[0] + t.torque[2] > 0 && t.speed > 0);
                }
                assert(t.z > 3 && t.speed > .8f && t.speed <= 2.f);
            }
            Truck w = {.low = true};
            park(&w, 0, 0, 0);
            Controls cable = {.winch = true};
            assert(drive_step(&w, cable, 1.f / fps) == NORMAL && w.winching);
            float anchor = w.anchor_z;
            for (int i = 0; i < fps * 2; i++) {
                assert(drive_step(&w, cable, 1.f / fps) == NORMAL);
                assert(w.winching && w.anchor_z == anchor && !w.tipped);
            }
            assert(w.z > 6 && w.z < anchor);
            drive_step(&w, (Controls){0}, 1.f / fps);
            assert(!w.winching);
        }
        world_free();
    }
    ramp = 0;
    puts("Loaded crawl hill starts and cable-only pulls on 75 to 160 percent grades passed");
}

int main(void) {
    steep_starts();
    build();
    overhead();
    world_free();
    calibrate();
    for (int i = 0; i < N_CASES; i++) {
        selected = stones + i;
        assert(selected->h);
        build();
        assert(nrock >= 12);
        int fps[] = {30, 60, 20};
        for (int mode = 0; mode < N_MODES; mode++)
            for (int lane = 1; lane >= -1; lane--)
                for (int f = 0; f < 3; f++)
                    for (int p = 0; p < 4; p++)
                        ride(mode, fps[f], lane, p * .25f);
        restart();
        world_free();
    }
    puts("432 rendered wheel/rock crossings and 750 mid-rock restarts passed");
}

WorldSample world_ground_sample(float x, float z) {
    return world_sample(x, z);
}
bool world_reserved(float x, float z) {
    (void)x;
    (void)z;
    return false;
}
/* Keep special districts outside the dry pad, even when the production
 * tile builder asks for a rock line, a wash or the nearest route. */
TrailPoint world_spur(float z) {
    return world_trail(z);
}
int world_pocket_near(float z) {
    (void)z;
    return 0;
}
float world_mesa_x(int pocket, float offset) {
    (void)pocket;
    return world_trail(offset).x;
}
TrailPoint world_mesa_line(int pocket, float offset) {
    (void)pocket;
    return world_trail(offset);
}
float world_fan_z(int district) {
    (void)district;
    return 5000;
}
float world_canyon(float x, float z) {
    (void)x;
    (void)z;
    return 0;
}
float world_redrock(float x, float z) {
    (void)x;
    (void)z;
    return 0;
}
float world_bog(float x, float z) {
    (void)x;
    (void)z;
    return 0;
}

Precinct world_precinct(int band) {
    return (Precinct){.x = -8000, .z = 8000, .band = band};
}
float world_gate_line(Precinct p, float v) {
    (void)v;
    return p.x;
}
Crosscut world_cut(int district, int index) {
    (void)district;
    (void)index;
    return (Crosscut){0};
}
bool world_cut_clear(float x, float z, float margin) {
    (void)x;
    (void)z;
    (void)margin;
    return false;
}
bool world_cut_below(float x, float y, float z) {
    return world_cut_clear(x, z, y);
}
bool world_cut_rail(float x, float z) {
    return world_cut_clear(x, z, 0);
}
