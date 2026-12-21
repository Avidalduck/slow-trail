/* A fresh wagon from the home trail to each field, including the turn
 * off the road. All steering goes through the Circle Pad dead zone.
 * Only the route planner sees the centre lines. No respawns or tows. */
#include "controls.h"
#include "landmarks.h"
#include "save.h"
#include "weather.h"
#include <stdio.h>

typedef struct {
    float x, z, metres;
} Point;

static Point path[2400];
static int first, count, course, fps, frame;
static Truck truck;

static void check(bool ok, int line, const char *test) {
    if (ok) return;
    fprintf(stderr, "test_lines:%d %s %d Hz, frame %d, x %.2f z %.2f, failed %s\n", line,
            world_crawl_name(course), fps, frame, truck.x, truck.z, test);
    exit(EXIT_FAILURE);
}
#define CHECK(test) check((test), __LINE__, #test)

static void waypoint(float x, float z) {
    CHECK(count < (int)(sizeof path / sizeof *path));
    float metres = 0;
    if (count) {
        Point p = path[count - 1];
        metres = p.metres + hypotf(x - p.x, z - p.z);
    }
    path[count++] = (Point){x, z, metres};
}

static void route(float ridge_offset) {
    float x, z;
    count = 0;
    if (course == CRAWL_MESA) {
        /* Leave room to turn across the ford, then keep the river on
         * the right, pass under the arch and cross the crate bowl. */
        world_crawl_line(course, 0, 0, &x, &z);
        float ford = world_ford_z(160), bowl;
        world_pocket(0, NULL, &bowl);
        for (float row = 0; row < ford - 8; row += .75f)
            waypoint(world_trail(row).x, row);
        float bank = world_mesa_x(0, ford - bowl);
        for (float col = world_trail(ford - 8).x + 4; col < bank - 5; col++)
            waypoint(col, ford);
        for (float row = ford; row < z; row += .75f)
            waypoint(world_mesa_x(0, row - bowl), row);
    } else {
        world_crawl_line(course, 0, -1, &x, &z);
        for (float row = 0; row < z; row += .75f)
            waypoint(course == CRAWL_GRANITE ? world_pass(row).x : world_trail(row).x, row);
        for (int i = -40; i < 0; i++) {
            world_crawl_line(course, 0, i / 40.f, &x, &z);
            waypoint(x, z);
        }
    }
    first = count;
    for (int i = 0; i <= 240; i++) {
        world_crawl_line(course, 0, i / 240.f, &x, &z);
        waypoint(x, z + ridge_offset);
    }
}

static float distance_to(int i) {
    return hypotf(path[i].x - truck.x, path[i].z - truck.z);
}

static int aim(int i, float ahead) {
    int j = i + 1;
    while (j < count - 1 && path[j].metres - path[i].metres < ahead)
        j++;
    float dx = path[j].x - truck.x, dz = path[j].z - truck.z;
    float side = dx * cosf(truck.yaw) - dz * sinf(truck.yaw);
    float steer = -7.4f * side / fmaxf(1, dx * dx + dz * dz);
    if (fabsf(steer) < .01f) return 0;
    int axis = 18 + (int)roundf(fminf(1, fabsf(steer)) * 138);
    return steer > 0 ? axis : -axis;
}

/* Spinning on one stone adds no distance. Count only loaded tyre
 * contacts and distinguish cross-axle articulation from both axles
 * leaning together on a side slope. */
typedef struct {
    float peak, contact, cross, twist, channel, entry_y, depth, air, last, sample;
    int rises, stones, points;
} Pass;

static void measure(Pass *p, float d) {
    float f = truck.spring[0] - truck.spring[1];
    float r = truck.spring[2] - truck.spring[3];
    if (truck.airborne || truck.speed < .1f) return;
    if (truck.rock > .20f) {
        p->peak = fmaxf(p->peak, truck.rock);
        p->contact += d;
        p->twist = fmaxf(p->twist, fmaxf(fabsf(f), fabsf(r)));
        if (f * r < -.01f) p->cross += d;
        if (truck.rock > .45f && truck.distance - p->last > 4) {
            p->last = truck.distance;
            p->rises++;
        }
    }
    /* Probe the flanks too. A single row of rocks surrounded by
     * empty ground could otherwise pass the same driving test. */
    if (truck.distance - p->sample >= 1) {
        float dx = cosf(truck.yaw), dz = -sinf(truck.yaw);
        for (int side = -10; side <= 10; side++) {
            if (abs(side) < 3) continue;
            float x = truck.x + dx * side, z = truck.z + dz * side;
            p->stones += world_tyre_lift(x, z, world_height(x, z), -dz, dx) > .2f;
            p->points++;
        }
        p->sample = truck.distance;
    }
    if (course == CRAWL_MESA) {
        /* Can a stock track width straddle the sandstone slot? Both
         * wheel paths must stand above the floor under the chassis. */
        float x = truck.x, z = truck.z, under = world_height(x, z);
        float dx = .84f * cosf(truck.yaw), dz = -.84f * sinf(truck.yaw);
        if (fminf(world_height(x + dx, z + dz), world_height(x - dx, z - dz)) > under + .25f)
            p->channel += d;
    }
}

