#define _POSIX_C_SOURCE 200809L
#include "profiles.h"
#include "rally.h"
#include "photos.h"
#include "survey.h"
#include "formation.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void put(const char *path) {
    FILE *f = fopen(path, "wb");
    assert(f && fputs("incomplete", f) >= 0 && !fclose(f));
}

static void old_drive(void) {
    const WorldFiles *f = world_files;
    WorldSlot slots[WORLD_COUNT];
    SaveData s;
    /* No directories or save files until the player explicitly creates a world. */
    profile_scan(slots);
    for (int i = 0; i < WORLD_COUNT; i++)
        assert(slots[i].status == SAVE_EMPTY);
    assert(access(SAVE_ROOT, F_OK) && !profile_create(-1, 1, true, &s) &&
           !profile_create(3, 1, true, &s));
    assert(profile_mkdir(f));
    world_init(71, true);
    SaveData original = snapshot(&(Truck){.distance = 3425, .x = 1, .z = 2, .lights = true}, .38);
    world_free();
    assert(save_write(SAVE_ROOT "/alpine.bin", &original));
    profile_scan(slots);
    assert(slots[0].status == SAVE_READY && !memcmp(&original, &slots[0].save, sizeof original));
    assert(!profile_create(0, 123, true, &s));
    assert(!rename(f->drive, SAVE_ROOT "/alpine.bin.bak"));
    profile_scan(slots);
    assert(slots[0].status == SAVE_RECOVERED && slots[0].save.distance == 3425);
    put(f->drive);
    assert(save_inspect(f->drive, &s) == SAVE_RECOVERED && s.lights);
    assert(!profile_create(0, 0, true, &s));
    assert(!unlink(SAVE_ROOT "/alpine.bin.bak"));
    assert(save_inspect(f->drive, &s) == SAVE_BLOCKED && !profile_create(0, 1, true, &s));
    assert(!rename(f->drive, SAVE_ROOT "/alpine.bin.tmp"));
    assert(save_inspect(f->drive, &s) == SAVE_BLOCKED && !profile_create(0, 1, true, &s));
    assert(!unlink(SAVE_ROOT "/alpine.bin.tmp"));
    /* A bad entry in one slot cannot claim another, even on failed creation. */
    put(world_files[2].dir);
    profile_scan(slots);
    assert(slots[2].status == SAVE_BLOCKED && slots[1].status == SAVE_EMPTY);
    assert(!profile_create(2, 1, true, &s));
    assert(!unlink(world_files[2].dir));
}

static void independent(void) {
    WorldSlot slots[WORLD_COUNT];
    SaveData drive[WORLD_COUNT], got;
    float road[WORLD_COUNT];
    char photos[WORLD_COUNT][64];
    for (int i = WORLD_COUNT - 1; i >= 0; i--) {
        const WorldFiles *f = &world_files[i];
        /* Simulate identical timer readings on all three launches. */
        assert(profile_create(i, 42, true, &drive[i]));
        profile_scan(slots);
        for (int j = 0; j < WORLD_COUNT; j++)
            assert(slots[j].status == (j < i ? SAVE_EMPTY : SAVE_READY));
        world_init(drive[i].seed, true);
        road[i] = world_trail(830).x;
        world_free();
        for (int j = i + 1; j < WORLD_COUNT; j++) {
            assert(drive[i].seed != drive[j].seed && road[i] != road[j]);
            assert(drive[i].z != drive[j].z);
        }
        Logbook book = {.sites = 1u << i, .region = i + 1, .seed = drive[i].seed};
        assert(book_save(f->book, &book));
        uint8_t parts = 1u << i;
        assert(parts_save(f->parts, &parts) && parts == (1u << i));
        Guide guide = {0};
        assert(guide_record(f->guide, &guide, i, 12.f));
        assert(photo_path(f->dir, photos[i], sizeof photos[i]) == 1);
        put(photos[i]);
        /* Even if two profiles visit the same host map the fog is private. */
        assert(survey_open(f->survey, 71) && survey_visit(i * 500, 0) && survey_save());
        for (int j = 0; j < CHECKPOINT_COUNT; j++) {
            book.region = i * 10 + j;
            SaveData travel = drive[i];
            save_mark_world(&travel, j);
            assert(checkpoint_save(f->checkpoint[j], &travel, &book));
        }
    }
    profile_scan(slots);
    for (int i = 0; i < WORLD_COUNT; i++) {
        const WorldFiles *f = &world_files[i];
        Logbook book;
        uint8_t parts;
        Guide guide;
        assert(slots[i].status == SAVE_READY && !memcmp(&drive[i], &slots[i].save, sizeof got));
        assert(!profile_create(i, i, true, &got));
        assert(parts_load(f->parts, &parts) && parts == (1u << i));
        assert(guide_load(f->guide, &guide));
        assert(survey_open(f->survey, 71));
        for (int j = 0; j < WORLD_COUNT; j++) {
            assert(survey_seen(j * 500, 0) == (i == j));
            assert(guide.entry[j].photos == (i == j));
        }
        assert(book_load(f->book, &book) && book.sites == (1u << i) && book.seed == drive[i].seed);
        for (int j = 0; j < CHECKPOINT_COUNT; j++) {
            assert(checkpoint_load(f->checkpoint[j], &got, &book) && got.seed == drive[i].seed &&
                   book.region == i * 10 + j && save_world(&got, i) == j &&
                   save_drag(&got) == save_drag(&drive[i]));
            assert(!unlink(f->checkpoint[j]));
        }
        char path[64];
        assert(photo_path(f->dir, path, sizeof path) == 2 && !unlink(photos[i]));
        snprintf(path, sizeof path, "%s.00000047", f->survey);
        assert(!unlink(path));
        snprintf(path, sizeof path, "%s.bak", f->parts);
        assert(!unlink(path) && !unlink(f->parts));
        assert(!unlink(f->drive) && !unlink(f->guide) && !unlink(f->book));
    }
}

