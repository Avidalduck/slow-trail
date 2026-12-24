#define _POSIX_C_SOURCE 200809L
#include "trip.h"
#include "model.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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
static void cargo_slots(void) {
    // Exercise every roster, including holes left by a guest departure.
    for (unsigned guests = 0; guests < (1u << (NET_PLAYERS - 1)); guests++) {
        unsigned group = (1u << 1) | (guests << 2);
        for (int owner = 1; owner <= NET_PLAYERS; owner++) {
            if (!(group & (1u << owner))) continue;
            Trip t = {0};
            trip_start(&t, JOB_SUPPLY, -3600);
            Driver lead = arrive(&t);
            lead.kit = KIT_RACK;
            lead.upright = owner == 1;
            NetPose p = {.x = lead.x, .z = lead.z, .trip = t.state, .kit = KIT_RACK};
            const NetPose *peers[NET_PLAYERS + 1] = {0};
            peers[owner] = &p;
            assert(!trip_host_group(&t, lead, peers, group, .1f));
            assert(t.state.actor == owner && t.state.progress);
            // Every other driver now offers to load. Keep the original hold.
            lead.upright = true;
            for (int s = 2; s <= NET_PLAYERS; s++)
                peers[s] = &p;
            for (int i = 0; i < 4; i++)
                assert(trip_host_group(&t, lead, peers, group, .1f) == (i == 3));
            assert(has_cargo(&t.state, owner));
            for (int s = 1; s <= NET_PLAYERS; s++) {
                // A checkpoint becomes a solo trip on that same handheld.
                Logbook save = {0};
                trip_store_slot(&t, &save, 71, s);
                assert(save.job == JOB_SUPPLY && save.stage == (s == owner));
                Trip solo;
                trip_resume(&solo, &save, 71);
                assert(has_cargo(&solo.state, 1) == (s == owner));
                if (s == owner || s == 1) continue;
                Trip changed = t;
                trip_depart_slot(&changed, s);
                assert(has_cargo(&changed.state, owner));
            }
            Logbook host = {0};
            trip_store(&t, &host, 71);
            assert(host.stage == (owner == 1));
            Trip solo = t;
            trip_depart(&solo);
            assert(solo.state.stage == (owner == 1));
            if (owner != 1) {
                char hint[96], label[8];
                snprintf(label, sizeof label, "P%d", owner);
                trip_hint(&t.state, lead, 1, hint, sizeof hint);
                assert(strstr(hint, label));
            }
            lead = arrive(&t);
            lead.upright = owner != 1;
            p = (NetPose){.trip = t.state, .x = lead.x, .z = lead.z};
            peers[owner] = NULL;
            for (int i = 0; i < 20; i++)
                assert(!trip_host_group(&t, lead, peers, group, .1f));
            assert(has_cargo(&t.state, owner) && !t.state.progress);
            lead.upright = true;
            peers[owner] = &p;
            for (int i = 0; i < 16; i++)
                trip_host_group(&t, lead, peers, group, .1f);
            assert(t.state.stage == JOB_DONE && t.state.actor == owner);
            for (int s = 2; s <= NET_PLAYERS; s++)
                assert(t.credits[s] == !!(group & (1u << s)));
            trip_depart(&t);
            assert(t.state.stage == JOB_DONE && !t.state.awards);
            for (int s = 2; s <= NET_PLAYERS; s++)
                assert(!t.credits[s]);
        }
    }
}

static void simultaneous(void) {
    Trip t = {0};
    trip_start(&t, JOB_RESCUE, 0);
    Driver a = arrive(&t);
    a.x += 10;
    NetPose b = {.trip = t.state, .x = a.x, .z = a.z};
    b.trip.actions = ACTION_PULL;
    const NetPose *peers[NET_PLAYERS + 1] = {[2] = &b, [3] = &b, [4] = &b};
    unsigned group = (1u << 1) | (1u << 3) | (1u << 4);
    // P2 has a buffered sample but has already left. P3 beats P4.
    for (int i = 0; i < 22; i++)
        assert(!trip_host_group(&t, a, peers, group, .1f));
    assert(t.state.actor == 3 && t.state.progress > 190);
    a.input = ACTION_PULL;
    assert(!trip_host_group(&t, a, peers, group, .1f) && t.state.actor == 3);
    peers[3] = NULL;
    assert(!trip_host_group(&t, a, peers, group, .1f));
    assert(t.state.actor == 1 && t.state.progress < 10);
    a.input = 0;
    assert(!trip_host_group(&t, a, peers, group, .1f) && t.state.actor == 4);
    trip_depart_slot(&t, 4);
    assert(!t.held && !t.state.progress && !t.state.actor);

    // Mismatched trip echoes cannot claim a photograph on a replay.
    trip_start(&t, JOB_PHOTO, 0);
    b.flags = NET_FIXED;
    b.trip.actions = ACTION_PHOTO;
    assert(!trip_host_group(&t, a, peers, group, .1f));
    b.trip = t.state;
    b.trip.actions = ACTION_PHOTO;
    b.trip.region++;
    assert(!trip_host_group(&t, a, peers, group, .1f));
    b.trip.region--;
    b.trip.stage++;
    assert(!trip_host_group(&t, a, peers, group, .1f));
    b.trip.stage--;
    b.flags = NET_STAGING;
    assert(!trip_host_group(&t, a, peers, group, .1f));
    b.flags = NET_FIXED;
    assert(trip_host_group(&t, a, peers, group, .1f));
    assert(t.state.actor == 4 && !t.credits[2] && t.credits[3] == 8 && t.credits[4] == 8);
    trip_start(&t, JOB_PHOTO, 0);
    assert(!trip_host_group(&t, a, peers, group, .1f));
    trip_depart(&t);
    a = (Driver){.input = ACTION_PHOTO};
    assert(trip_host_group(&t, a, NULL, 0, .1f) && t.state.actor == 1 && !t.state.awards);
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
    printf("%d truck builds with tow and lights, peak %d vertices before spray\n", RIG_COUNT * 16, peak);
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
    // A real checkpoint written during a four-player supply run carries
    // the crate back to solo only on the carrier's handheld.
    Trip shared = {.state = {.job = JOB_SUPPLY, .region = -3, .stage = 1, .actor = 4}};
    for (int s = 1; s <= NET_PLAYERS; ++s) {
        trip_store_slot(&shared, &b, legacy.seed, s);
        assert(checkpoint_save(path, &legacy, &b) && checkpoint_load(path, &drive, &out));
        Trip solo;
        trip_resume(&solo, &out, drive.seed);
        assert(solo.state.job == JOB_SUPPLY && solo.state.region == -3);
        assert(has_cargo(&solo.state, 1) == (s == 4));
    }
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
    cargo_slots();
    simultaneous();
    garage();
    interrupted_save();
    world_free();
    puts("5 trips, 17 districts, all rosters and cargo owners, simultaneous actions and saves passed");
}
