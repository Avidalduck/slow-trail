#include "ruts.h"
#include "world.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static Vtx v[RUTS_CAP], saved[RUTS_CAP];

static int draw(void) {
    int n = ruts_draw(v, 0, 0);
    assert(n >= 0 && n <= RUTS_CAP && n % 3 == 0);
    for (int i = 0; i < n; i++) {
        Vtx a = v[i], b = v[i - i % 3];
        assert(isfinite(a.x + a.y + a.z + a.r + a.g + a.b) && a.a == 1);
        assert(hypotf(a.x - b.x, a.z - b.z) < 1.5f);
    }
    return n;
}

/* An unloaded wheel must break its strip even on a very short hop.
 * A reversal preserves the part of the rut already impressed. */
static void interruption(void) {
    ruts_clear();
    Truck t = {.x = 62, .z = 260, .speed = .1f, .mud = {1}, .load = {1}};
    ruts_step(&t, .05f);
    t.z += .2f;
    ruts_step(&t, .05f);
    assert(draw() == 12);
    assert(fabsf(.5f * (v[0].x + v[1].x) - 62.84f) < .001f);
    float end = v[2].z;
    t.speed = -.1f;
    t.z -= .1f;
    ruts_step(&t, .05f);
    assert(draw() == 12 && v[2].z == end);
    t.speed = 0;
    for (int i = 0; i < 6; i++) {
        Truck u = t;
        if (i == 0) u.tyre_lift[0] = .1f;
        if (i == 1) u.load[0] = 0;
        if (i == 2) u.airborne = true;
        if (i == 3) u.floating = true;
        if (i == 4) u.tipped = true;
        if (i == 5) u.mud[0] = 0;
        u.slip[0] = 1;
        u.z += .2f;
        ruts_step(&u, .1f);
        t.z += .4f;
        ruts_step(&t, .1f);
        assert(draw() == 12 && v[2].z == end);
    }
    t.z += 12;
    ruts_step(&t, .1f);
    assert(draw() == 12);
    t.z += .3f;
    ruts_step(&t, .1f);
    assert(draw() == 24);
    ruts_clear();
    assert(!draw());
}

/* Follow a single clod even after the truck has moved and turned away. */
static void spin(int sign) {
    ruts_clear();
    Truck t = {.x = 62, .z = 260, .mud = {1}, .load = {1}, .sink = {.2f}, .slip = {1}};
    t.torque[0] = sign * 500;
    ruts_step(&t, .1f);
    t.airborne = true;
    t.x += 4;
    t.yaw = 1.7f;
    float y[3], z[3];
    for (int i = 0; i < 3; i++) {
        assert(draw() == 9);
        y[i] = .5f * (v[0].y + v[2].y);
        z[i] = v[0].z;
        ruts_step(&t, .05f);
    }
    assert(sign * (z[2] - z[0]) < 0 && fabsf(z[0] + z[2] - 2 * z[1]) < .001f);
    assert(y[1] > y[0] && fabsf(y[0] + y[2] - 2 * y[1] + 9.81f * .05f * .05f) < .001f);
    for (int i = 0; i < 12; i++)
        ruts_step(&t, .1f);
    assert(!draw());
}

static void crossing(int fps, float steer) {
    Truck t = {.low = true, .wetness = .6f};
    park(&t, 29, 75, -1.5707963f);
    ruts_clear();
    for (int i = 0; i < 3 * fps; i++) {
        Controls pad = {.throttle = 1, .steer = i > fps ? steer : 0};
        assert(drive_step(&t, pad, 1.f / fps) == NORMAL);
        ruts_step(&t, 1.f / fps);
        draw();
    }
    int moving = draw();
    /* End contact and let the thrown soil land. */
    t.airborne = true;
    for (int i = 0; i < 15; i++)
        ruts_step(&t, .1f);
    int n = draw();
    assert(moving > n && n > 300);
    int left = 0, right = 0;
    for (int i = 0; i < n; i++) {
        if (v[i].x < t.x + 3) continue;
        if (v[i].z < 75) left++;
        if (v[i].z > 75) right++;
    }
    if (!steer) assert(left > 40 && right > 40);
    else assert(t.z > 76);
    memcpy(saved, v, n * sizeof *v);
    world_warm(-1450, 2048);
    float ox = world_origin_x(), oz = world_origin_z();
    assert(ox && oz && ruts_draw(v, ox, oz) == n);
    for (int i = 0; i < n; i++) {
        assert(v[i].x == saved[i].x - ox && v[i].z == saved[i].z - oz);
        assert(v[i].y == saved[i].y);
    }
    world_warm(29, 75);
    assert(draw() == n && !memcmp(v, saved, n * sizeof *v));
}

int main(void) {
    world_init(71, true);
    world_warm(62, 260);
    interruption();
    spin(-1);
    spin(1);
    world_warm(29, 75);
    for (int fps = 15; fps <= 60; fps *= 2) {
        crossing(fps, 0);
        crossing(fps, -.2f);
    }
    world_free();
    puts("Mud tracks, turns, wheel lift, reversal, rebase and ballistic spray passed");
    return 0;
}
