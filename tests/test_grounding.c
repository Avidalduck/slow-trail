/* Measure the gap between submitted tyre and terrain triangles. The
 * suspension's own height sampler must not supply the expected result. */
#include "model.h"
#include "world.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

static Vtx mesh[MODEL_CAP];
static int tread[4][20];
static float cx, cz, gap[4];

/* Locate the two triangles of each tread face before posing the truck.
 * Rotation, steering and suspension can all move the lowest point. */
static void calibrate(void) {
    int n = truck_model(mesh, &(Truck){0}, false, false), count[4] = {0};
    for (int i = 0; i < n; i += 3) {
        Vtx p = mesh[i];
        if (fabsf(p.x) < .64f || p.r != p.g || fabsf(p.b - p.r - .025f) > .0001f ||
            (p.r != .095f && p.r != .16f))
            continue;
        int slot = (p.x < 0) + 2 * (p.z < 0);
        assert(count[slot] < 20);
        tread[slot][count[slot]++] = i;
    }
    for (int i = 0; i < 4; ++i)
        assert(count[i] == 20);
}

static void compare(const Vtx *v, int n) {
    for (int i = 0; i < n; i += 3) {
        const Vtx *p = v + i;
        if (fabsf(p->x - cx) > 6 || fabsf(p->z - cz) > 6) continue;
        float bx = p[1].x - p->x, bz = p[1].z - p->z;
        float dx = p[2].x - p->x, dz = p[2].z - p->z;
        float det = bx * dz - bz * dx;
        if (fabsf(det) < .04f) continue;
        for (int slot = 0; slot < 4; ++slot)
            for (int k = 0; k < 20; ++k) {
                const Vtx *t = mesh + tread[slot][k];
                /* Sample across both tread edges and the interior. */
                for (int a = 0; a <= 16; ++a)
                    for (int b = 0; b <= 16 - a; ++b) {
                        float u = a / 16.f, w = b / 16.f;
                        float x = t->x - p->x + u * (t[1].x - t->x) + w * (t[2].x - t->x);
                        float z = t->z - p->z + u * (t[1].z - t->z) + w * (t[2].z - t->z);
                        float r = (x * dz - z * dx) / det, s = (bx * z - bz * x) / det;
                        if (r < 0 || s < 0 || r + s > 1) continue;
                        float y = t->y - p->y + u * (t[1].y - t->y) + w * (t[2].y - t->y);
                        y -= r * (p[1].y - p->y) + s * (p[2].y - p->y);
                        if (y < gap[slot]) gap[slot] = y;
                    }
            }
    }
}

static void settle(float x, float z, float yaw, int wheel, bool mud) {
    world_warm(x, z);
    Truck t = {.low = true, .wetness = mud};
    park(&t, x, z, yaw);
    for (int i = 0; i < 180; ++i)
        assert(drive_step(&t, (Controls){.brake = true}, 1.f / 60) == NORMAL);
    assert(!t.tipped && !t.airborne && t.load[wheel] > .25f);
    assert(mud ? t.sink[wheel] > .07f : t.tyre_lift[wheel] > .2f);
    cx = t.x - world_origin_x();
    cz = t.z - world_origin_z();
    for (int i = 0; i < 4; ++i)
        gap[i] = 100;
    truck_model(mesh, &t, false, false);
    world_draw(t.x, t.z - 8, 0, 1, 48, 0, compare);
    printf("At %.2f, %.2f wheel %d carries %.2f with %.1f cm clearance\n", t.x, t.z, wheel,
           t.load[wheel], 100 * gap[wheel]);
    for (int i = 0; i < 4; ++i)
        if (t.load[i] > .25f) assert(fabsf(gap[i] + t.sink[i]) < .055f);
}

/* Drop onto the sloping, triangulated exit while steering. Read back the
 * actual rendered tyre vertices after each step, including first impact.
 * Each world shifts the crest relative to the near mesh. */
