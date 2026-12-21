#include "atlas.h"
#include "controls.h"
#include "survey.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

/* Steering reads only the gold pointer that the player gets. In particular,
 * aiming directly at a ford or at the next gate through a bend fails here. */
static void follow(int line, int hz, int region) {
    world_init(71, true);
    float entry = region ? world_precinct(region * 3).z - 90 : 0;
    TrailPoint road = world_trail(entry);
    world_warm(road.x, entry);
    assert(survey_open(NULL, 71));
    Trailhead goal = trailhead_near(line, entry);
    assert(goal.region == region);
    Site gate = trailhead_at(goal, 0);
    Truck t = {.low = true, .drag = true};
    park(&t, road.x, entry, region ? atanf(road.dx_dz) : 0);
    survey_visit(t.x, t.z);
    assert(!survey_seen(gate.x, gate.z));
    float water = 0, steer = 0;
    for (int f = 0; f < (region ? 600 : 300) * hz && hypotf(t.x - gate.x, t.z - gate.z) > 7; f++) {
        if (!(f % (hz / 5))) {
            Site p = trailhead_pin(goal, t.x, t.z);
            float dx = p.x - t.x, dz = p.z - t.z;
            float demand = -7.4f * (dx * cosf(t.yaw) - dz * sinf(t.yaw)) / fmaxf(1, dx * dx + dz * dz);
            int raw = (int)copysignf(18 + roundf(138 * fminf(1, fabsf(demand))), demand);
            steer = pad_axis(raw, 0);
        }
        world_update(t.x, t.z);
        DriveResult r = drive_step(&t, (Controls){.throttle = 1, .steer = steer}, 1.f / hz);
        if (r == BLOCKED || t.tipped || t.floating || (f > hz && t.speed < .1f)) break;
        water = fmaxf(water, t.depth);
        survey_visit(t.x, t.z);
    }
    printf("%s %d Hz, guide traveled %.1f m, water %.2f m, gate %.2f m at x %.2f z %.2f\n",
           world_crawl_name(line), hz, t.distance, water, hypotf(t.x - gate.x, t.z - gate.z), t.x, t.z);
    fflush(stdout);
    assert(hypotf(t.x - gate.x, t.z - gate.z) <= 7 && survey_seen(gate.x, gate.z));
    assert(!t.tipped && !t.floating && !world_clipped());
    if (line == CRAWL_MESA) assert(water > .1f && water < .45f);
    world_free();
}

static uint32_t scroll[ATLAS_SIZE * ATLAS_SIZE], redraw[ATLAS_SIZE * ATLAS_SIZE];
static uint32_t pixel(const uint32_t *tex, int i, int j) {
    /* Independent top-down Morton decoder. +x is left, +z is north. */
    unsigned x = 127 - (i & 127), y = 127 - (j & 127);
    unsigned offset = (y / 8) * 1024 + (x / 8) * 64;
    for (int k = 0; k < 3; k++)
        offset += (((x >> k) & 1) + 2 * ((y >> k) & 1)) << (k * 2);
    return tex[offset];
}
static void moving_map(float x, float z, int step) {
    AtlasView view = {x, z, step};
    assert(survey_open(NULL, 71));
    atlas_reset();
    for (int f = 0; f < 40; f++) {
        view.x = x + 7 * f;
        view.z = z - 3 * f;
        if (f == 15 || f == 28) view.z += 1957;
        if (survey_visit(view.x, view.z)) atlas_reveal(view.x, view.z);
        atlas_update(scroll, view);
        assert(!atlas_update(scroll, view));
        int cx = (int)floorf(view.x / step), cz = (int)floorf(view.z / step);
        assert(pixel(scroll, cx, cz) != 0x1b302fffu);
        assert(pixel(scroll, cx + 50, cz + 30) == 0x1b302fffu ||
               survey_light((cx + 50.f) * step, (cz + 30.f) * step) > 0);
        atlas_reset();
        memset(redraw, 0, sizeof redraw);
        assert(atlas_update(redraw, view));
        for (int i = cx - 60; i < cx + 60; i++)
            for (int j = cz - 36; j < cz + 36; j++) {
                assert(pixel(redraw, i, j) == pixel(scroll, i, j));
                assert((pixel(redraw, i, j) & 255) == 255);
            }
    }
}
int main(void) {
    for (int hz = 15; hz <= 60; hz *= 2)
        for (int line = 0; line < TRAIL_COUNT; line++)
            follow(line, hz, 0);
    // Long descents where the cabin road starts over 100 m above the lake.
    for (int i = -3; i <= 3; i++)
        if (i) follow(MARBLE_PASS, 30, i);
    world_init(71, true);
    for (int s = 2; s <= 16; s *= 2) {
        moving_map(-120, 110, s);
        moving_map(9999000, -9999000, s);
    }
    world_free();
    puts("Guided approaches and 320 map pans, jumps and redraws passed");
}
