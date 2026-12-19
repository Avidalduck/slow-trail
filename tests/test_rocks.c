#include "drive.h"
#include "world.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

/* Seed 71 has an isolated boulder by the river and a smaller stone that
 * extends across the seam at x = -15. Both have a clear 10 m crossing. */
static const float bx = 57.072144f, bz = 31.997681f;
static const float sx = -14.859009f, sz = -7.776489f;
static float rendered_peak;

static void find_peak(const Vtx *v, int n) {
    for (int i = 0; i < n; i++)
        if (fabsf(v[i].x - bx) < .001f && fabsf(v[i].z - bz) < .001f)
            rendered_peak = fmaxf(rendered_peak, v[i].y);
}

static void tyre_profile(float peak) {
    float base = world_height(bx, bz);
    /* A cylinder supports the apex anywhere inside the width of its tread.
     * Along the rolling direction the circular arc instead drops by its sag. */
    float sag = .42f - sqrtf(.42f * .42f - .16f * .16f);
    float width = world_tyre_lift(bx + .16f, bz, base, 0, 1);
    float roll = world_tyre_lift(bx + .16f, bz, base, 1, 0);
    assert(fabsf(width - peak) < .001f && fabsf(roll - peak + sag) < .001f);
    assert(world_tyre_lift(bx, bz, base + 1, 0, 1) == 0);
    /* At the near tread edge (x = -0.435 m) the raised facet is 43.2 cm
     * above the base. The primary pyramid alone would only reach 35.3 cm. */
    float shoulder = world_tyre_lift(bx - .60f, bz, base, 0, 1);
    assert(fabsf(shoulder - .432f) < .002f);

    /* A tyre crossing this rock from either side of the 37% bank must find
     * the same world-space face height, irrespective of ground elevation. */
    for (int sign = -1; sign <= 1; sign += 2) {
        float x = bx + sign * .15f, ground = world_height(x, bz);
        assert(fabsf(ground - base) > .04f);
        float contact = ground + world_tyre_lift(x, bz, ground, 0, 1);
        assert(fabsf(contact - rendered_peak) < .001f);
    }

    /* Diagonal contact must remain continuous through the raised shoulder.
     * Stress the exposed edge too, as if terrain fell away below the rock. */
    for (int drop = 0; drop <= 1; ++drop) {
        float last = 0;
        for (int i = -180; i <= 180; ++i) {
            float x = bx + i * .01f;
            float ground = world_height(x, bz) - drop * 8;
            float lift = world_tyre_lift(x, bz, ground, .6f, .8f);
            assert(lift >= 0 && lift <= .93f && fabsf(lift - last) < .032f);
            assert(fabsf(lift - world_tyre_lift(x, bz, ground, -.6f, -.8f)) < .0001f);
            last = lift;
        }
        assert(last == 0);
    }
}

static void profile(void) {
    assert(world_rock_lift(bx, bz) == 0);
    assert(world_tyre_lift(bx, bz, 0, 0, 1) == 0);
    world_warm(0, 0);
    assert(!world_obstacle(bx, bz) && !world_obstacle(sx, sz));
    float peak = world_rock_lift(bx, bz);
    assert(peak > .7f && peak < .85f);
    rendered_peak = 0;
    world_draw(bx, bz - 5, 0, 1, 80, 0, find_peak);
    assert(fabsf(world_height(bx, bz) + peak - rendered_peak) < .001f);
    tyre_profile(peak);

    /* Moving out from the peak must never hit a step or a second, larger bump. */
    float last = peak;
    for (int i = 1; i <= 200; i++) {
        float lift = world_rock_lift(bx, bz + i * .01f);
        assert(lift >= 0 && lift <= last && last - lift < .012f);
        last = lift;
    }
    assert(last == 0);
    float left = world_rock_lift(-15.001f, sz);
    float right = world_rock_lift(-14.999f, sz);
    assert(left > .3f && fabsf(left - right) < .002f);
    float g = world_height(sx, sz);
    assert(world_tyre_lift(-15.001f, sz, g, 0, 1) > .3f);

    /* Evict, wrap the chunk ring, and stream the original rock back in. */
    world_warm(-2050, 3074);
    assert(world_rock_lift(bx, bz) == 0);
    assert(world_tyre_lift(bx, bz, 0, 0, 1) == 0);
    world_warm(0, 0);
    assert(world_rock_lift(bx, bz) == peak);
}