static float drive(float ridge_offset) {
    frame = 0;
    truck = (Truck){.drag = true};
    world_init(71, true);
    park(&truck, 0, 0, 0);
    world_warm(0, 0);
    route(ridge_offset);
    DriveModes mode = {0};
    select_range(&mode, &truck, -1);
    double day = .35;
    float dt = 1.f / fps;
    int axis = 0, i = 0, stuck = 0;
    Pass p = {0};
    while (i < count - 1) {
        CHECK(frame < 420 * fps);
        int stop = i + 20;
        for (int j = i + 1; j < count && j <= stop; j++)
            if (distance_to(j) <= distance_to(i)) i = j;
        if (i == count - 1) break;
        float remaining = path[first].metres - path[i].metres;
        CHECK(distance_to(i) < (i < first ? 8.f : 2.f));
        if (frame % (fps / 5) == 0) axis = aim(i, remaining < 10 ? 4.f : 5.8f);
        DrivePad pad = {.a = true, .circle_x = axis, .crawl_pressed = !mode.crawl && remaining < 7};
        /* After a full second without progress on the central climb,
         * tap the rear locker. The alternate line stays in AUTO. */
        stuck = i >= first && fabsf(truck.speed) < .1f ? stuck + 1 : 0;
        if (stuck == fps) {
            CHECK(course == CRAWL_GRANITE && ridge_offset == 0 && !truck.locks);
            truck.locks = 1;
        }
        CHECK(stuck < 3 * fps);
        Weather w = weather_at(day, truck.y, world_seed());
        truck.wetness = w.wetness;
        truck.snow = w.snow;
        Controls controls = drive_controls(&mode, pad, &truck, false, dt);
        float before = truck.distance;
        if (i < first) p.entry_y = truck.y;
        CHECK(drive_step(&truck, controls, dt) == NORMAL);
        CHECK(!site_blocked(truck.x, truck.z) && !world_canyon_blocked(truck.x, truck.z));
        CHECK(!truck.tipped && !truck.floating);
        CHECK(isfinite(truck.x + truck.y + truck.z + truck.roll + truck.pitch + truck.speed));
        p.depth = fmaxf(p.depth, truck.depth);
        p.air = fmaxf(p.air, truck.airtime);
        if (i >= first) measure(&p, truck.distance - before);
        day = advance_day(day, dt);
        world_update(truck.x, truck.z);
        frame++;
    }
    float climb = truck.y - p.entry_y;
    float length = path[count - 1].metres - path[first].metres;
    printf("%s %d Hz, %.1f m from spawn, %.1f m on rocks, %.1f m cross-axled, "
           "%.2f m twist, %d rises, %s\n",
           world_crawl_name(course), fps, truck.distance, p.contact, p.cross, p.twist, p.rises,
           truck.locks ? "REAR" : "AUTO");
    CHECK(distance_to(count - 1) < 1 && !world_clipped() && mode.crawl);
    CHECK(p.contact > .45f * length && p.cross > .20f * length);
    CHECK(p.twist > .3f && p.peak > .5f && p.rises >= 6 && p.air < .25f);
    CHECK(p.stones > p.points / 5);
    if (course == CRAWL_GRANITE) {
        CHECK(climb > 80);
        /* Stronger crawl can now clear the centre without the rear
         * locker. The alternate line must still traverse in AUTO. */
        CHECK(!truck.locks || (ridge_offset == 0 && truck.locks == 1));
    }
    if (course == CRAWL_MESA) CHECK(p.depth > .20f && p.depth < .35f && climb > 25 && p.channel > 10);
    world_free();
    return p.contact;
}

int main(void) {
    for (fps = 15; fps <= 60; fps *= 2)
        for (course = 0; course < CRAWL_COUNT; course++) {
            float centre = drive(0);
            /* Moving 1.2 m left on the westbound ridge clears many
             * of the taller crowns without leaving the field. */
            if (course == CRAWL_GRANITE) CHECK(drive(1.2f) < centre - 20);
        }
    return 0;
}
