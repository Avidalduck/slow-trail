#include "drive.h"
#include "world.h"
#include <math.h>
#include <assert.h>
#include <stdio.h>
/* Uphill throttle, steering, brakes and winch cannot steer a falling car. */
static void freefall(void) {
    Truck t = {0};
    park(&t, 0, 0, 0);
    t.speed = 7;
    t.y += 21;
    t.airborne = true; /* Start aloft, with no tyre impulse on the first tick. */
    drive_step(&t, (Controls){0}, 1.f / 60);
    assert(t.airborne);
    float z = t.z, y = t.y, v = t.heave;
    Truck b = t;
    for (int i = 0; i < 60; i++) {
        drive_step(&t, (Controls){.steer = 1, .brake = true, .winch = true}, 1.f / 60);
        drive_step(&b, (Controls){.throttle = 1}, 1.f / 60);
        assert(t.airborne && !t.winching && t.speed == b.speed && t.yaw == 0);
        assert(t.y == b.y && t.z == b.z);
        for (int j = 0; j < 4; j++)
            assert(t.load[j] == 0);
    }
    assert(fabsf(t.z - z - 7) < .001f && fabsf(t.y - y - v + 4.905f) < .10f);
    assert(t.spring[0] > .25f);
}
static void drop(float x, float z, float yaw, int hz, bool cliff) {
    world_warm(x, z);
    Truck t = {.lights = true};
    park(&t, x, z, yaw);
    float h = t.y, max_air = 0, max_roll = 0, tumble = 0;
    for (int frame = 0; frame < 10 * hz; frame++) {
        world_update(t.x, t.z);
        float last = t.distance;
        drive_step(&t, (Controls){.throttle = 1}, 1.f / hz);
        assert(isfinite(t.x + t.y + t.z + t.pitch + t.roll + t.speed));
        max_air = fmaxf(max_air, t.y - world_height(t.x, t.z));
        max_roll = fmaxf(max_roll, fabsf(t.roll));
        if (t.tipped) tumble += t.distance - last;
    }
    assert(h - t.y > 20 && tumble > 10);
    if (cliff)
        assert(max_air > 5);
    else
        assert(max_roll > 1.8f);
    float distance = t.distance;
    recover(&t);
    assert(t.lights && !t.tipped && !t.airborne && t.distance == distance && t.speed == 0 &&
           t.slide == 0);
    assert(nearest_trail(t.x, t.z).x == t.x);
    for (int f = 0; f < hz; f++)
        drive_step(&t, (Controls){.throttle = 1}, 1.f / hz);
    assert(t.distance > distance + .5f && !t.tipped);
}
int main(void) {
    world_init(71, true);
    world_warm(0, 0);
    freefall();
    for (int n = 1; n <= 3; n++) {
        drop(-861, -280, 1.963495f, 60 / n, true);
        drop(-566, 1598, -2.748893f, 60 / n, false);
    }
    world_free();
    puts("Airborne momentum, gravity, cliff exit, side roll and X recovery passed");
}
