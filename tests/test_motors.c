#include "model.h"
#include "rewards.h"
#include "rig.h"
#include "transfer.h"
#include "world.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static float run(int rig, int hz, int load, bool steer) {
    Truck t = {.rig = rig, .kit = load};
    park(&t, 0, 0, 0);
    if (steer) t.speed = 3;
    Controls pad = {.steer = steer, .throttle = !steer};
    for (int i = 0; i < hz; i++)
        assert(drive_step(&t, pad, 1.f / hz) == NORMAL && !t.tipped);
    return steer ? -t.yaw : t.speed;
}

/* Separate a full-throttle launch from a coasting turn at equal entry speed.
 * Different paint alone cannot produce a new entry in either test. */
static void handling(int hz) {
    float speed[RIG_COUNT], turn[RIG_COUNT], laden[RIG_COUNT];
    for (int r = 0; r < RIG_COUNT; r++) {
        const RigSpec *s = rig_spec(r);
        assert(*s->name && *s->note && s->mass > 0 && s->ratio > 0 && s->agility > 0);
        assert(r < RIG_BUGGY ? !s->price : s->price > rig_spec(r - 1)->price);
        speed[r] = run(r, hz, 0, false);
        turn[r] = run(r, hz, 0, true);
        laden[r] = run(r, hz, KIT_CARGO, false);
        assert(speed[r] > laden[r] && laden[r] > 0 && turn[r] > 0);
        for (int j = 0; j < r; j++) {
            assert(strcmp(rig_spec(j)->name, s->name));
            assert(fabsf(turn[j] - turn[r]) + fabsf(speed[j] - speed[r]) > .05f);
        }
    }
    assert(turn[RIG_BUGGY] > turn[RIG_SCOUT] && turn[RIG_FLATBED] < turn[RIG_PICKUP]);
    assert(speed[RIG_RALLY] > speed[RIG_CRAWLER] && laden[RIG_RALLY] < laden[RIG_CRAWLER]);
}

static void models(void) {
    enum { SPRAY = 18 * 6 + 30 * 3, PLINTH = 32 * (3 + 6 + 3) };
    static Vtx v[MODEL_CAP + 1];
    v[MODEL_CAP].x = 12345;
    float top[RIG_COUNT], rear[RIG_COUNT];
    int peak = 0;
    for (int r = 0; r < RIG_COUNT; r++) {
        Truck t = {.rig = r, .y = world_height(0, 0)};
        int n = truck_model(v, &t, 1, false);
        /* Compare the stock upper silhouettes in the same convoy paint. */
        top[r] = rear[r] = 0;
        for (int i = 0; i < n; i++) {
            if (v[i].y - t.y > top[r]) {
                top[r] = v[i].y - t.y;
                rear[r] = v[i].z;
            }
            if (v[i].y - t.y == top[r]) rear[r] = fminf(rear[r], v[i].z);
        }
        for (int j = 0; j < r; j++)
            assert(fabsf(top[j] - top[r]) + fabsf(rear[j] - rear[r]) > .01f);
        t.lights = t.brake = true;
        t.parts = PART_LIGHT | PART_SNORKEL | PART_PAINT;
        t.livery = (1u << FIRST_TRACKS) | (1u << SHUTTERBUG) | (1u << SECOND_HOME);
        for (int cans = 0; cans <= CAN_COUNT; cans++) {
            t.kit = KIT_TYRES | KIT_LIFT | KIT_RACK;
            t.winching = false;
            t.y = world_height(0, 0) + 4;
            n = truck_model_with_cans(v, &t, 0, false, cans);
            assert(n + PLINTH <= MODEL_CAP);
            t.kit |= KIT_CARGO;
            t.winching = true;
            t.y -= 4;
            n = truck_model_with_cans(v, &t, 4, true, cans);
            assert(n + SPRAY <= MODEL_CAP && !(n % 3));
            if (n > peak) peak = n;
            int stamped = 0;
            for (int i = 0; i < n; i++) {
                Vtx p = v[i];
                assert(isfinite(p.x + p.y + p.z + p.r + p.g + p.b));
                if (p.g == .62f && p.b == .29f && p.z + world_origin_z() < -1.75f) stamped++;
            }
            assert(stamped == 12 * cans); /* Two pressed diagonals per tailgate can. */
            assert(tow_model(v, n, &t, &(Truck){.z = 8}) == n + 96);
            assert(v[MODEL_CAP].x == 12345);
        }
    }
    printf("%d distinct bodies and drivetrains, up to %d cans, peak %d vertices\n", RIG_COUNT, CAN_COUNT,
           peak);
}

int main(void) {
    world_init(71, true);
    world_warm(0, 0);
    for (int hz = 15; hz <= 60; hz *= 2) handling(hz);
    models();
    world_free();
}
