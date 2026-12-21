#include "controls.h"
#include "world.h"
#include "rally.h"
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
    Truck b = t, coast = t;
    coast.drag = true;
    for (int i = 0; i < 60; i++) {
        drive_step(&t, (Controls){.steer = 1, .brake = true, .winch = true}, 1.f / 60);
        drive_step(&b, (Controls){.throttle = 1}, 1.f / 60);
        drive_step(&coast, (Controls){0}, 1.f / 60);
        assert(coast.speed == b.speed && !coast.brake && coast.z == b.z && coast.y == b.y);
        assert(t.airborne && !t.winching && t.speed == b.speed && t.yaw == 0);
        assert(t.y == b.y && t.z == b.z);
        for (int j = 0; j < 4; j++)
            assert(t.load[j] == 0);
    }
    assert(fabsf(t.z - z - 7) < .001f && fabsf(t.y - y - v + 4.905f) < .10f);
    assert(t.spring[0] > .25f);
}
/* A pitch flip plus a roll flip lands wheels down, facing backwards.
 * Hold B through touchdown, then try each pedal from the same stop. */
static void backwards_landing(int hz) {
    const float pi = 3.14159265f, dt = 1.f / hz;
    for (int sign = -1; sign <= 1; sign += 2) {
        Truck t = {.low = true};
        park(&t, 0, 0, 0);
        t.tipped = t.airborne = true;
        t.speed = .8f;
        t.heave = -3;
        t.y += .75f;
        t.pitch = remainderf(t.pitch + pi, 2 * pi);
        t.roll = sign * (pi - .04f);
        DriveModes mode = {0};
        for (int f = 0; f < 2 * hz; f++) {
            DrivePad b = {.b = true, .b_pressed = !f};
            assert(drive_step(&t, drive_controls(&mode, b, &t, false, dt), dt) == NORMAL);
        }
        assert(!t.tipped && !t.airborne && t.grip > .85f && t.speed == 0);
        assert(cosf(t.yaw) < -.999f && fabsf(t.pitch) < .3f && fabsf(t.roll) < .1f);
        for (int dir = -1; dir <= 1; dir += 2) {
            Truck u = t;
            DriveModes controls = mode;
            for (int f = 0; f < hz; f++) {
                DrivePad p = {
                    .a = f > 0 && dir == 1, .b = f > 0 && dir == -1, .b_pressed = f == 1 && dir == -1};
                drive_step(&u, drive_controls(&controls, p, &u, false, dt), dt);
            }
            assert(dir * (t.z - u.z) > 1 && dir * u.speed > 1);
        }
    }
}

/* Measure the actual lower edge of each wheel after integrating a hard
 * fall. Waiting a tick to test the springs can sink a tyre 30 cm here. */
static void brake_touchdown(int hz) {
    for (int v = 10; v <= 40; v += 5) {
        Truck t = {0};
        park(&t, 0, 0, 0);
        t.airborne = true;
        t.y += 2;
        t.heave = -v;
        for (int i = 0; i < 4; i++)
            t.spring[i] = .265f;
        for (int f = 0; f < 2 * hz; f++) {
            drive_step(&t, (Controls){.brake = true}, 1.f / hz);
            float cp = cosf(t.pitch), sp = sinf(t.pitch), cr = cosf(t.roll), sr = sinf(t.roll);
            for (int i = 0; i < 4; i++) {
                float dy = .4f - TRUCK_PIVOT - t.spring[i], left = i % 2 ? -.84f : .84f,
                      nose = i < 2 ? 1.06f : -1.06f;
                float x = t.x + left * cr - (dy * cp + nose * sp) * sr, z = t.z + nose * cp - dy * sp;
                float y = t.y + TRUCK_PIVOT + left * sr + (dy * cp + nose * sp) * cr;
                assert(world_height(x, z) + .42f - y < .06f);
            }
        }
        assert(t.grip > .9f && t.speed == 0 && !t.tipped && !t.airborne);
    }
}

