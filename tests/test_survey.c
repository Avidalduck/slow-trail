#define _POSIX_C_SOURCE 200809L
#include "survey.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#define FIRST "map.00000047"
#define SECOND FIRST ".bak"

static long disk_size(const char *name) {
    struct stat st;
    assert(!stat(name, &st));
    return st.st_size;
}

static void brush(void) {
    /* Negative and positive tile edges, subcell offsets, outer world limit. */
    float pos[] = {-10000000, -321, -319.2f, -10, -.1f, 0, 2.4f, 319.8f, 320, 9999999, 10000000};
    for (unsigned k = 0; k < sizeof pos / sizeof *pos; ++k) {
        float x = pos[k], z = -x;
        assert(survey_open(NULL, 71));
        assert(!survey_light(x, z) && survey_visit(x, z) && !survey_visit(x, z));
        assert(survey_seen(x, z));
        for (int a = 0; a < 64; ++a) {
            float dx = cosf(a * .09817477f), dz = sinf(a * .09817477f), last = 1;
            for (int r = 0; r <= 180; ++r) {
                float v = survey_light(x + r * dx, z + r * dz);
                assert(v >= 0 && v <= 1 && fabsf(last - v) < .1f);
                if (r <= 45) assert(v == 1);
                if (r == 49) assert(v > .99f && !survey_seen(x + r * dx, z + r * dz));
                if (r <= 60) assert(v > .99f);
                if (r == 100) assert(v > .25f && v < .95f);
                if (r >= 160) assert(!v);
                last = v;
            }
        }
    }
    assert(!survey_visit(NAN, 0) && !survey_visit(0, INFINITY) && !survey_visit(-1.1e7f, 0));
    assert(!survey_light(NAN, 0) && !survey_light(-INFINITY, 0));
    assert(!survey_seen(NAN, 0) && !survey_seen(0, INFINITY));
    assert(survey_save() && access(FIRST, F_OK));
}

static void gate(void) {
    float x = -311.5f, z = 329.5f;
    assert(survey_open("map", 71) && survey_visit(x, z - 49));
    assert(survey_light(x, z) == 1 && !survey_seen(x, z));
    assert(survey_save() && survey_open("map", 71) && !survey_seen(x, z));
    assert(survey_visit(x, z - 3) && survey_seen(x, z));
    assert(survey_save() && survey_open("map", 71) && survey_seen(x, z));
    assert(!survey_visit(x, z - 49) && survey_seen(x, z));
    assert(survey_open(NULL, 72) && !survey_seen(x, z) && survey_visit(0, 0) && survey_save());
    assert(survey_open("map", 71) && survey_seen(x, z) && !survey_seen(0, 0));
    assert(survey_open("map", 72) && !survey_seen(x, z));
    assert(!survey_seen(0, 0) && access("map.00000048", F_OK));
    assert(!unlink(FIRST) && !unlink(SECOND));
}

static void drives(void) {
    /* Interleave two 128 km drives. No line may appear between trucks or
     * between a checkpoint and a remote rescue. */
    assert(survey_open("map", 71));
    for (int i = -64000; i <= 64000; i += 5) {
        survey_visit(0, i);
        survey_visit(9600160, i - 9500000);
        if (!i) {
            assert(survey_save() && survey_open("map", 71));
            assert(survey_light(0, -64000) == 1 && !survey_light(0, 1000));
        }
    }
    assert(survey_save());
    long n = disk_size(SECOND);
    assert(n < 180000 && n > disk_size(FIRST));
    assert(survey_open("map", 72) && !survey_light(0, 0));
    assert(survey_visit(-7000, 0) && survey_save());
    assert(survey_open("map", 71) && !survey_light(-7000, 0));
    float fringe = survey_light(-100, 0);
    assert(fringe > 0 && fringe < 1);
    for (int i = 64000; i >= -64000; i -= 5) {
        assert(survey_light(0, i) == 1 && survey_light(9600160, i - 9500000) == 1);
        assert(survey_seen(0, i) && !survey_seen(49, i));
        assert(!survey_light(200, i) && !survey_light(4800080, i - 4750000));
        assert(!survey_visit(0, i) && !survey_visit(9600160, i - 9500000));
    }
    /* A clean save must not replace even the older of the two copies. */
    assert(survey_save() && disk_size(FIRST) < n);
    assert(survey_open("map", 71) && survey_light(-100, 0) == fringe);
    assert(survey_open("map", 72) && survey_light(-7000, 0) == 1);
    assert(!unlink("map.00000048") && !unlink(FIRST) && !unlink(SECOND));
    printf("Two 128 km drives and returns retained in %ld bytes per full snapshot\n", n);
}

