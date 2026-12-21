#include "controls.h"
#include <assert.h>
#include <stdio.h>

static Controls sample(DriveModes *m, DrivePad p, float speed) {
    return drive_controls(m, p, &(Truck){.speed = speed}, false, 1.f / 60);
}

static void steering(void) {
    DriveModes m = {0};
    float prev = -1;
    for (int x = -200; x <= 200; x++) {
        Controls coast = sample(&m, (DrivePad){.circle_x = x}, 0);
        Controls gas = sample(&m, (DrivePad){.circle_x = x, .a = true}, 3);
        assert(!coast.throttle && !coast.brake && !coast.winch);
        assert(gas.throttle == 1 && !gas.brake && gas.steer == coast.steer);
        assert(coast.steer >= prev && coast.steer <= 1);
        assert(coast.steer == -pad_axis(-x, 0));
        assert(pad_axis(x, -1) == -1 && pad_axis(x, 1) == 1);
        prev = coast.steer;
    }
    assert(pad_axis(18, 0) == 0 && pad_axis(19, 0) > 0);
    assert(pad_axis(156, 0) == 1);
}

static void pedals(void) {
    DriveModes m = {0};
    DrivePad press = {.b = true, .b_pressed = true}, hold = {.b = true};
    DrivePad gas = {.a = true};
    assert(sample(&m, press, .01f).brake);
    assert(sample(&m, hold, 0).brake);
    for (int speed = -5; speed <= 18; ++speed) {
        if (!speed) continue;
        assert(sample(&m, press, speed).brake);
        for (int i = 0; i < 120; ++i) {
            Controls c = sample(&m, hold, 0);
            assert(c.brake && !c.throttle && !c.winch);
        }
        assert(!sample(&m, (DrivePad){0}, 0).brake);
        assert(sample(&m, press, 0).throttle == -1);
        assert(sample(&m, hold, -4).throttle == -1);
        assert(sample(&m, gas, -1).brake);
        assert(sample(&m, gas, 0).throttle == 1);
    }
    assert(sample(&m, (DrivePad){.y = true}, 0).winch);
    assert(sample(&m, (DrivePad){.a = true, .b = true, .b_pressed = true}, 0).brake);
    assert(sample(&m, hold, 0).brake);
    /* A little rollback on a hill after releasing the brake must not
     * make it impossible to select reverse. */
    Truck stopped = {.brake = true};
    drive_controls(&m, (DrivePad){0}, &stopped, false, .05f);
    assert(sample(&m, press, -.3f).throttle == -1);
    drive_controls(&m, (DrivePad){0}, &stopped, false, .05f);
    for (int i = 0; i < 30; i++)
        sample(&m, (DrivePad){0}, -.3f);
    assert(sample(&m, press, -.3f).brake);
    /* Pressing B to fight the rope must not put a stopped truck into reverse. */
    press.under_tow = true;
    assert(sample(&m, press, 0).brake && !m.reverse);
    assert(sample(&m, hold, 0).brake);
    press.under_tow = false;
    assert(sample(&m, press, 0).throttle == -1);
}

static void camera(void) {
    assert(!pad_lift(156, 40) && !pad_lift(-156, -40));
    assert(pad_lift(0, 156) == 1 && pad_lift(0, -156) == -1);
    assert(pad_lift(105, 105) > 0 && pad_lift(105, 105) == -pad_lift(-105, -105));
    int left = camera_pair(true, false), right = camera_pair(false, true);
    assert(left == -1 && right == 1 && !camera_pair(true, true));
    assert(camera_zoom(2, left, 0, .1f) < 2 && camera_zoom(2, right, 0, .1f) > 2);
    assert(boom_angle(0, pad_axis(156, 0)) > 0 && boom_angle(0, pad_axis(-156, 0)) < 0);
    for (int step = -80; step <= 90; step++) {
        float angle = boom_angle(0, step * .0174533f);
        float span, height;
        orbit_boom(8, 2, angle, &span, &height);
        assert(span > 1.5f && fabsf(span * span + height * height - 68) < .001f);
        assert(fabsf(atan2f(height, span) - angle) < .0001f);
    }
    assert(camera_axis(156, 0, 0) == 1 && camera_axis(0, -156, 0) == -1);
    assert(camera_axis(75, 40, 0) == pad_axis(75, 0));
    assert(camera_axis(0, 0, 1) == 1);
    assert(camera_zoom(2, 1, 0, .1f) == camera_zoom(2, 0, 1, .1f));
    assert(camera_zoom(2, -1, -1, .1f) == camera_zoom(2, 0, -1, .1f));
    assert(camera_zoom(2, -1, 1, .1f) == 2);
    assert(camera_zoom(4, 0, 1, .1f) == 4 && camera_zoom(1, -1, 0, .1f) == 1);
    for (int hz = 20; hz <= 60; hz += 10) {
        float pitch = -.86f;
        for (int i = 0; i < 3 * hz; ++i)
            pitch = aim_pitch(pitch, .96f / hz);
        assert(fabsf(pitch * 57.29578f - 80) < .001f && cosf(pitch) > .17f);
        assert(aim_pitch(pitch, 0) == pitch);
        assert(aim_pitch(pitch, -.01f) < pitch);
        for (int i = 0; i < 3 * hz; ++i)
            pitch = aim_pitch(pitch, -1.52f / hz);
        assert(pitch == -.86f);
    }
}