static void starts(void) {
    /* Drive away at full throttle without touching reset, including on the
     * red rock approach. Warm near tiles and actual collision data. */
    for (int i = 0; i < WORLD_COUNT; i++)
        for (unsigned trial = 0; trial < 64; trial++) {
            SaveData s;
            assert(profile_create(i, trial * 0xbee17au, true, &s));
            assert(s.seed && s.seed != 71 && s.cabin_count == 1 && save_drag(&s));
            assert(biome_world() == i && save_world(&s, i) == i);
            SaveData travel = s;
            save_mark_world(&travel, (i + 1) % 3);
            assert(save_world(&travel, i) == (i + 1) % 3 && save_drag(&s) == save_drag(&travel));
            assert(save_under_bridge(&s) == save_under_bridge(&travel));
            world_init(s.seed, true);
            world_update(s.x, s.z);
            Truck t = {.drag = true, .low = s.low_gear};
            park(&t, s.x, s.z, s.yaw);
            assert(!formations_wall(t.x, t.z, t.y, sinf(t.yaw), cosf(t.yaw)));
            assert(!formations_solid(t.x, t.z) && t.low == (i == 1));
            if (i == 1) assert(world_redrock(s.x, s.z) > .8f);
            if (i == 2) assert(t.y > 300);
            for (int frame = 0; frame < 125; frame++)
                drive_step(&t, (Controls){.throttle = 1}, 1.f / 60);
            assert(isfinite(t.y) && !t.tipped && !t.floating && hypotf(t.x - s.x, t.z - s.z) > 4);
            if (trial < 4) {
                t.tipped = true;
                t.roll = 3.14f;
                float x = t.x, z = t.z, heading = t.yaw;
                assert(right_truck(&t, 0, NULL, NULL) && !t.tipped && world_seed() == s.seed);
                assert(t.x == x && t.z == z && t.yaw == heading);
                assert(hypotf(t.x - s.x, t.z - s.z) < 30);
                if (i == 1) assert(world_redrock(t.x, t.z) > .8f);
                if (i == 2) assert(t.y > 300);
                SaveData parked = snapshot(&t, s.time_of_day), loaded;
                assert(save_write(world_files[i].drive, &parked));
                assert(save_load(world_files[i].drive, &loaded));
                assert(loaded.seed == s.seed && loaded.x == t.x && loaded.z == t.z);
                char backup[80];
                snprintf(backup, sizeof backup, "%s.bak", world_files[i].drive);
                assert(!unlink(backup));
            }
            world_free();
            assert(!unlink(world_files[i].drive));
        }
}
int main(void) {
    char temp[] = "/tmp/slowtrail-profiles-XXXXXX";
    assert(mkdtemp(temp) && !chdir(temp) && !mkdir("sdmc:", 0700));
    old_drive();
    assert(camera_inverted());
    assert(camera_set_inverted(false) && !camera_inverted());
    independent();
    assert(!camera_inverted() && camera_set_inverted(true) && camera_inverted());
    starts();
    for (int i = WORLD_COUNT - 1; i >= 0; i--)
        assert(!rmdir(world_files[i].dir));
    assert(!rmdir("sdmc:/3ds") && !rmdir("sdmc:") && !chdir("/") && !rmdir(temp));
    puts("Profiles: three empty slots, legacy recovery, isolated progress, nine checkpoints and 192 "
         "drive-offs passed.");
}