static void fixture(const unsigned char *data, size_t n) {
    FILE *f = fopen(FIRST, "wb");
    assert(f && fwrite(data, 1, n, f) == n && !fclose(f));
}

static void storage(void) {
    assert(survey_open("map", 71) && survey_visit(160, 160) && survey_save());
    unsigned char data[256] = {0};
    FILE *f = fopen(FIRST, "rb");
    assert(f);
    size_t n = fread(data, 1, sizeof data, f);
    assert(n && n < sizeof data && !fclose(f));
    for (size_t i = 0; i < n; ++i) {
        fixture(data, i);
        assert(!survey_open("map", 71) && !survey_light(160, 160));
        data[i] ^= 128;
        fixture(data, n);
        assert(!survey_open("map", 71) && !survey_light(160, 160));
        data[i] ^= 128;
    }
    fixture(data, n + 1);
    assert(!survey_open("map", 71) && survey_visit(0, 0) && !survey_save());
    assert(disk_size(FIRST) == (long)n + 1 && access(SECOND, F_OK));
    fixture(data, n);
    assert(!rename(FIRST, "map.00000048"));
    assert(!survey_open("map", 72) && !survey_light(160, 160));
    assert(!rename("map.00000048", FIRST));
    /* Simulate an unreadable second file which becomes accessible again. */
    assert(!mkdir(SECOND, 0700) && !survey_open("map", 71));
    assert(survey_light(160, 160) == 1 && survey_visit(-3000, 0));
    assert(!rmdir(SECOND) && !survey_save() && access(SECOND, F_OK));
    assert(survey_open("map", 71) && survey_visit(-7000, 0));
    assert(!mkdir(SECOND, 0700) && !survey_save() && survey_light(-7000, 0) == 1);
    assert(!rmdir(SECOND) && survey_save() && survey_open("map", 71));
    assert(survey_light(-7000, 0) == 1 && survey_light(160, 160) == 1);
    assert(!truncate(SECOND, 17) && survey_open("map", 71));
    assert(!survey_light(-7000, 0) && survey_light(160, 160) == 1);
    assert(survey_visit(-3000, -50) && survey_save());
    assert(survey_visit(-8000, 8000) && survey_save());
    assert(!truncate(FIRST, 21) && survey_open("map", 71));
    assert(!survey_light(-8000, 8000) && survey_light(-3000, -50) == 1);
    assert(!unlink(FIRST) && !unlink(SECOND));
    assert(survey_open("absent/map", 71) && survey_visit(300, 500) && !survey_save());
}

static void capacity(void) {
    assert(survey_open("map", 71));
    /* Three distinct keys in a single bucket. Retire the middle key. */
    assert(survey_visit(160, 160) && !survey_light(1338080, 160));
    assert(survey_visit(1338080, 160) && !survey_light(2164960, 160));
    assert(survey_visit(2164960, 160));
    for (int i = 1; i <= 2045; ++i)
        assert(survey_visit(160 - i * 320, 160));
    assert(!survey_visit(160, 160) && survey_save());
    assert(survey_open("map", 71) && survey_visit(480, 160));
    assert(!survey_light(1338080, 160));
    assert(survey_light(160, 160) == 1 && survey_light(2164960, 160) == 1);
    assert(survey_save() && disk_size(FIRST) == disk_size(SECOND));
    assert(survey_open("map", 71) && !survey_light(1338080, 160));
    for (int i = 1; i <= 2045; ++i) {
        assert(survey_light(160 - i * 320, 160) == 1);
        assert(!survey_light(-i * 320, 160));
    }
    assert(!unlink(FIRST) && !unlink(SECOND));
}

int main(void) {
    char temp[] = "/tmp/slowtrail-survey-XXXXXX";
    assert(mkdtemp(temp) && !chdir(temp));
    brush();
    gate();
    drives();
    storage();
    capacity();
    assert(!chdir("/") && !rmdir(temp));
    puts("Survey feather, signed bounds, seed isolation, damage, retry, collisions and eviction passed");
    return 0;
}
