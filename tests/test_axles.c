/* Repeat the same inputs on seeded terrain, using the production suspension.
 * No injected tyre loads, force coefficients, or motion. */
#include "drive.h"
#include "rig.h"
#include "surface.h"
#include "world.h"
#include "rally.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

static const float dt = 1.f / 60;

static void run(Truck *t, Controls input, int frames) {
    for (int f = 0; f < frames; f++) {
        assert(drive_step(t, input, dt) == NORMAL);
        assert(!t->tipped && isfinite(t->speed));
        for (int i = 0; i < 4; i++) {
            assert(t->slip[i] >= 0 && t->slip[i] <= 1);
            assert(isfinite(t->torque[i] + t->phase[i]));
        }
    }
}

/* Balance diagonally across the shoulder of the valley boulder. The front
 * left and rear right are hanging, the opposite pair carry the truck. */
static void cross_axle(void) {
    world_warm(56.1f, 32.8f);
    Truck t = {.low = true};
    park(&t, 56.1f, 32.8f, 0);
    run(&t, (Controls){.brake = true}, 90);
    assert(t.load[0] == 0 && t.load[3] == 0 && t.load[1] > 1.5f && t.load[2] > 1.5f);
    for (int dir = -1; dir <= 1; dir += 2) {
        Truck u[3];
        for (int j = 0; j < 3; j++) {
            u[j] = t;
            u[j].locks = j;
            run(&u[j], (Controls){.throttle = dir * .28f}, 1);
            assert(u[j].torque[0] == 0 && u[j].torque[3] == 0);
            assert(u[j].torque[1] * dir > 0 && u[j].torque[2] * dir > 0);
            if (j) assert((u[j].speed - u[j - 1].speed) * dir > .02f);
        }
        assert(u[0].slip[0] > u[0].slip[1] && u[0].slip[3] > u[0].slip[2]);
        assert(u[1].phase[2] == u[1].phase[3] && u[1].phase[0] != u[1].phase[1]);
        assert(u[2].phase[0] == u[2].phase[1] && u[2].phase[2] == u[2].phase[3]);
        assert(u[1].torque[1] == u[0].torque[1] && u[1].torque[2] == u[2].torque[2]);
        assert(dir * u[1].torque[2] > dir * u[0].torque[2] * 1.5f);
        assert(dir * u[2].torque[1] > dir * u[1].torque[1] * 1.5f);
        printf("Cross-axle launch (%+d) speeds %.3f / %.3f / %.3f m/s\n", dir, u[0].speed, u[1].speed,
               u[2].speed);
    }
}

static Truck launch(float x, float z, Truck t) {
    t.low = true;
    park(&t, x, z, 0);
    run(&t, (Controls){.throttle = 1}, 15);
    return t;
}

static void surfaces(void) {
    /* The old sand sample is now the bed of the viaduct lake. */
    const float x[] = {-90, 122}, z[] = {-8, -12};
    for (int i = 0; i < 2; i++) {
        world_warm(x[i], z[i]);
        Truck dry = launch(x[i], z[i], (Truck){0});
        Truck wet = launch(x[i], z[i], (Truck){.wetness = 1});
        Truck tread = launch(x[i], z[i], (Truck){.kit = KIT_TYRES});
        assert(dry.surface == (i ? SURF_SAND : SURF_MUD));
        assert(wet.speed < dry.speed && tread.speed > dry.speed);
        assert(wet.slip[0] > dry.slip[0] && tread.slip[0] < dry.slip[0]);
    }
    world_warm(0, 0);
    Truck dry = launch(0, 0, (Truck){0});
    Truck snow = launch(0, 0, (Truck){.snow = 1});
    assert(snow.surface == SURF_SNOW && snow.speed < dry.speed && snow.slip[0] > dry.slip[0]);
    /* One tyre on the verge, the other on the packed track. */
    Truck split = {.low = true};
    park(&split, -2, -6, 0);
    assert(split.friction[0] > split.friction[1] + .3f);
    run(&split, (Controls){.throttle = 1}, 1);
    assert(split.torque[0] > split.torque[1] && split.slip[0] < split.slip[1]);
    run(&split, (Controls){.brake = true}, 1);
    for (int i = 0; i < 4; i++)
        assert(split.torque[i] == 0);
}

static Truck turn(Truck t) {
    park(&t, 0, 0, 0);
    run(&t, (Controls){.throttle = 1}, 10);
    run(&t, (Controls){.throttle = 1, .steer = 1}, 50);
    return t;
}

static void steering(void) {
    Truck d = turn((Truck){0}), rear = turn((Truck){.locks = 1}), both = turn((Truck){.locks = 2});
    assert(d.yaw < rear.yaw && rear.yaw < both.yaw && both.yaw < 0);
    assert(d.speed > rear.speed && rear.speed > both.speed);
    assert(d.phase[0] > d.phase[1] && d.phase[2] > d.phase[3]);
    assert(rear.phase[0] > rear.phase[1] && rear.phase[2] == rear.phase[3]);
    assert(both.phase[0] == both.phase[1] && both.phase[2] == both.phase[3]);
    Truck scout = turn((Truck){.rig = RIG_SCOUT}), pickup = turn((Truck){.rig = RIG_PICKUP});
    assert(scout.speed > d.speed && d.speed > pickup.speed);
    assert(scout.yaw < d.yaw && d.yaw < pickup.yaw);
    assert(turn((Truck){.kit = KIT_CARGO}).speed < d.speed);
    printf("One-second turn angles %.3f / %.3f / %.3f radians\n", d.yaw, rear.yaw, both.yaw);
}

static void outfitting(void) {
    Truck plain = {0};
    unsigned kit = KIT_LIFT | KIT_TYRES | KIT_RACK | KIT_CARGO;
    Truck t = {.kit = kit, .locks = 1, .rig = RIG_PICKUP, .wetness = .4f, .snow = .2f};
    park(&plain, 0, 0, 0);
    park(&t, 0, 0, 0);
    assert(fabsf(t.y - plain.y - .165f) < .004f);
    run(&t, (Controls){.throttle = 1, .steer = 1}, 30);
    assert(right_truck(&t, 0, NULL, NULL));
    assert(t.kit == kit && t.rig == RIG_PICKUP && t.locks == 1 && t.wetness == .4f && t.snow == .2f);
    for (int i = 0; i < 4; i++)
        assert(t.torque[i] == 0 && t.phase[i] == 0 && t.slip[i] == 0);
}

int main(void) {
    world_init(71, true);
    cross_axle();
    surfaces();
    steering();
    outfitting();
    world_free();
    puts("Differentials, loaded tyre torque, weather, turning scrub and rig setup passed");
}