/* Land on one corner at a time. Only that tyre can supply traction. */
static void four_wheel_drive(void) {
    for (int i = 0; i < 4; i++) {
        Truck t = {.low = true};
        park(&t, 0, 0, 0);
        t.airborne = true;
        t.y += .24f;
        t.pitch += i < 2 ? -.19f : .19f;
        t.roll += i % 2 ? .19f : -.19f;
        drive_step(&t, (Controls){0}, 1.f / 60);
        for (int j = 0; j < 4; j++)
            assert((t.load[j] > 0) == (i == j));
        assert(t.grip > .2f && t.grip < .4f);
        Truck reverse = t;
        drive_step(&t, (Controls){.throttle = 1}, 1.f / 60);
        drive_step(&reverse, (Controls){.throttle = -1}, 1.f / 60);
        assert(t.speed > .03f && reverse.speed < -.03f);
    }
}
static void exit_obstacle(void) {
    float x, z;
    world_home(&x, &z);
    Truck t = {.low = true};
    park(&t, x, z, 0);
    assert(world_obstacle(x, z));
    for (int f = 0; f < 60; f++)
        drive_step(&t, (Controls){.throttle = 1}, 1.f / 60);
    assert(!world_obstacle(t.x, t.z) && t.z > z + 3);
}
/* Stop a rollback on a cambered slope, then release each way. */
static void drag_hold(int hz) {
    float dt = 1.f / hz;
    world_warm(-151, 710);
    Truck t = {.drag = true};
    park(&t, -151.2f, 710, -1.57079633f);
    assert(t.grade > .4f && t.bank > .1f);
    t.speed = -1;
    t.slide = .2f;
    drive_step(&t, (Controls){0}, dt);
    assert(t.brake && t.speed < 0 && t.speed > -1);
    for (int i = 0; i < hz; i++)
        drive_step(&t, (Controls){0}, dt);
    assert(t.speed == 0 && t.slide == 0 && t.brake);
    Truck stopped = t;
    for (int i = 0; i < 3 * hz; i++)
        drive_step(&t, (Controls){0}, dt);
    assert(t.x == stopped.x && t.z == stopped.z && t.distance == stopped.distance);
    Truck coasting = t, towed = t;
    coasting.drag = false;
    towed.towed = true;
    for (int i = 0; i < hz; i++) {
        drive_step(&coasting, (Controls){0}, dt);
        drive_step(&towed, (Controls){0}, dt);
        assert(towed.speed == coasting.speed && !towed.brake);
    }
    assert(coasting.speed < -.6f);
    for (int mode = 0; mode < 3; mode++) {
        Truck u = mode == 2 ? towed : t;
        u.towed = false;
        DriveModes m = {0};
        for (int i = 0; i < hz; i++) {
            DrivePad p = {.a = mode != 0, .b = mode == 0, .b_pressed = !i && mode == 0};
            drive_step(&u, drive_controls(&m, p, &u, false, dt), dt);
        }
        assert(!u.brake && (mode ? u.speed > 1 : u.speed < -1));
    }
    /* A steep face can exceed engine torque but still be parked on. */
    park(&t, -189.2f, 710, -1.57079633f);
    assert(t.grade > .9f && t.bank < -.2f);
    for (int i = 0; i < 2 * hz; i++)
        drive_step(&t, (Controls){0}, dt);
    assert(t.speed == 0 && t.slide == 0 && t.brake && t.x == -189.2f && t.z == 710);
}

static void river_crossing(int hz) {
    float x = world_river_x(0), dt = 1.f / hz;
    world_warm(x, 0);
    for (int dir = -1; dir <= 1; dir += 2) {
        Truck t = {.drag = true, .low = dir < 0};
        park(&t, x - 31 * dir, 0, 1.57079633f);
        assert(!t.floating && t.depth == 0);
        int floating = 0, deep = 0;
        for (int i = 0; i < 40 * hz && (t.x - x) * dir < 27; i++) {
            assert(drive_step(&t, (Controls){.throttle = dir}, dt) == NORMAL);
            assert(!t.tipped && t.y > -.9f);
            if (t.floating) {
                assert(!t.airborne && !t.brake);
                floating++;
            }
            if (fabsf(t.x - x) < 2) {
                assert(t.floating && t.grip == 0 && fabsf(t.y + .6f) < .06f);
                assert(fabsf(t.speed - (dir > 0 ? 2.2f : -1.5f)) < .1f);
                deep++;
            }
        }
        assert(deep > hz && floating > 8 * hz && !t.floating && t.depth == 0 && (t.x - x) * dir >= 27);
    }
    Truck t = {.drag = true};
    park(&t, x, 0, 0);
    assert(t.floating);
    DriveModes mode = {0};
    for (int i = 0; i < hz; i++) {
        DrivePad p = {.a = true, .circle_x = 156};
        drive_step(&t, drive_controls(&mode, p, &t, false, dt), dt);
    }
    assert(t.yaw < -.1f && t.speed > 1 && t.floating);
    for (int i = 0; i < hz; i++) {
        DrivePad p = {.b = true, .b_pressed = !i};
        drive_step(&t, drive_controls(&mode, p, &t, false, dt), dt);
    }
    assert(t.speed == 0 && t.brake);
    drive_step(&t, drive_controls(&mode, (DrivePad){0}, &t, false, dt), dt);
    float yaw = t.yaw;
    for (int i = 0; i < hz; i++) {
        DrivePad p = {.b = true, .b_pressed = !i, .circle_x = 156};
        drive_step(&t, drive_controls(&mode, p, &t, false, dt), dt);
    }
    assert(t.yaw > yaw + .1f && t.speed < -1 && t.floating);
}
static void drop(float x, float z, float yaw, int hz, bool cliff) {
    world_warm(x, z);
    Truck t = {.lights = true, .drag = true};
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
    float distance = t.distance, wreck_x = t.x, wreck_z = t.z, heading = t.yaw;
    assert(right_truck(&t, 0, NULL, NULL));
    assert(t.drag && t.lights && !t.tipped && !t.airborne && t.distance == distance && t.speed == 0 &&
           t.slide == 0);
    assert(t.yaw == heading && hypotf(t.x - wreck_x, t.z - wreck_z) <= 5.01f);
    if (cliff) assert(fabsf(nearest_trail(t.x, t.z).x - t.x) > 100);
    for (int f = 0; f < hz; f++)
        drive_step(&t, (Controls){.throttle = 1}, 1.f / hz);
    assert(t.distance > distance + .5f && !t.tipped && !t.recovery_brake);
}
int main(void) {
    world_init(71, true);
    world_warm(0, 0);
    freefall();
    four_wheel_drive();
    exit_obstacle();
    for (int n = 1; n <= 3; n++) {
        world_warm(0, 0);
        backwards_landing(60 / n);
        brake_touchdown(60 / n);
        drag_hold(60 / n);
        river_crossing(60 / n);
        drop(-861, -280, 1.963495f, 60 / n, true);
        drop(-566, 1598, -2.748893f, 60 / n, false);
    }
    world_free();
    puts("Gravity, 4WD, landings, drag brake, river crossing, obstacle escape, rollover and X passed");
}
