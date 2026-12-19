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
int main(void) {
    char temp[] = "/tmp/slowtrail-XXXXXX";
    assert(mkdtemp(temp) && chdir(temp) == 0);
    Truck t = {.distance = 1234567, .x = -300, .z = 75000, .yaw = 1, .low = true};
    world_init(33, true);
    world_remember_cabin(10, 300);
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
    printf("%zu truncated or mutated saves rejected, backup and write failures passed\n",
           2 * sizeof first);
    return 0;
}