static void drop(int fps) {
    Crosscut c = world_cut(0, 2);
    float z = c.z + 19;
    Truck t = {.low = true, .drag = true};
    world_warm(c.x, z);
    park(&t, c.x, z, 3.03f);
    t.y += 7;
    t.heave = -32;
    t.airborne = true;
    t.speed = 6;
    float worst = 0;
    int grounded = 0;
    for (int frame = 0; frame < fps * 2; frame++) {
        world_update(t.x, t.z);
        Controls cpad = {.steer = frame < fps / 3 ? .7f : -.3f, .brake = frame > fps / 2};
        assert(drive_step(&t, cpad, 1.f / fps) == NORMAL);
        truck_model(mesh, &t, false, false);
        for (int i = 0; i < 4; i++)
            for (int j = 0; j < 20; j++)
                for (int k = 0; k < 3; k++) {
                    Vtx p = mesh[tread[i][j] + k];
                    float x = p.x + world_origin_x(), z = p.z + world_origin_z();
                    assert(world_mesh_ready(x, z));
                    worst = fmaxf(worst, world_mesh_height(x, z) - p.y - t.sink[i]);
                }
        if (!t.airborne) grounded++;
    }
    printf("World %d, %d Hz, drop maximum tread penetration %.2f mm\n", biome_world(), fps, 1000 * worst);
    assert(worst < .009f && grounded > fps && !t.tipped);
}

/* Drive into the sandstone ledges in seed 71. These are reachable starts,
 * not teleports into solid rock. Test the approach as well as the escape. */
static void ledge(float x, float z, float yaw, int frames, int fps) {
    world_warm(x, z);
    Truck t = {.low = true, .drag = true};
    park(&t, x, z, yaw);
    int blocked = 0;
    float worst = 0;
    int points[40], count = 0;
    /* Locate both lower bumper edges before posing the model. */
    Truck ref = {.x = world_origin_x(), .z = world_origin_z()};
    int n = truck_model(mesh, &ref, false, false);
    for (int i = 0; i < n; i++)
        if (fabsf(fabsf(mesh[i].z) - 1.69f) < .001f && fabsf(mesh[i].y - .47f) < .001f) {
            assert(count < 40);
            points[count++] = i;
        }
    assert(count >= 4);
    for (int i = 0; i < frames * fps / 30; ++i) {
        blocked += drive_step(&t, (Controls){.throttle = .28f}, 1.f / fps) == BLOCKED;
        world_update(t.x, t.z);
        truck_model(mesh, &t, false, false);
        for (int k = 0; k < count; ++k) {
            Vtx p = mesh[points[k]];
            float h = world_contact_height(p.x + world_origin_x(), p.z + world_origin_z());
            worst = fmaxf(worst, h - p.y);
        }
    }
    cx = t.x - world_origin_x();
    cz = t.z - world_origin_z();
    for (int i = 0; i < 4; ++i) gap[i] = 100;
    world_draw(t.x, t.z - 8, 0, 1, 48, 0, compare);
    float travel = hypotf(t.x - x, t.z - z);
    x = t.x;
    z = t.z;
    int reject = 0;
    for (int i = 0; i < fps * 2; ++i) {
        reject += drive_step(&t, (Controls){.throttle = -.95f}, 1.f / fps) == BLOCKED;
        world_update(t.x, t.z);
    }
    float back = (x - t.x) * sinf(yaw) + (z - t.z) * cosf(yaw);
    printf("Redrock %.0f, %d Hz, bumper overlap %.2f mm, backed out %.2f m\n",
           z, fps, 1000 * worst, back);
    assert(blocked && travel > 1 && worst < .009f);
    assert(!t.tipped && back > 1 && reject < fps / 2);
    /* Check tread interiors against the submitted triangles independently. */
    for (int i = 0; i < 4; i++) assert(gap[i] >= -.015f && gap[i] < 2);
}

int main(void) {
    world_init(71, true);
    calibrate();
    /* Opposing banks on Split Ridge and Red Steps. Before accounting for
     * the shoulder on the downhill facet, these tyres hovered 10–12 cm. */
    settle(-574.623779f, 1168.354736f, -1.569045f, 3, false);
    settle(-597.395325f, 1168.354736f, -1.569045f, 1, false);
    settle(238.454575f, 629.580566f, .599885f, 3, false);
    /* The riverbank deliberately buries the loaded tread. */
    settle(62, 260, 0, 1, true);
    world_free();
    for (int k = BIOME_PINE; k <= BIOME_FROST; ++k) {
        biome_set(k);
        world_init(71, true);
        for (int fps = 15; fps <= 60; fps *= 2) {
            drop(fps);
            if (k == BIOME_REDROCK) {
                ledge(-501.67780f, 1355.32068f, 1.88514471f, 150, fps);
                ledge(-517.31396f, 1150.64978f, 3.80216336f, 150, fps);
                ledge(-153.38257f, 470.69226f, 3.74820018f, 250, fps);
            }
        }
        world_free();
    }
    return 0;
}
