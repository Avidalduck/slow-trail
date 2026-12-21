#define _POSIX_C_SOURCE 200809L
#include "achievements.h"
#include "lamps.h"
#include "model.h"
#include "trip.h"
#include "surface.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define BIT(i) (1u << (i))

static void earning(void) {
    Challenges c = {0};
    Truck t = {.distance = 24.9f};
    Logbook b = {0};
    Guide g = {0};
    assert(!wear_reward(&b, -1) && !wear_reward(&b, AWARD_COUNT));
    for (int i = 0; i < AWARD_COUNT; i++)
        assert(!wear_reward(&b, i));
    assert(!achievements_update(&c, &b, &t, 1, &g, 0));
    assert(c.progress[FIRST_TRACKS] == 24);
    t.distance = 25;
    assert(achievements_update(&c, &b, &t, 1, &g, 0) == BIT(FIRST_TRACKS));
    assert(!achievements_update(&c, &b, &t, 1, &g, 0));
    assert(wear_reward(&b, FIRST_TRACKS) && b.livery == BIT(FIRST_TRACKS));

    g.entry[0].photos = 99;
    assert(achievements_update(&c, &b, &t, 2, &g, 1) == (BIT(SHUTTERBUG) | BIT(SECOND_HOME)));
    assert(c.progress[NATURALIST] == 1 && c.progress[DOUBLE_TAKE] == 1);
    g.entry[1].photos = 1;
    // Two single-animal photos should not count as a group.
    assert(!achievements_update(&c, &b, &t, 2, &g, 1));
    assert(achievements_update(&c, &b, &t, 2, &g, 2) == BIT(DOUBLE_TAKE));
    assert(wear_reward(&b, SECOND_HOME) && wear_reward(&b, SHUTTERBUG));
    assert(wear_reward(&b, DOUBLE_TAKE));
    assert(b.livery == (BIT(DOUBLE_TAKE) | BIT(SHUTTERBUG) | BIT(SECOND_HOME)));
    assert(wear_reward(&b, DOUBLE_TAKE) && !(b.livery & PAINTS));
    assert(wear_reward(&b, FIRST_TRACKS));
    assert(!wear_reward(&b, FOLKLORE));
    b.badges = 1;
    b.sites = 31;
    t.parts = 3;
    t.distance = 4999;
    assert(achievements_update(&c, &b, &t, 1, &g, 0) == BIT(ON_DUTY));
    for (int i = 0; i < 5; i++) {
        clean_drive(&c, &t, 999, false);
        assert(!achievements_update(&c, &b, &t, 1, &g, 0));
        clean_drive(&c, &(Truck){.tipped = i == 0, .towed = i == 1, .winching = i == 2}, 2, i >= 3);
        assert(!c.clean);
    }
    clean_drive(&c, &(Truck){.airborne = true}, 500, false);
    clean_drive(&c, &(Truck){.floating = true}, 500, false);
    assert(!c.clean);
    for (int i = 0; i < 400; i++)
        clean_drive(&c, &t, 2.5f, false);
    assert(achievements_update(&c, &b, &t, 1, &g, 0) == BIT(CLEAN_RUN));
    b.badges = 31;
    b.sites = 63;
    t.parts = 7;
    t.distance = 5000;
    for (int i = 0; i < 13; i++)
        if (i != BIGFOOT) g.entry[i].photos = 1;
    assert(achievements_update(&c, &b, &t, 1, &g, 0) ==
           (BIT(LONG_HAUL) | BIT(WAYFINDER) | BIT(SALVAGE) | BIT(ALL_TRADES) | BIT(NATURALIST)));
    assert(!wear_reward(&b, FOLKLORE));
    g.entry[BIGFOOT].photos = 1;
    assert(achievements_update(&c, &b, &t, 1, &g, 1) == BIT(FOLKLORE));
    assert(b.earned == BIT(LOCAL_TRACK) - 1);
    c = (Challenges){0};
    assert(!achievements_update(&c, &b, &(Truck){0}, 0, &(Guide){0}, 0));
    for (int i = 0; i < LOCAL_TRACK; i++) {
        assert(c.progress[i] == achievements[i].target && achievements[i].target > 0);
        assert(achievements[i].name && achievements[i].prize && achievements[i].tier);
    }

    // Retroactive credit uses evidence stored on disk. No inferred group photo
    // or continuous unassisted run from a lifetime odometer.
    Logbook prior = {.badges = 31, .sites = 63};
    c = (Challenges){0};
    assert(achievements_update(&c, &prior, &t, 2, &g, 0) ==
           ((BIT(LOCAL_TRACK) - 1) & ~(BIT(CLEAN_RUN) | BIT(DOUBLE_TAKE))));
}

