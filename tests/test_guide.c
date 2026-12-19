#define _POSIX_C_SOURCE 200809L
#include "save.h"
#include <stdlib.h>
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
int main(void) {
    char path[] = "/tmp/trail-guide-XXXXXX";
    assert(mkdtemp(path) && !chdir(path));
    char pic[64];
    assert(!photo_path("missing", pic, sizeof pic));
    assert(!photo_path(".", pic, 4));
    for (int i = 1; i <= 100; i++) {
        assert(photo_path(".", pic, sizeof pic) == i);
        FILE *f = fopen(pic, "wb");
        assert(f && !fclose(f));
    }
    assert(!strcmp(pic, "./pic100.bmp"));
    assert(!unlink("pic07.bmp") && photo_path(".", pic, sizeof pic) == 7);
    for (int i = 1; i <= 100; i++) {
        snprintf(pic, sizeof pic, "pic%02d.bmp", i);
        if (i != 7) assert(!unlink(pic));
    }
    Guide first = {0}, loaded = {0};
    assert(!guide_load("guide", &first));
    for (int k = 0; k < ANIMAL_KINDS; k++) {
        assert(!first.entry[k].photos);
        assert(guide_record("guide", &first, k, 21.224f));
        assert(guide_record("guide", &first, k, 5.90f));
        assert(guide_record("guide", &first, k, 14.345f));
        assert(guide_load("guide", &loaded));
        assert(loaded.entry[k].photos == 3 && loaded.entry[k].closest_cm == 590);
        assert(!memcmp(&first, &loaded, sizeof first));
    }
    assert(!guide_record("missing/guide", &loaded, 1, 3));
    assert(!guide_record("guide", &loaded, ANIMAL_KINDS, 3));
    assert(!guide_record("guide", &loaded, 0, NAN));
    assert(!memcmp(&first, &loaded, sizeof first));
    FILE *f = fopen("guide", "wb");
    assert(f && fputc('x', f) == 'x' && !fclose(f));
    assert(guide_load("guide", &loaded) && loaded.entry[BIGFOOT].photos == 2);
    assert(!unlink("guide") && !unlink("guide.bak"));
    assert(!chdir("/") && !rmdir(path));
    for (int fps = 15; fps <= 60; fps += 15) {
        double day = .35;
        for (int i = 0; i < 900 * fps; i++)
            day = advance_day(day, 1.f / fps);
        assert(fabs(day - .35) < 1e-6);
    }
    puts("Guide progression, closest photo, write failure, backup and 15-minute clock passed");
}
