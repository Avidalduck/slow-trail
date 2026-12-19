#define _POSIX_C_SOURCE 200809L
#include "save.h"
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <assert.h>
#include <string.h>
#include <math.h>

static void fixture(SaveData *s, size_t n) {
    FILE *file = fopen("state", "wb");
    assert(file && fwrite(s, 1, n, file) == n && fclose(file) == 0);
}
/* Unmodified 296-byte alpine.bin from the previous version 2 build.
 * Exercise an actual old checksum and the zeroed options bytes without
 * recomputing them through the implementation under test. */
static void legacy(void) {
    static const unsigned char raw[296] = {
        [0] = 0x52, 0x54, 0x4c, 0x53,  /* magic */
        [4] = 2, [8] = 71,            /* version and seed */
        [12] = 0x00, 0x40, 0x57, 0xc4, 0x00, 0x00, 0x8c, 0xc3,
        [20] = 0xce, 0x53, 0xfb, 0x3f, 0x5c, 0x8f, 0xc2, 0x3e,
        [33] = 1,                     /* cabin count */
        [36] = 0xae, 0xd4, 0x91, 0xc0,
        [164] = 0x00, 0x00, 0xc0, 0x41,
        [292] = 0x42, 0x2a, 0xa3, 0x14,
    };
    FILE *f = fopen("alpine.bin", "wb");
    assert(f && fwrite(raw, 1, sizeof raw, f) == sizeof raw && !fclose(f));
    SaveData got;
    assert(save_load("alpine.bin", &got));
    assert(got.seed == 71 && got.x == -861 && got.z == -280 && got.cabin_count == 1 &&
           got.cabin_z[0] == 24);
    assert(save_drag(&got) && !save_lights(&got));
    assert(!unlink("alpine.bin"));
}

/* Each manual slot and the autosave use their own file and backup.
 * The field guide must survive a rollback to an older drive. */
static void slots(void) {
    static const char *const paths[] = {"alpine.bin", "slot1.bin", "slot2.bin", "slot3.bin"};
    SaveData saved[4], got;
    for (int i = 0; i < 4; i++) {
        Truck t = {.low = i == 0 || i == 3,
                   .distance = 500.f * i,
                   .x = 25.f * i,
                   .z = 300.f * i,
                   .lights = (i & 1) != 0,
                   .drag = (i & 2) != 0};
        saved[i] = snapshot(&t, .125 * (i + 1));
        assert(!save_load(paths[i], &got));
        assert(save_write(paths[i], &saved[i]));
    }
    Guide book = {0}, restored;
    assert(guide_record("guide.bin", &book, BALD_EAGLE, 21.8f));
    for (int i = 0; i < 4; i++) {
        assert(save_load(paths[i], &got));
        assert(!memcmp(&got, &saved[i], sizeof got));
        assert(save_drag(&got) == ((i & 2) != 0) && save_lights(&got) == ((i & 1) != 0));
    }
    assert(save_write(paths[2], &saved[1]));
    assert(save_load(paths[2], &got) && !memcmp(&got, &saved[1], sizeof got));
    assert(!save_drag(&got) && save_lights(&got));
    assert(!truncate(paths[2], 10));
    for (int i = 0; i < 4; i++) {
        assert(save_load(paths[i], &got) && !memcmp(&got, &saved[i], sizeof got));
        assert(!unlink(paths[i]));
    }
    assert(guide_load("guide.bin", &restored) && !memcmp(&restored, &book, sizeof book));
    assert(!unlink("slot2.bin.bak") && !unlink("guide.bin"));
}

int main(void) {
    char temp[] = "/tmp/slowtrail-XXXXXX";
    assert(mkdtemp(temp) && chdir(temp) == 0);
    Truck t = {.distance = 1234567, .x = -300, .z = 75000, .yaw = 1, .low = true};
    world_init(33, true);
    world_remember_cabin(10, 300);
    legacy();
    slots();
    assert(snapshot(&t, 1. - 1e-9).time_of_day == 0);
    SaveData first = snapshot(&t, .52f), got = {0};
    assert(save_write("state", &first));
    assert(save_load("state", &got) && !memcmp(&first, &got, sizeof got));
    assert(got.distance == 1234567 && got.cabin_count == 2 && got.seed == 33 && got.low_gear);
    for (size_t i = 0; i < sizeof first; i++) {
        fixture(&first, i);
        assert(!save_load("state", &got));
        SaveData bad = first;
        ((unsigned char *)&bad)[i] ^= 0x80;
        fixture(&bad, sizeof bad);
        assert(!save_load("state", &got));
    }
    fixture(&first, sizeof first);
    FILE *extra = fopen("state", "ab");
    assert(extra && fputc(1, extra) == 1 && fclose(extra) == 0);
    assert(!save_load("state", &got));
    assert(save_write("state", &first));
    t.x = 540;
    SaveData next = snapshot(&t, .53f);
    assert(save_write("state", &next));
    assert(save_load("state", &got) && got.x == 540);
    fixture(&next, 7);
    assert(save_load("state", &got) && got.x == -300);
    assert(save_write("state", &next) && save_load("state", &got) && got.x == 540);
    assert(!save_write("absent/dir", &first));
    t.x = NAN;
    SaveData bad = snapshot(&t, .5f);
    assert(!save_write("state", &bad));
    t.x = 50;
    bad = snapshot(&t, 1);
    assert(!save_write("state", &bad));
    world_remember_cabin(INFINITY, 2);
    bad = snapshot(&t, .46f);
    assert(!save_write("state", &bad));
    assert(save_load("state", &got) && got.x == 540);
    assert(unlink("state") == 0 && unlink("state.bak") == 0);
    assert(chdir("/") == 0 && rmdir(temp) == 0);
    world_free();
    printf("%zu damaged saves rejected, legacy, slot isolation, settings, backups and write failures "
           "passed\n",
           2 * sizeof first);
    return 0;
}
