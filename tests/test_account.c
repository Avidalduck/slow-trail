#define _POSIX_C_SOURCE 200809L
#include "save.h"
#include "trip.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void services(void) {
    Account a = START_ACCOUNT;
    assert(!dealer(&a, RIG_BUGGY) && !dealer(&a, RIG_COUNT));
    assert(service(&a, BUY_CAN, 0, false, true).error);
    assert(service(&a, FILL_CANS, 0, true, true).error);
    assert(service(&a, BUY_CAN, 0, true, false).cost == 40 && a.cash == 120 && !a.cans);
    for (int i = 0; i < 3; ++i)
        assert(!service(&a, BUY_CAN, 0, true, true).error);
    deposit(&a, 75);
    assert(service(&a, BUY_CAN, 0, true, true).error && a.cash == 75);
    assert(service(&a, FILL_CANS, 0, true, true).amount == 3000 && a.cash == 45);
    assert(service(&a, USE_CAN, 0, false, true).error);
    a.tank = 3997;
    assert(service(&a, USE_CAN, 0, false, true).amount == 3 && a.reserve == 2997 && a.tank == 4000);
    a.tank = 0;
    assert(service(&a, CALL_OUT, 0, false, true).error);
    assert(service(&a, USE_CAN, 0, false, true).amount == 1000 && a.reserve == 1997);
    assert(service(&a, FILL_CANS, 0, true, true).cost == 11 && a.cash == 34);
    a.cash = 3;
    assert(service(&a, FILL_TANK, 0, true, true).amount == 300 && a.tank == 1300 && !a.cash);
    assert(service(&a, FILL_TANK, 0, true, true).error);
    for (int i = 1; i < JOB_COUNT; i++) {
        unsigned before = a.cash;
        assert(job_pay(&a, i) == job_price(i) && a.cash > before);
        assert(!job_pay(&a, i) && a.cash == before + job_price(i));
    }
    assert(!job_pay(&a, JOB_NONE) && !job_pay(&a, JOB_COUNT));
    deposit(&a, UINT32_MAX);
    assert(a.cash == MAX_CASH);
    for (int i = RIG_BUGGY; i < RIG_COUNT; i++) {
        unsigned before = a.cash;
        assert(dealer(&a, i) && dealer(&a, i) && a.cash == before - rig_spec(i)->price);
        assert(account_valid(&a) && (a.owned & (1u << i)));
    }
    Meter m = {0};
    for (int i = 0; i < 500; i++)
        burn(&a, &m, &(Truck){0}, 1, 1, .05f);
    for (int i = 1; i < JOB_COUNT; i++)
        assert(job_pay(&a, i) == job_price(i));
    assert(a.metres == 500 && account_valid(&a));
}

static void upgrade(void) {
    char dir[] = "/tmp/slowtrail-accounts-XXXXXX";
    assert(mkdtemp(dir) && !chdir(dir));
    Logbook old = {.magic = 0x31425453u,
                   .seed = 71,
                   .badges = 31,
                   .sites = 63,
                   .rig = RIG_PICKUP,
                   .kit = 7,
                   .region = -3,
                   .job = JOB_SUPPLY,
                   .stage = 1,
                   .earned = 1,
                   .livery = 1};
    const char *file = "logbook.bin";
    Logbook b = {0}, restored;
    assert(book_inspect(file, &b) == SAVE_EMPTY);
    // 11.1 wrote the original 20-byte prefix and its checksum.
    uint32_t hash = 2166136261u;
    for (int i = 0; i < 20; i++)
        hash = (hash ^ ((unsigned char *)&old)[i]) * 16777619u;
    FILE *f = fopen(file, "wb");
    assert(f && fwrite(&old, 20, 1, f) == 1 && fwrite(&hash, 4, 1, f) == 1 && !fclose(f));
    assert(book_inspect(file, &b) == SAVE_READY && !memcmp(&b, &old, 20));
    Account *a = &b.account;
    assert(a->cash == 120 && a->tank == 4000 && !a->cans);
    assert(!service(a, BUY_CAN, -3, true, true).error && !service(a, FILL_CANS, -3, true, true).error);
    assert(!service(a, START_RUN, -3, true, true).error && job_pay(a, JOB_SURVEY) == 420);
    assert(dealer(a, RIG_BUGGY));
    b.rig = RIG_BUGGY;
    a->cash = a->tank = 0;
    a->haul = 449;
    a->metres = 998;
    assert(book_save(file, &b) && book_load("logbook.bin.bak", &restored));
    assert(!memcmp(&restored, &old, 20) && restored.account.cash == 120);
    assert(book_load(file, &restored) && !memcmp(&b, &restored, offsetof(Logbook, checksum)));
    world_init(71, true);
    SaveData d = snapshot(&(Truck){0}, .4);
    Logbook checkpoint;
    assert(checkpoint_save("slot", &d, &old) && checkpoint_load("slot", &d, &checkpoint));
    Trip trip;
    trip_resume(&trip, &checkpoint, 71);
    trip_store(&trip, &restored, 71);
    assert(!memcmp(&restored.account, a, sizeof *a));
    world_free();
    assert(book_save(file, &b));
    b.account.reserve = 3001;
    assert(!book_save(file, &b));
    f = fopen(file, "wb");
    assert(f && !fclose(f));
    assert(book_inspect(file, &restored) == SAVE_RECOVERED && !restored.account.cash &&
           !restored.account.tank);
    assert(!remove(file) && !rename("logbook.bin.bak", "logbook.bin.tmp"));
    assert(book_inspect(file, &restored) == SAVE_RECOVERED && restored.account.haul == 449);
    assert(!remove("logbook.bin.tmp") && !remove("slot") && !chdir("/") && !rmdir(dir));
}
int main(void) {
    services();
    upgrade();
    puts("Wallet, cooldowns, partial fills, 8 purchases, 11.1 migration, checkpoint and backup recovery "
         "OK");
}