static void migration(void) {
    char dir[] = "/tmp/slowtrail-awards-XXXXXX", path[128], bak[144];
    assert(mkdtemp(dir));
    snprintf(path, sizeof path, "%s/logbook.bin", dir);
    snprintf(bak, sizeof bak, "%s.bak", path);
    // Exact 7.2 format. Active supply run, Scout, tyres, two badges and four sites.
    uint8_t old[20] = {0x53, 0x54, 0x42,      0x31,      71,   0,    0,          0,
                       3,    15,   RIG_SCOUT, KIT_TYRES, 0xfd, 0xff, JOB_SUPPLY, 1};
    uint32_t hash = 2166136261u;
    for (int i = 0; i < 16; i++)
        hash = (hash ^ old[i]) * 16777619u;
    memcpy(old + 16, &hash, 4);
    FILE *f = fopen(path, "wb");
    assert(f && fwrite(old, 1, sizeof old, f) == sizeof old && !fclose(f));
    Logbook b = {0}, copy = {0};
    assert(book_load(path, &b) && b.seed == 71 && b.region == -3 && b.stage == 1 && b.rig == RIG_SCOUT);
    assert(b.badges == 3 && b.sites == 15 && b.kit == KIT_TYRES && !b.earned && !b.livery);
    b.earned = BIT(ON_DUTY) | BIT(FIRST_TRACKS) | BIT(SHUTTERBUG);
    assert(wear_reward(&b, FIRST_TRACKS));
    Trip trip;
    trip_resume(&trip, &b, 71);
    trip_store(&trip, &b, 71);
    assert(b.job == JOB_SUPPLY && book_save(path, &b));
    assert(book_load(path, &copy) && copy.livery == BIT(FIRST_TRACKS) && copy.earned == b.earned);
    b.livery |= BIT(ON_DUTY);
    assert(!book_save(path, &b));
    b.livery = BIT(CLEAN_RUN);
    assert(!book_save(path, &b));
    f = fopen(path, "wb");
    assert(f && fputc(0, f) == 0 && !fclose(f));
    assert(book_load(path, &b) && b.region == -3 && !b.livery && !b.earned);
    assert(book_save(path, &copy));
    assert(wear_reward(&copy, SHUTTERBUG) && book_save(path, &copy));
    assert(book_load(path, &b) && b.livery == copy.livery);
    assert(!remove(path));
    assert(book_load(path, &b) && b.livery == BIT(FIRST_TRACKS) && b.earned == copy.earned);
    assert(!remove(bak) && !rmdir(dir));
}