static void cross_rock(float dx, int direction, int fps, float throttle) {
    Truck t = {.low = true};
    park(&t, bx + dx, bz - 5 * direction, 0);
    float max_clearance = 0, max_contact = 0, articulation = 0;
    for (int i = 0; i < 5 * fps && direction * (t.z - bz) < 4; ++i) {
        world_update(t.x, t.z);
        assert(drive_step(&t, (Controls){.throttle = direction * throttle}, 1.f / fps) == NORMAL);
        assert(!t.tipped);
        if (fabsf(t.z - bz) < 2) {
            assert(direction * t.speed > 1);
            max_clearance = fmaxf(max_clearance, t.y - world_height(t.x, t.z));
            max_contact = fmaxf(max_contact, t.rock);
            for (int j = 0; j < 4; j += 2)
                articulation = fmaxf(articulation, fabsf(t.spring[j] - t.spring[j + 1]));
        }
    }
    assert(direction * (t.z - bz) >= 4);
    /* Removing the blocking cylinder alone would let the truck clip through. */
    assert(max_clearance > .1f && max_clearance < 1.5f);
    if (dx != 0) assert(max_contact > .4f && articulation > .15f);
}

/* A wide alpine rock just off the ridge. */
static const float ax = -724.063110f, az = 1144.769897f;
static int cap_faces;

static void check_cap(const Vtx *v, int n) {
    for (int i = 0; i < n; i += 3) {
        const Vtx *p = v + i;
        if (fabsf(p[2].x + world_origin_x() - ax) > .001f ||
            fabsf(p[2].z + world_origin_z() - az) > .001f)
            continue;
        cap_faces++;
        for (int k = 0; k < 3; k++) {
            float x = p[k].x + world_origin_x(), z = p[k].z + world_origin_z();
            float lift = p[k].y - world_height(x, z);
            assert(lift > .8f && fabsf(world_rock_lift(x, z) - lift) < .002f);
        }
    }
}

static void alpine(void) {
    world_warm(ax, az);
    assert(world_height(ax, az) > 350 && !world_obstacle(ax, az));
    float peak = world_rock_lift(ax, az);
    assert(peak > 1.3f && peak < 1.4f);
    cap_faces = 0;
    world_draw(ax, az - 6, 0, 1, 150, 0, check_cap);
    assert(cap_faces == 8 && !world_clipped());
    /* Check continuously rolling contacts, including where the cap
     * breaks into the steeper lower flank. */
    float last = 0;
    for (int i = -320; i <= 320; i++) {
        float x = ax + .006f * i, z = az + .008f * i;
        float ground = world_height(x, z);
        float tyre = world_tyre_lift(x, z, ground, .6f, .8f);
        assert(tyre >= world_rock_lift(x, z) - .001f);
        assert(fabsf(tyre - last) < .02f);
        assert(fabsf(tyre - world_tyre_lift(x, z, ground, -.6f, -.8f)) < .001f);
        if (!i) assert(fabsf(tyre - peak) < .001f);
        last = tyre;
    }
    /* Different lines put either tyre pair or the skid plate over the top. */
    for (int dir = -1; dir <= 1; dir += 2)
        for (int lane = -1; lane <= 1; lane++) {
            Truck t = {.low = true};
            park(&t, ax + .84f * lane, az - 6 * dir, 0);
            float rise = 0, loaded = 0;
            for (int i = 0; i < 300 && (t.z - az) * dir < 5; i++) {
                assert(drive_step(&t, (Controls){.throttle = .28f * dir}, 1.f / 30) == NORMAL);
                assert(!t.tipped);
                if (fabsf(t.z - az) < 2) {
                    rise = fmaxf(rise, t.y - world_height(t.x, t.z));
                    loaded = fmaxf(loaded, t.rock);
                }
            }
            assert((t.z - az) * dir >= 5 && rise > .50f);
            if (lane != 0) assert(loaded > 1);
        }
    for (int i = 0; i < 30; i++) {
        float z = az - 15 + i, x = world_spur(z).x;
        assert(!world_rock_lift(x, z) && !world_obstacle(x, z));
    }
    world_warm(0, 0);
    assert(!world_rock_lift(ax, az));
    world_warm(ax, az);
    assert(world_rock_lift(ax, az) == peak);
}

int main(void) {
    for (int detail = 0; detail <= 1; ++detail) {
        world_init(71, detail);
        profile();
        for (int direction = -1; direction <= 1; direction += 2)
            for (int side = -1; side <= 1; ++side)
                for (int ticks = 1; ticks <= 3; ++ticks) {
                    cross_rock(.84f * side, direction, 60 / ticks, 1);
                    cross_rock(.84f * side, direction, 60 / ticks, .45f);
                }
        alpine();
        world_free();
    }
    puts("Tyre sweep, mesh contact, seam, reload, 72 valley crossings and 12 alpine crossings passed");
    return 0;
}
