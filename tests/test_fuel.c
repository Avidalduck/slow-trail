#include "controls.h"
#include "account.h"
#include "station.h"
#include "convoy.h"
#include "rally.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct {
    Truck t;
    Convoy c;
    Meter m;
    DriveModes modes;
    Account a;
    float powered;
    int frame, fps;
} JourneyTest;
static int aim(const Truck *truck, float x, float z) {
    float dx = x - truck->x, dz = z - truck->z;
    float off = dx * cosf(truck->yaw) - dz * sinf(truck->yaw);
    float steer = -7.4f * off / fmaxf(1, dx * dx + dz * dz);
    if (fabsf(steer) < .01f) return 0;
    int axis = 18 + (int)roundf(fminf(fabsf(steer), 1) * 138);
    return steer > 0 ? axis : -axis;
}
static int follow(const Truck *truck) {
    TrailPoint p = world_trail(truck->z);
    float scale = 1 / hypotf(p.dx_dz, 1), ahead = 5 + .15f * truck->speed;
    float z = truck->z + scale * ((truck->x - p.x) * scale * p.dx_dz + ahead);
    return aim(truck, world_trail(z).x, z);
}
static void tick(JourneyTest *j, bool accelerate, bool brake, int axis) {
    Truck *t = &j->t;
    float dt = 1.f / j->fps;
    float ax = t->x, az = t->z, cx, cz;
    const NetPose *empty[5] = {0};
    if (j->frame % 2 == 0) world_update(ax, az);
    bool cabin = world_touch_cabin(ax, az, 13, &cx, &cz);
    Controls c = drive_controls(&j->modes, (DrivePad){.circle_x = axis, .a = accelerate, .b = brake}, t,
                                cabin, dt);
    fuel_limit(&j->a, &c);
    if (!j->a.tank && brake) c.brake = true;
    DriveResult r = convoy_step_group(&j->c, t, c, empty, 1, dt);
    if (!t->airborne && ((site_blocked(t->x, t->z) && !site_blocked(ax, az)) ||
                         (world_canyon_blocked(t->x, t->z) && !world_canyon_blocked(ax, az)))) {
        t->x = ax;
        t->z = az;
        t->speed = t->slide = 0;
        drive_ground(t);
    }
    float d = hypotf(t->x - ax, t->z - az);
    if (c.throttle && !t->airborne && !t->towed) j->powered += d;
    (void)burn(&j->a, &j->m, t, d, c.throttle, dt);
    j->frame++;
    if (!account_valid(&j->a) || r != NORMAL || t->tipped || world_clipped()) {
        fprintf(stderr, "fail %d: status %d tipped %d clip %d seed %u z %.2f x %.2f\n", j->fps, r,
                t->tipped, world_clipped(), world_seed(), t->z, t->x);
        exit(1);
    }
}
static JourneyTest init(int w, int seed, int rig, int fps, bool low) {
    biome_set(w);
    world_init(seed, true);
    float z = 24, x = world_trail(z).x;
    world_warm(x, z);
    JourneyTest j = {.fps = fps, .t = {.rig = rig, .drag = true, .low = low}, .a = START_ACCOUNT};
    park(&j.t, x, z, atanf(world_trail(z).dx_dz));
    assert(parked(&j.t) && at_station(&j.t));
    return j;
}
static void delivery(int w, int seed, int rig, int fps) {
    JourneyTest j = init(w, seed, rig, fps, true);
    assert(!service(&j.a, BUY_CAN, 0, true, true).error);
    assert(!service(&j.a, FILL_CANS, 0, true, true).error);
    assert(!service(&j.a, START_RUN, 0, true, true).error);
    assert(j.a.cash == 70 && j.a.destination == 1 && j.a.reserve == 1000);
    Site next = station_at(j.a.destination);
    bool brake = false;
    int axis = 0;
    while (j.frame < 240 * fps) {
        if (!(j.frame % (fps / 10))) axis = follow(&j.t);
        if (j.t.z > next.z - 1.5f) brake = true;
        tick(&j, !brake, brake, axis);
        if (brake && parked(&j.t)) break;
    }
    if (!at_station(&j.t) || !j.a.tank || !parked(&j.t)) {
        fprintf(stderr, "failed %d hz seed %d w %d at z %.2f x %.2f vs %.2f %.2f y %.2f %.2f\n", fps,
                seed, w, j.t.z, j.t.x, next.z, next.x, j.t.y, world_height(next.x, next.z));
        exit(2);
    }
    assert(j.a.haul == 450);
    assert(!service(&j.a, DROP_OFF, j.a.destination, true, true).error);
    assert(service(&j.a, DROP_OFF, j.a.destination, true, true).error);
    assert(j.a.cash == 235 && j.a.reserve == 0 && !j.a.delivery);
    world_free();
}
static void dry(int w, int seed, int rig, int fps) {
    JourneyTest j = init(w, seed, rig, fps, true);
    int axis = 0;
    while (j.frame < 800 * fps && j.a.tank) {
        if (!(j.frame % (fps / 10))) axis = follow(&j.t);
        tick(&j, true, false, axis);
    }
    assert(!j.a.tank);
    for (int n = 0; n < 2 * fps; n++)
        tick(&j, true, false, 0);
    assert(parked(&j.t));
    assert(j.a.cash == 120u + (unsigned)(j.powered / 1000) * MILE_PAY);
    j.a.cash = 0;
    assert(!service(&j.a, CALL_OUT, 0, false, true).error && j.a.tank == 500 && !j.a.cash);
    assert(service(&j.a, CALL_OUT, 0, false, true).error);
    for (int n = 0; n < 2 * fps; n++)
        tick(&j, true, false, follow(&j.t));
    assert(j.t.speed > 1 && j.a.tank < 500);
    world_free();
}
static void stations(void) {
    // Cliff roads which used to leave the pump several storeys above the lane.
    const int cases[][3] = {
        {BIOME_PINE, 1136, 13}, {BIOME_FROST, 2840, -2}, {BIOME_PINE, 71, -11}, {BIOME_FROST, 5183, 13}};
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        biome_set(cases[i][0]);
        world_init(cases[i][1], true);
        Site p = station_at(cases[i][2]);
        world_warm(world_trail(p.z).x, p.z);
        assert(station_index(p.z) == cases[i][2] && world_obstacle(p.x, p.z));
        bool accessible = false;
        for (int j = -11; j <= 11; j++) {
            TrailPoint road = world_trail(p.z + j);
            Truck car = {0};
            park(&car, road.x, p.z + j, atanf(road.dx_dz));
            if (parked(&car) && at_station(&car) && resume_stable(&car, false)) accessible = true;
        }
        assert(accessible);
        world_free();
    }
}
static void home(void) {
    const NetPose *empty[NET_PLAYERS + 1] = {0};
    for (int w = 0; w < 3; w++) {
        biome_set(w);
        // These Pine seeds previously generated trees inside the pumps.
        for (int i = 0; i < 2; i++) {
            world_init(i ? 142 : 355, true);
            Site p = station_at(i);
            world_warm(p.x, p.z);
            float x, z;
            if (world_nearest_tree(p.x, p.z, 3.2f, &x, &z))
                assert(fabsf(x - p.x - .55f) >= 2.42f || fabsf(z - p.z) >= 2.79f);
            for (int slot = 0; slot <= NET_PLAYERS; slot++) {
                Truck car = {.drag = true};
                assert(rally_cabin(&car, 0, slot, empty, NULL));
                assert(parked(&car) && at_station(&car));
            }
            world_free();
        }
    }
}
static void animation(void) {
    static Vtx mesh[STATION_CAP], last[STATION_CAP];
    world_init(71, true);
    Truck t = {.z = 24, .x = world_trail(24).x, .y = 3, .yaw = .7f};
    Truck donor = {.z = 28, .y = 3};
    int n = station_model(mesh, t.x, t.z);
    assert(n > 0 && station_model(mesh, t.x, 300) == 0);
    assert(pouring(mesh, n, &t, NULL, 0, true, false) == n);
    assert(pouring(mesh, n, &t, NULL, 1, false, false) == n);
    for (int i = 1; i <= 9; i++) {
        int count = n;
        for (int j = 0; j < 4; j++) {
            int next = pouring(mesh, count, &t, j == 3 ? &donor : NULL, i * .1f, j < 2, j == 1);
            assert(next > count && next < STATION_CAP && !(next % 3));
            count = next;
        }
        for (int k = n; k < count; k++)
            assert(isfinite(mesh[k].x + mesh[k].y + mesh[k].z));
        assert(memcmp(mesh + n, last + n, (count - n) * sizeof *mesh));
        memcpy(last, mesh, sizeof last);
    }
    world_free();
}
static void consumption(void) {
    // One powered kilometre at 15 m/s, on flat ground in the 1800 kg wagon.
    // 1000/60 L for distance + 1.45 cL/s, rounded down to whole cL.
    for (int hz = 15; hz <= 60; hz *= 2) {
        Meter m = {0};
        Truck t = {0};
        Account a = START_ACCOUNT;
        for (int frame = 0; frame < 1000 * hz / 15; frame++)
            burn(&a, &m, &t, 15.f / hz, 1, 1.f / hz);
        assert(a.tank == 2237 && a.cash == 155 && !a.metres);
        t.grade = .5f;
        Account b = START_ACCOUNT;
        m = (Meter){0};
        for (int frame = 0; frame < 1000 * hz / 15; frame++)
            burn(&b, &m, &t, 15.f / hz, 1, 1.f / hz);
        assert(a.tank - b.tank == 700 && b.cash == 155);
    }
}
static void meter(void) {
    Controls pad = {.steer = 1, .brake = true, .winch = true, .throttle = -1};
    Account a = {0};
    fuel_limit(&a, &pad);
    assert(pad.brake && pad.steer == 1 && !pad.throttle && !pad.winch);
    a = START_ACCOUNT;
    Meter m = {0};
    Truck t = {0};
    for (int i = 0; i < 600; i++)
        burn(&a, &m, &t, 1, 0, .05f);
    assert(a.tank == 4000 && !a.metres);
    t.winching = true;
    burn(&a, &m, &t, 0, 0, 1);
    assert(a.tank == 3997);
    t.winching = false;
    t.airborne = true;
    assert(!service(&a, BUY_CAN, 0, true, true).error && !service(&a, FILL_CANS, 0, true, true).error);
    assert(!service(&a, START_RUN, 0, true, true).error);
    burn(&a, &m, &t, 1000, 1, .05f);
    assert(!a.haul && !a.metres && service(&a, DROP_OFF, 1, true, true).error);
    assert(!service(&a, END_RUN, 0, false, true).error && a.reserve == 1000);
}
int main(void) {
    stations();
    home();
    consumption();
    animation();
    meter();
    for (int w = 0; w < 3; w++) {
        for (int fps = 15; fps <= 60; fps *= 2)
            delivery(w, 71, RIG_WAGON, fps);
        delivery(w, 284, RIG_SCOUT, 30);
        delivery(w, 71, RIG_FLATBED, 30);
        delivery(w, 71, RIG_BUGGY, 30);
        dry(w, 71, RIG_WAGON, 30);
    }
    puts("3 worlds, 18 deliveries, 3 empty tanks + restarts, cliff parking and four animated pours OK");
}