static void finishes(void) {
    static Vtx v[MODEL_CAP + 1];
    int options = 0, peak = 0;
    world_init(71, true);
    for (unsigned bits = 0; bits <= ALL_AWARDS; bits++) {
        if (!valid_rewards(ALL_AWARDS, bits)) continue;
        ++options;
        for (int i = 0; i < AWARD_COUNT; i++) {
            unsigned preview = preview_reward(bits, BIT(i));
            assert(valid_rewards(ALL_AWARDS, preview) && (preview & BIT(i)));
        }
        for (int rig = 0; rig < RIG_COUNT; rig++) {
            Truck t = {.rig = rig, .kit = 15, .parts = 7, .lights = true, .livery = bits};
            park(&t, 0, -12, 0);
            assert(t.livery == bits);
            t.winching = true;
            v[MODEL_CAP].x = 778;
            int n = truck_model(v, &t, 0, true);
            assert(n + 198 < MODEL_CAP && !(n % 3) && v[MODEL_CAP].x == 778);
            if (n > peak) peak = n;
            assert(tow_model(v, n, &t, &(Truck){.z = 10}) == n + 96);
            for (int j = 0; j < n; j++)
                assert(isfinite(v[j].r + v[j].g + v[j].b + v[j].x + v[j].y + v[j].z));
        }
    }
    world_free();
    assert(options == 200);
    printf("All %d paint, rim and stripe combinations, three rigs, peak %d vertices\n", options, peak);
}
static void regional(void) {
    for (int w = BIOME_PINE; w <= BIOME_FROST; ++w) {
        biome_set(w);
        world_init(71, true);
        Challenges c = {.region = w}, foreign = {.region = (w + 1) % 3};
        Logbook b = {0};
        Truck t = {0};
        float x = world_trail(216).x + 28, z = 216;
        if (w == BIOME_REDROCK) {
            Precinct p = world_precinct(0);
            x = p.x + 80;
            z = p.z - 16;
        } else if (w == BIOME_FROST) {
            x = world_river_x(160);
            z = 160;
        }
        park(&t, x, z, 0);
        clean_drive(&c, &t, 55, false);
        clean_drive(&c, &t, 0, false);
        clean_drive(&c, &t, 1, true);
        clean_drive(&foreign, &t, 1, false);
        assert(!c.progress[LOCAL_TRACK] && !foreign.progress[LOCAL_TRACK]);
        clean_drive(&c, &t, 1, false);
        assert(c.progress[LOCAL_TRACK] == 1);
        assert(achievements_update(&c, &b, &t, 1, &(Guide){0}, 0) == BIT(LOCAL_TRACK));
        if (w == BIOME_FROST)
            park(&t, world_pass(1440).x + 67, 1440, 0);
        else if (w == BIOME_PINE) {
            Precinct p = world_precinct(0);
            park(&t, p.x + 80, p.z - 16, 0);
        } else
            park(&t, world_river_x(160), 160, 0);
        for (int i = 0; i < 20; i++) {
            clean_drive(&c, &t, 5, false);
            clean_drive(&foreign, &t, 5, false);
        }
        assert(c.exploration >= 25 && !foreign.exploration);
        assert(achievements_update(&c, &b, &t, 1, &(Guide){0}, 0) == BIT(LOCAL_RIMS));
        if (w == BIOME_PINE) {
            /* Find an actual high ridge, even on a seed with a low pass. */
            for (int i = -2100; i < 2200 && t.y < 420; i += 24)
                for (int j = -1200; j < 1300 && t.y < 420; j += 24)
                    if (world_height(j, i) > 421) park(&t, j, i, 0);
        }
        if (w == BIOME_REDROCK) {
            world_pocket(0, NULL, &z);
            park(&t, world_mesa_x(0, 150), z + 150, 0);
        }
        clean_drive(&c, &t, 1, false);
        snow_drive(&c, 5, 0);
        assert(!c.snow_run);
        for (int i = 0; i < 40; i++) {
            snow_drive(&c, 5, .5f);
            snow_drive(&foreign, 5, .5f);
        }
        assert(!foreign.snow_run);
        assert(achievements_update(&c, &b, &t, 1, &(Guide){0}, 0) == BIT(LOCAL_STRIPE));
        for (int i = LOCAL_TRACK; i < AWARD_COUNT; i++) {
            assert(strcmp(award_info(&c, i)->name, award_info(&foreign, i)->name));
            assert(wear_reward(&b, i));
        }
        assert(valid_rewards(b.earned, b.livery) && b.earned == b.livery);
        world_free();
    }
}
static void lights(void) {
    NetPose p[5] = {{0},
                    {.flags = NET_STAGING | NET_LIGHTS},
                    {.x = 130, .flags = NET_LIGHTS},
                    {.x = 3, .z = 1, .flags = NET_LIGHTS, .yaw = 1.570796327f},
                    {.flags = 0}};
    const NetPose *peers[5] = {NULL, &p[1], &p[2], &p[3], &p[4]};
    Beam b[4];
    assert(convoy_beams(b, &(Truck){0}, peers, 1024, -1024) == 1);
    assert(b->x == -1021 && b->z == 1025 && b->forward[0] > .99f && b->forward[1] < 0);
    for (int i = -20; i <= 20; i++) {
        Beam a = lamp_beam(0, 0, 0, i * .06f, i * .1f, i * .3f);
        float f = 0, s = 0, u = 0, fs = 0, fu = 0, su = 0;
        for (int j = 0; j < 3; j++) {
            f += a.forward[j] * a.forward[j];
            s += a.side[j] * a.side[j];
            u += a.up[j] * a.up[j];
            fs += a.forward[j] * a.side[j];
            fu += a.forward[j] * a.up[j];
            su += a.side[j] * a.up[j];
        }
        assert(fabsf(f - 1) + fabsf(s - 1) + fabsf(u - 2.56f) + fabsf(fs) + fabsf(fu) + fabsf(su) <
               .00001f);
    }
}
int main(void) {
    earning();
    migration();
    finishes();
    lights();
    regional();
    puts("12 common and 9 regional achievements, old saves, backup rotation, equipment limits and "
         "headlight axes passed");
    return 0;
}