static void cabin(void) {
    DriveModes m = {0};
    Truck t = {0};
    DrivePad p = {.b = true, .b_pressed = true};
    assert(drive_controls(&m, p, &t, true, .05f).brake);
    p.b_pressed = false;
    assert(drive_controls(&m, p, &t, true, .05f).brake);
    p.a = true;
    assert(drive_controls(&m, p, &t, true, .05f).brake);
    p.a = false;
    for (int i = 0; i < 20; i++)
        assert(drive_controls(&m, p, &t, true, .05f).brake);
    p.b_pressed = true;
    assert(drive_controls(&m, p, &t, true, .05f).brake);
    p.b_pressed = false;
    for (int i = 0; i < 10; i++)
        drive_controls(&m, p, &t, true, .05f);
    assert(drive_controls(&m, p, &t, true, .05f).throttle == -1);
}

static void crawl(void) {
    DriveModes m = {0};
    Truck t = {.low = true};
    for (int i = 0; i < 3; ++i) {
        select_range(&m, &t, 1);
        assert(!t.low && !m.crawl);
    }
    select_range(&m, &t, 0);
    assert(!t.low);
    select_range(&m, &t, -1);
    m.crawl = true;
    select_range(&m, &t, -1);
    assert(t.low && !m.crawl);
    for (int dir = 1; dir >= -1; dir -= 2) {
        drag_switch(&t, dir);
        drag_switch(&t, dir);
        drag_switch(&t, 0);
        assert(t.drag == (dir == 1) && t.low);
    }
    DrivePad toggle = {.crawl_pressed = true}, gas = {.a = true, .circle_x = 156};
    assert(drive_controls(&m, toggle, &t, true, .03f).throttle == 0);
    Controls c = drive_controls(&m, gas, &t, true, .03f);
    assert(c.steer == 1 && c.throttle == .28f);
    /* Gravity after a crest can make velocity negative for one step.
     * A must drive through that rollback, but still stop a fast reverse. */
    t.speed = -.38f;
    c = drive_controls(&m, gas, &t, false, .03f);
    assert(!c.brake && c.throttle == .28f);
    t.speed = -2;
    assert(drive_controls(&m, gas, &t, false, .03f).brake);
    t.speed = 0;
    drive_controls(&m, toggle, &t, true, .03f);
    assert(drive_controls(&m, gas, &t, true, .03f).throttle == 1);
    drive_controls(&m, toggle, &t, true, .03f);
    assert(m.crawl && sample(&m, gas, 0).throttle == 1 && !m.crawl);
    sample(&m, toggle, 0);
    assert(!m.crawl);
}

int main(void) {
    for (int y = -156; y <= 156; y++) {
        assert(camera_lift(0, y, 0, false) == camera_lift(0, 0, y, false));
        assert(camera_lift(0, y, 0, true) == -camera_lift(0, y, 0, false));
        assert(camera_lift(0, 0, y, true) == camera_lift(0, 0, y, false));
    }
    assert(camera_lift(150, 28, 0, true) == 0);
    assert(camera_lift(0, -145, 22, true) > .8f);
    steering();
    camera();
    pedals();
    cabin();
    crawl();
    puts("Steering, brake hold, reverse, winch, cabin rest and crawl passed");
    return 0;
}
