/* A continuous drive from a clean save. Use the pad, garage and trip
 * rules throughout, including the approach turns. No resets or warps. */
#include "controls.h"
#include "trip.h"
#include "weather.h"
#include <stdlib.h>
#include <stdio.h>

static Truck truck;
static DriveModes modes;
static Trip trip;
static Logbook book;
static double day;
static int fps, frame;
static bool held_b;
enum { GAS = 1, BRAKE = 2, CABLE = 4, SELECT = 8, AXLE = 16 };

/* Stop stalled routes even in builds that define NDEBUG. */
static void check(bool passed, int line, const char *condition) {
    if (passed) return;
    fprintf(stderr, "Expedition drive line %d at %d Hz, frame %d, x %.2f z %.2f, failed %s\n", line, fps,
            frame, truck.x, truck.z, condition);
    exit(EXIT_FAILURE);
}
#define CHECK(expr) check((expr), __LINE__, #expr)

static Driver driver(void) {
    bool upright = !truck.tipped && !truck.airborne && !truck.floating;
    return (Driver){truck.x, truck.z, truck.speed, upright, truck.kit, trip.input};
}

static void tick(int axis, int keys) {
    float dt = 1.f / fps, x, z;
    frame++;
    CHECK(frame < 160 * fps);
    Weather w = weather_at(day, truck.y, world_seed());
    truck.wetness = w.wetness;
    truck.snow = w.snow;
    bool cabin = world_touch_cabin(truck.x, truck.z, 13, &x, &z);
    if (keys & AXLE) truck.locks = (truck.locks + 1) % 3;
    DrivePad pad = {.circle_x = axis,
                    .a = keys & GAS,
                    .b = keys & BRAKE,
                    .b_pressed = (keys & BRAKE) && !held_b,
                    .y = keys & CABLE,
                    .crawl_pressed = keys & SELECT};
    held_b = pad.b;
    Controls c = drive_controls(&modes, pad, &truck, cabin, dt);
    trip.input = 0;
    if (c.winch && active_trip(&trip.state) && trip.state.job == JOB_RESCUE) {
        CHECK(can_pull(objective(&trip.state), driver()));
        trip.input = ACTION_PULL;
        c = (Controls){.brake = true};
    }
    CHECK(drive_step(&truck, c, dt) == NORMAL);
    /* Brief droop over the yard lip is fine. A wreck, deep water or a
     * sustained jump on this route means the driver lost control. */
    CHECK(!truck.tipped && !truck.floating && truck.airtime < .20f && !site_blocked(truck.x, truck.z));
    CHECK(isfinite(truck.x + truck.y + truck.z + truck.speed + truck.roll + truck.pitch));
    day = advance_day(day, dt);
    if (trip_host(&trip, driver(), NULL, false, dt) && !active_trip(&trip.state))
        book.badges |= 1u << (trip.state.job - 1);
    truck.rig = book.rig;
    truck.kit = book.kit | (has_cargo(&trip.state, 1) ? KIT_CARGO : 0);
    world_update(truck.x, truck.z);
}

/* Update the stick about ten times a second. Pure pursuit, quantized
 * to integer Circle Pad travel including the centre dead zone. */
static int aim(float x, float z) {
    float dx = x - truck.x, dz = z - truck.z;
    float off = dx * cosf(truck.yaw) - dz * sinf(truck.yaw);
    float steer = -7.4f * off / fmaxf(1, dx * dx + dz * dz);
    if (fabsf(steer) < .01f) return 0;
    int axis = 18 + (int)roundf(fminf(fabsf(steer), 1) * 138);
    return steer > 0 ? axis : -axis;
}

static int follow_road(void) {
    TrailPoint p = world_trail(truck.z);
    float scale = 1 / hypotf(p.dx_dz, 1);
    float ahead = 5 + .15f * truck.speed;
    float z = truck.z + scale * ((truck.x - p.x) * scale * p.dx_dz + ahead);
    return aim(world_trail(z).x, z);
}

static void delivery(void) {
    CHECK(!fit(&book, RIG_SCOUT));
    trip_start(&trip, JOB_SUPPLY, truck.z);
    int axis = 0;
    for (int stage = 0; stage < 2; stage++) {
        CHECK(trip.state.stage == stage);
        Site target = objective(&trip.state);
        bool braking = false;
        while (trip.state.stage == stage) {
            /* Downshift before the steep lip above the mine yard. */
            if (!truck.low && truck.z > 85) select_range(&modes, &truck, -1);
            if (frame % (fps / 10) == 0) axis = truck.z > 88 ? aim(target.x, target.z) : follow_road();
            float distance = hypotf(truck.x - target.x, truck.z - target.z);
            if (distance < (stage ? 12 : 3) + truck.speed * truck.speed / 24) braking = true;
            tick(axis, braking ? BRAKE : GAS);
        }
        CHECK(braking && truck.speed == 0 && truck.brake && !modes.reverse);
        CHECK(((truck.kit & KIT_CARGO) != 0) == (stage == 0));
    }
    CHECK(book.badges == 1 && fit(&book, RIG_SCOUT));
    CHECK(!fit(&book, STOCK_RIGS)); /* The first accessory still requires a second badge. */
}

