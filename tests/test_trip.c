#define _POSIX_C_SOURCE 200809L
#include "trip.h"
#include "model.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static Driver arrive(const Trip *t) {
    Site p = objective(&t->state);
    return (Driver){.x = p.x, .z = p.z, .upright = true};
}
static int wait_at(Trip *t, Driver a, const Driver *b, float sec) {
    int changes = 0;
    for (int i = 0; i < (int)(sec * 60); i++)
        changes += trip_tick(t, a, b, 1.f / 60);
    return changes;
}
static void cargo(int district_id) {
    Trip t = {0};
    trip_start(&t, JOB_SUPPLY, district_id * 3600.f);
    Driver a = {0}, b = arrive(&t);
    assert(b.z == 24 + district_id * 3600.f);
    b.speed = 2;
    assert(!wait_at(&t, a, &b, 3));
    b.speed = 0;
    assert(!wait_at(&t, a, &b, 1));
    assert(wait_at(&t, a, &b, .8f) == 1 && has_cargo(&t.state, 2));
    a = arrive(&t);
    assert(!wait_at(&t, a, &b, 2));
    Logbook book = {0};
    trip_store(&t, &book, 71);
    assert(book.job == JOB_SUPPLY && !book.stage);
    trip_depart(&t);
    assert(!t.state.stage && !has_cargo(&t.state, 2));
    a = arrive(&t);
    a.kit = KIT_RACK;
    assert(wait_at(&t, a, NULL, .5f) == 1 && has_cargo(&t.state, 1));
    trip_store(&t, &book, 71);
    assert(book.stage == 1);
    trip_resume(&t, &book, 72);
    assert(!active_trip(&t.state));
    trip_resume(&t, &book, 71);
    assert(has_cargo(&t.state, 1));
    a = arrive(&t);
    assert(wait_at(&t, a, &b, 2) == 1);
    assert(!active_trip(&t.state) && !has_cargo(&t.state, 1) && t.state.awards == 1);
    assert(!wait_at(&t, a, &b, 2));
}
static void jobs_test(void) {
    Trip t = {0};
    trip_start(&t, JOB_RESCUE, 0);
    Driver a = arrive(&t), b = a;
    b.x += 28;
    b.input = ACTION_PULL;
    assert(!wait_at(&t, a, &b, 3));
    b.kit = KIT_RACK;
    assert(!wait_at(&t, a, &b, 2) && t.state.progress > 100);
    b.input = 0;
    assert(!wait_at(&t, a, &b, 2) && t.state.progress == 0);
    a.x += 12;
    a.input = ACTION_PULL;
    assert(wait_at(&t, a, &b, 3) == 1 && t.state.awards == 2);
    trip_start(&t, JOB_SURVEY, 0);
    for (int i = 0; i < 4; i++) {
        assert(t.state.stage == i);
        Driver d = arrive(&t), other = {0};
        assert(trip_tick(&t, i % 2 ? d : other, i % 2 ? &other : &d, .016f));
        assert(t.state.actor == (i == 3 ? 1 : 0));
        if (i < 3) {
            Logbook saved = {0};
            trip_store(&t, &saved, 71);
            uint8_t awards = t.state.awards;
            trip_resume(&t, &saved, 71);
            assert(!t.state.awards);
            t.state.awards = awards;
        }
    }
    assert(t.state.awards == 6);
    trip_start(&t, JOB_PHOTO, 0);
    assert(!trip_tick(&t, a, &b, .016f));
    b.input = ACTION_PHOTO;
    assert(trip_tick(&t, a, &b, .016f) && t.state.awards == 14);
    assert(!world_animal_rare(VALLEY_DEER));
    assert(world_animal_rare(BALD_EAGLE) && world_animal_rare(BIGFOOT));
    Trip guest = {0};
    guest.input = ACTION_PHOTO;
    assert(trip_follow(&guest, t.state) && guest.input == 0);
    assert(!trip_follow(&guest, t.state));
    trip_start(&t, JOB_ASCENT, 0);
    a = arrive(&t);
    b = a;
    b.x += 50;
    assert(!wait_at(&t, a, &b, 2));
    b.x = a.x + 10;
    assert(wait_at(&t, a, &b, 2) == 1 && t.state.awards == 30);
    trip_depart(&t);
    assert(!t.state.awards);
    trip_start(&t, JOB_ASCENT, 0);
    assert(wait_at(&t, a, NULL, 2) == 1 && !t.state.awards);
}
static void garage(void) {
    Logbook book = {0};
    assert(!fit(&book, -1) && !fit(&book, 6));
    for (int i = 0; i < 6; i++) {
        for (int k = 0; k < 6; k++) {
            Logbook copy = book;
            assert(fit(&copy, k) == (i >= cost(k)));
        }
        book.badges |= 1 << i;
    }
    static Vtx mesh[MODEL_CAP];
    int peak = 0;
    for (int rig = 0; rig < RIG_COUNT; rig++)
        for (int kit = 0; kit < 16; kit++) {
            Truck truck = {.rig = rig, .kit = kit, .lights = true, .winching = true, .steer = .32f};
            Truck partner = {.z = 9};
            int n = truck_model(mesh, &truck, false, true);
            n = tow_model(mesh, n, &truck, &partner);
            assert(n + 198 < MODEL_CAP);
            if (n > peak) peak = n;
            for (int k = 0; k < n; k++)
                assert(isfinite(mesh[k].x + mesh[k].y + mesh[k].z));
        }
    printf("48 truck builds with tow and lights, peak %d vertices before spray\n", peak);
}
static void interrupted_save(void) {
    char dir[] = "/tmp/slowtrail-trip-XXXXXX";
    assert(mkdtemp(dir));
    char path[128], bak[136];
    snprintf(path, sizeof path, "%s/logbook.bin", dir);
    snprintf(bak, sizeof bak, "%s.bak", path);
    Logbook b = {.badges = 1, .rig = RIG_SCOUT, .job = JOB_SUPPLY, .stage = 1, .region = -3, .seed = 71},
            out = {0};
    assert(book_save(path, &b));
    b.badges = 3;
    b.kit = KIT_TYRES;
    assert(book_save(path, &b));
    assert(book_load(path, &out) && out.kit == KIT_TYRES && out.badges == 3);
    b.kit = KIT_CARGO;
    assert(!book_save(path, &b));
    FILE *f = fopen(path, "wb");
    assert(f && fputc(0, f) == 0 && !fclose(f));
    assert(book_load(path, &out) && out.badges == 1 && out.region == -3);
    assert(book_save(path, &out) && book_load(path, &b));
    remove(path);
    remove(bak);
    Truck car = {0};
    park(&car, 0, 0, 0);
    SaveData legacy = snapshot(&car, .35), drive = {0};
    assert(save_write(path, &legacy));
    assert(checkpoint_load(path, &drive, &out) && out.job == JOB_NONE);
    b = (Logbook){.job = JOB_SUPPLY, .region = -3, .stage = 1};
    assert(checkpoint_save(path, &legacy, &b));
    assert(checkpoint_load(path, &drive, &out) && out.job == JOB_SUPPLY && out.region == -3 &&
           out.stage == 1);
    assert(save_load(bak, &drive));
    b.job = JOB_SURVEY;
    b.stage = 2;
    assert(checkpoint_save(path, &legacy, &b));
    assert(checkpoint_load(path, &drive, &out) && out.job == JOB_SURVEY && out.stage == 2);
    FILE *partial = fopen(path, "wb");
    assert(partial && fputc(0, partial) == 0 && !fclose(partial));
    assert(checkpoint_load(path, &drive, &out) && out.job == JOB_SUPPLY && out.stage == 1);
    remove(path);
    remove(bak);
    rmdir(dir);
}
int main(void) {
    world_init(71, 1);
    world_warm(0, 0);
    for (int r = -8; r <= 8; r++)
        cargo(r);
    jobs_test();
    garage();
    interrupted_save();
    world_free();
    puts("5 trips, 17 districts, guest departure, save recovery, equipment and unlocks passed");
}
