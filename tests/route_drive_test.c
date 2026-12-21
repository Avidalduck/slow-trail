/* Host integration test using the game's real truck, collision and streaming.
 * cc -O2 -std=c11 -Isource tests/route_drive_test.c source/drive.c \
 *   source/world.c source/terrain.c -lm -o route_drive_test
 */
#include "world.h"
#include "drive.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(test)                                                                                     \
    do {                                                                                                \
        if (!(test)) {                                                                                  \
            fprintf(stderr, "route_drive_test line %d, seed %lu, x %.2f z %.2f failed %s\n", __LINE__,  \
                    (unsigned long)world_seed(), t.x, t.z, #test);                                      \
            exit(EXIT_FAILURE);                                                                         \
        }                                                                                               \
    } while (0)

/* Pure pursuit in the XZ plane. The test driver sees the road ahead but
 * can only use ordinary steering and throttle to move the truck. */
static float steer_toward(const Truck *t, float x, float z) {
    float dx = x - t->x, dz = z - t->z;
    float lateral = dx * cosf(t->yaw) - dz * sinf(t->yaw);
    float curvature = 2 * lateral / (dx * dx + dz * dz);
    float speed = fmaxf(t->speed, 1);
    float yaw_rate = fminf(1.5f, speed * .29f) / (1 + .045f * speed);
    return fmaxf(-1, fminf(1, -curvature * speed / yaw_rate));
}

static float follow(uint32_t seed, int direction, bool low, float throttle, int high) {
    world_init(seed, true);
    float origin = high && direction < 0 ? 3000 : 0;
    TrailPoint (*road)(float) = high == 2 ? world_spur : high ? world_pass : world_trail;
    world_warm(road(origin).x, origin);
    Truck t = {.low = low};
    park(&t, road(origin).x, origin, atanf(road(origin).dx_dz) + (direction > 0 ? 0 : 3.14159265f));
    float peak = 0;
    for (int frame = 0; frame < 30000 && (t.z - origin) * direction < 3000; ++frame) {
        if (frame % 2 == 0) world_update(t.x, t.z);
        TrailPoint p = road(t.z);
        float nz = 1 / hypotf(p.dx_dz, 1);
        float cross = (t.x - p.x) * nz;
        float preview = 3.7f + .18f * t.speed;
        float target_z = t.z + nz * (p.dx_dz * cross + direction * preview);
        float steer = steer_toward(&t, road(target_z).x, target_z);
        Controls pad = {.steer = steer, .throttle = throttle};
        CHECK(drive_step(&t, pad, 1.0f / 30) == NORMAL);
        CHECK(isfinite(t.x + t.z + t.y + t.roll + t.pitch + t.speed + t.wheel));
        peak = fmaxf(peak, t.y);
        if (high == 2)
            CHECK(world_sample(t.x, t.z).trail > 0);
        else
            CHECK(world_sample(t.x, t.z).trail >= .5f);
    }
    CHECK((t.z - origin) * direction >= 3000);
    if (high) CHECK(peak > (high == 2 ? 415 : 325));
    CHECK(world_clipped() == 0);
    world_free();
    return t.distance;
}

/* Drive straight uphill from the gold pass to the outer ridge. The
 * natural fan near z=1140 lets a low-range truck climb through. High
 * range must run out of torque, then a downshift should rescue the
 * climb. Low range should also clear the steeper rib 160 m along
 * the pass, in either direction of the drivetrain. */
static bool shortcut(float z, bool low, int direction) {
    world_init(71, true);
    TrailPoint start = world_pass(z);
    world_warm(start.x, z);
    Truck t = {.low = low};
    park(&t, start.x, z, -direction * 1.57079633f);
    bool crossed = false;
    int stall = -1;
    float grade = 0;
    for (int frame = 0; frame < 1800; ++frame) {
        if (frame % 2 == 0) world_update(t.x, t.z);
        CHECK(drive_step(&t, (Controls){.throttle = direction}, 1.f / 30) == NORMAL);
        CHECK(!t.tipped);
        grade = fmaxf(grade, direction * t.grade);
        if (t.x <= world_spur(t.z).x) {
            CHECK(t.low && t.y > start.height + 80);
            crossed = true;
            break;
        }
        if (stall < 0 && frame > 35 && direction * t.speed <= 0) {
            stall = frame;
            if (!low) {
                CHECK(grade > .55f);
                t.low = true;
            }
        }
        if (low && stall >= 0 && frame > stall + 120) break;
    }
    if (!crossed) CHECK(stall >= 0 && grade > .80f);
    CHECK(t.distance > 10 && isfinite(t.y + t.roll + t.speed));
    CHECK(world_clipped() == 0);
    world_free();
    return crossed;
}

static void cross_ford(int index, int direction) {
    world_init(71, true);
    float z = world_ford_z(160 + index * 1280.0f);
    float road = world_trail(z).x, far_bank = world_river_x(z) + 60;
    float target = direction > 0 ? far_bank : road;
    Truck t = {.low = true};
    park(&t, direction > 0 ? road : far_bank, z, direction * 1.57079633f);
    world_warm(t.x, t.z);
    float depth = 0;
    for (int frame = 0; frame < 1800 && (target - t.x) * direction > 0; ++frame) {
        world_update(t.x, t.z);
        CHECK(drive_step(&t, (Controls){.throttle = 1}, 1.0f / 30) == NORMAL);
        depth = fmaxf(depth, t.depth);
    }
    CHECK((target - t.x) * direction <= 0);
    CHECK(depth > .20f && depth < .35f);
    CHECK(world_clipped() == 0);
    world_free();
}

int main(void) {
    float distance = 0;
    for (int direction = -1; direction <= 1; direction += 2) {
        distance += follow(71, direction, true, 1, false);
        distance += follow(71, direction, false, .60f, false);
        distance += follow(71, direction, false, 1, false);
        distance += follow(27183, direction, true, 1, false);
        distance += follow(71, direction, true, 1, true);
        distance += follow(27183, direction, true, 1, true);
        distance += follow(71, direction, true, 1, 2);
        distance += follow(27183, direction, true, 1, 2);
        if (!shortcut(1140, true, direction) || !shortcut(1140, false, direction) ||
            !shortcut(1300, true, direction)) {
            fprintf(stderr, "Unexpected mountain shortcut behavior in direction %d\n", direction);
            return EXIT_FAILURE;
        }
        for (int i = -6; i <= 6; ++i)
            cross_ford(i, direction);
    }
    printf("Passed %.2f km on the trail, 6 uphill shortcuts and 26 river crossings\n", distance * .001f);
    return EXIT_SUCCESS;
}