static void rescue(void) {
    trip_start(&trip, JOB_RESCUE, truck.z);
    /* Release the service brake, press again to back out, brake with A
     * before the tree, then pull from just inside standard cable reach. */
    for (int i = 0; i < fps / 3; i++)
        tick(0, 0);
    while (truck.z > 103)
        tick(0, BRAKE);
    CHECK(modes.reverse && truck.speed < -3);
    while (truck.speed < 0)
        tick(0, GAS);
    CHECK(truck.speed == 0 && !modes.reverse);
    while (active_trip(&trip.state))
        tick(0, CABLE);
    CHECK(book.badges == 3 && !fit(&book, RIG_PICKUP));
    int axis = 0;
    while (truck.z < 308) {
        if (frame % (fps / 10) == 0) axis = truck.z < 113 ? aim(world_trail(115).x, 115) : follow_road();
        tick(axis, GAS);
    }
    while (truck.speed > 0)
        tick(0, 0);
    CHECK(truck.brake && truck.speed == 0 && truck.distance > 400);
}

/* Winch up the rock crown. Keep the original uphill anchor even as the
 * nearest tree changes and the suspension unloads. */
static void slope_pull(void) {
    for (int i = 0; i < fps; i++)
        tick(0, 0);
    CHECK(truck.brake && truck.speed == 0 && truck.grade > .4f);
    float x = truck.x, z = truck.z, y = truck.y;
    float tree_x, tree_z;
    CHECK(world_nearest_tree(x, z, winch_range(truck.kit), &tree_x, &tree_z));
    tick(0, CABLE);
    float tx = truck.anchor_x, tz = truck.anchor_z, ty = truck.anchor_y;
    CHECK(tx == tree_x && tz == tree_z);
    float reach = hypotf(tx - x, tz - z);
    CHECK(truck.winching && ty > y && hypotf(reach, ty - y) <= winch_range(truck.kit));
    for (int i = 1; i < fps; i++) {
        tick(0, CABLE);
        CHECK(truck.winching && truck.anchor_x == tx && truck.anchor_z == tz && truck.anchor_y == ty);
    }
    float moved = hypotf(truck.x - x, truck.z - z);
    CHECK(moved > 1.5f && hypotf(truck.x - tx, truck.z - tz) < reach - 1.45f);
    for (int i = 0; i < fps; i++)
        tick(0, 0);
    CHECK(!truck.winching && truck.brake && truck.speed == 0 && !world_clipped());
    printf("%d Hz storm recovery, %.2f m winch pull\n", fps, moved);
}

enum { LOCKS, TYRES, WINCH };

static void climb(int attempt) {
    bool scout = attempt == TYRES;
    float line = attempt == WINCH ? 314.4f : 313.7f;
    CHECK(fit(&book, scout ? RIG_SCOUT : RIG_WAGON));
    if (scout) CHECK(fit(&book, STOCK_RIGS)); /* 37 inch tyres */
    /* Remain parked on the trail until the afternoon storm. */
    while (day * DAY_SECONDS < 421)
        tick(0, 0);
    int axis = 0;
    float peak = 0, slip = 0;
    for (int i = 0; truck.x > -29.5f; i++) {
        /* Turn right just before the second cabin. Put the left wheels
         * on the upper boulder and clear the tree behind it. */
        if (i % (fps / 10) == 0) axis = truck.yaw > -1.2f ? 156 : aim(truck.x - 4, line);
        int keys = GAS | (i == 0 ? SELECT : 0);
        if (attempt == WINCH && i == 16 * fps) {
            slope_pull();
            return;
        }
        if (attempt == LOCKS && i == 16 * fps) {
            /* The stock wagon stalls in AUTO. Let HOLD take the load
             * while selecting a rear lock, then engage the front too. */
            CHECK(truck.x > -24 && truck.rock > .4f && fabsf(truck.speed) < .1f);
            float x = truck.x, z = truck.z;
            for (int k = 0; k < fps; k++)
                tick(0, k == 0 ? AXLE : 0);
            CHECK(truck.brake && truck.locks == 1 && hypotf(truck.x - x, truck.z - z) < .05f);
        }
        if (attempt == LOCKS && i == 17 * fps) keys |= AXLE;
        tick(axis, keys);
        CHECK(modes.crawl && truck.low && truck.wetness > .9f);
        CHECK((truck.kit & KIT_TYRES) == (scout ? KIT_TYRES : 0));
        peak = fmaxf(peak, truck.rock);
        for (int j = 0; j < 4; j++)
            slip = fmaxf(slip, truck.slip[j]);
    }
    CHECK(peak > .75f && slip > .5f && truck.locks == (scout ? 0 : 2));
    tick(0, BRAKE | (scout ? 0 : AXLE));
    for (int i = 0; i < fps; i++)
        tick(0, BRAKE);
    CHECK(!truck.locks && truck.brake && truck.speed == 0 && !modes.reverse);
    CHECK(!world_clipped());
    printf("%d Hz %s, supply, rescue and storm climb, %.1f m\n", fps, parts[truck.rig], truck.distance);
}

int main(void) {
    for (fps = 15; fps <= 60; fps *= 2) {
        for (int attempt = LOCKS; attempt <= WINCH; attempt++) {
            world_init(71, true);
            truck = (Truck){.drag = true};
            modes = (DriveModes){0};
            book = (Logbook){0};
            trip = (Trip){0};
            day = .35;
            held_b = false;
            frame = 0;
            park(&truck, 0, 0, 0);
            world_warm(0, 0);
            delivery();
            rescue();
            climb(attempt);
            world_free();
        }
    }
    return 0;
}
