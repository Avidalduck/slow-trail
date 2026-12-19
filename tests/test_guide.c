#define _POSIX_C_SOURCE 200809L
#include "save.h"
#include "photos.h"
#include <stdlib.h>
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
static void group_photo(void) {
    Guide book = {0}, loaded = {0};
    PhotoFrame group = {.count = 3, .animals = 4, .primary = BULL_ELK};
    group.number[BULL_ELK] = 1;
    group.number[MEADOW_RABBIT] = 2;
    group.number[BALD_EAGLE] = 1;
    group.range[BULL_ELK] = 17.08f;
    group.range[MEADOW_RABBIT] = 10;
    group.range[BALD_EAGLE] = 41.37f;
    assert(guide_record_frame("book", &book, &group));
    assert(guide_load("book", &loaded) && !memcmp(&book, &loaded, sizeof book));
    assert(book.entry[BULL_ELK].photos == 1 && book.entry[MEADOW_RABBIT].photos == 1 &&
           book.entry[BALD_EAGLE].photos == 1 && book.entry[BALD_EAGLE].closest_cm == 4137);
    assert(!book.entry[VALLEY_DEER].photos);
    /* A bad last subject or unavailable SD must not record a partial photo. */
    group.range[BALD_EAGLE] = NAN;
    assert(!guide_record_frame("book", &book, &group));
    group.range[BALD_EAGLE] = 33;
    group.range[BULL_ELK] = 20;
    assert(!guide_record_frame("absent/book", &book, &group));
    assert(!guide_record_frame("book", &book, &(PhotoFrame){0}));
    assert(!memcmp(&book, &loaded, sizeof book));
    assert(guide_record_frame("book", &book, &group));
    assert(book.entry[BULL_ELK].photos == 2 && book.entry[MEADOW_RABBIT].photos == 2 &&
           book.entry[BALD_EAGLE].photos == 2);
    assert(book.entry[BULL_ELK].closest_cm == 1708 && book.entry[BALD_EAGLE].closest_cm == 3300);
    /* The single backup is the complete previous frame, not an intermediate count. */
    Guide previous;
    assert(guide_load("book.bak", &previous) && !memcmp(&previous, &loaded, sizeof previous));
    assert(!unlink("book") && !unlink("book.bak"));
}

int main(void) {
    char path[] = "/tmp/trail-guide-XXXXXX";
    assert(mkdtemp(path) && !chdir(path));
    group_photo();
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
    assert(guide_load("guide", &loaded) && loaded.entry[ANIMAL_KINDS - 1].photos == 2);
    assert(loaded.entry[BIGFOOT].photos == 3);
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
