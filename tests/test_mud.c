/* The seed 71 riverbank has a deep uphill patch, a small stone just
 * downstream and a clear escape toward the water. Use production inputs. */
#include "controls.h"
#include "rig.h"
#include "surface.h"
#include "world.h"
#include "rally.h"
#include <assert.h>
#include <stdio.h>

static float mean(const float a[4]) {
    return .25f * (a[0] + a[1] + a[2] + a[3]);
}

static void run(Truck *t, Controls pad, int frames, int fps) {
    for (int f = 0; f < frames; f++) {
        assert(drive_step(t, pad, 1.f / fps) == NORMAL);
        assert(!t->tipped && isfinite(t->y + t->speed + t->slide));
        for (int i = 0; i < 4; i++) {
            assert(t->mud[i] >= 0 && t->mud[i] <= 1);
            assert(t->sink[i] >= 0 && t->sink[i] <= .26f);
            if (t->load[i] == 0) assert(t->mud[i] == 0);
            if (t->tyre_lift[i] > .02f) assert(t->mud[i] == 0 && t->sink[i] == 0);
        }
    }
}

static void bank(int fps) {
    Controls gas = {.throttle = 1}, brake = {.brake = true};
    Truck idle = {.wetness = 1};
    park(&idle, 62, 260, 0);
    assert(idle.surface == SURF_MUD && mean(idle.mud) > .8f);
    Truck stuck = idle, rolling = idle;
    run(&idle, brake, 3 * fps, fps);
    assert(idle.coat == 0 && idle.grime == 0 && mean(idle.sink) > .05f);
    run(&stuck, gas, 3 * fps, fps);
    assert(stuck.speed == 0 && stuck.z < 261 && mean(stuck.slip) > .45f);
    assert(mean(stuck.sink) > mean(idle.sink) + .1f);
    assert(stuck.y - world_height(stuck.x, stuck.z) < idle.y - world_height(idle.x, idle.z) - .1f);
    assert(mean(stuck.friction) < mean(idle.friction) && stuck.resistance > idle.resistance + 1);
    assert(stuck.coat == 1 && stuck.grime > .9f);
    /* A damp bank stays passable in low at full power. In a heavy
     * storm the same line calls for less wheelspin. */
    Truck low = {.low = true, .wetness = .6f};
    park(&low, 62, 260, 0);
    run(&low, gas, 4 * fps, fps);
    assert(low.z > 265 && low.speed > 1 && mean(low.sink) > .08f);
    low.wetness = 1;
    park(&low, 62, 260, 0);
    run(&low, gas, 4 * fps, fps);
    assert(low.z < 262 && low.speed == 0 && mean(low.sink) > .15f);
    /* Enter with momentum, or launch from the very same spot on the
     * larger tyres. Measure uphill displacement to exclude sideslip. */
    rolling.speed = 4;
    Truck tread = {.wetness = 1, .kit = KIT_TYRES};
    park(&tread, 62, 260, 0);
    run(&rolling, gas, 3 * fps, fps);
    run(&tread, gas, 3 * fps, fps);
    assert(rolling.z > 270 && mean(rolling.sink) < .12f);
    assert(tread.z > 270 && mean(tread.sink) < mean(rolling.sink));

    /* Let the wheels stop spinning and feed in crawl without resetting. */
    Truck escape = stuck, reverse = stuck, cable = stuck;
    DriveModes mode = {0};
    select_range(&mode, &escape, -1);
    run(&escape, brake, 2 * fps, fps);
    DrivePad pad = {.a = true, .crawl_pressed = true};
    Controls slow = drive_controls(&mode, pad, &escape, false, 1.f / fps);
    assert(mode.crawl && slow.throttle > 0);
    run(&escape, slow, 6 * fps, fps);
    assert(escape.z > stuck.z + 5 && escape.speed > 1 && mean(escape.sink) < .1f);
    reverse.low = true;
    run(&reverse, (Controls){.throttle = -1}, 2 * fps, fps);
    assert(reverse.z < stuck.z - 2 && reverse.speed < -2);
    run(&cable, (Controls){.winch = true}, fps, fps);
    assert(cable.winching && hypotf(cable.x - stuck.x, cable.z - stuck.z) > 1);
    float dug = mean(stuck.sink), gained = escape.z - stuck.z;
    float x = stuck.x, z = stuck.z;
    assert(right_truck(&stuck, 0, NULL, NULL));
    assert(stuck.x == x && stuck.z == z && mean(stuck.mud) > 0 && stuck.grime > .9f);
    assert(mean(stuck.sink) < dug);
    printf("%d Hz bank, %.1f cm bogged, %.1f m crawl recovery, %.1f m rolling, %.1f m on mud tyres\n",
           fps, 100 * dug, gained, rolling.z - idle.z, tread.z - idle.z);
}

static void transition(void) {
    /* One front corner on a stone above the same mud as its axle mate. */
    Truck t = {.low = true, .wetness = 1};
    park(&t, 62, 254, 0);
    run(&t, (Controls){.brake = true}, 60, 60);
    assert(t.load[1] > 0 && t.tyre_lift[1] > .02f && t.sink[1] == 0);
    assert(t.mud[0] > .7f && t.sink[0] > .02f);
    /* Drive out of the bog onto the sand, then wash off in the river. */
    park(&t, 68, 262, 1.57079633f);
    Controls gas = {.throttle = 1};
    run(&t, gas, 30, 30);
    assert(t.coat == 1 && t.grime > .5f && mean(t.sink) > .03f);
    run(&t, gas, 30, 30);
    assert(t.surface == SURF_SAND && mean(t.sink) == 0 && mean(t.mud) == 0);
    run(&t, gas, 90, 30);
    assert(t.floating && !t.coat && t.grime == 0 && mean(t.sink) == 0);
    /* Ordinary mud at the verge of the packed road by spawn. */
    world_warm(0, 0);
    park(&t, -2, -6, 0);
    run(&t, gas, 60, 60);
    assert(t.sink[0] == 0 && t.sink[2] == 0 && t.sink[1] > .01f && t.sink[3] > .01f);
    run(&t, gas, 120, 60);
    assert(mean(t.mud) == 0 && mean(t.sink) == 0);
}

int main(void) {
    world_init(71, true);
    /* X leaves the truck on this same patch of mud. */
    for (int fps = 15; fps <= 60; fps *= 2) {
        world_warm(62, 260);
        bank(fps);
    }
    world_warm(62, 260);
    transition();
    world_free();
    return 0;
}
