#include "save.h"
#include "rig.h"
#include "journey.h"
#include <stdio.h>
#include <string.h>
#include <math.h>

#define MAGIC 0x534c5452u
#define VERSION 2u
_Static_assert(sizeof(SaveData) == 296 && offsetof(SaveData, cabin_x) == 36,
               "Changing the alpine.bin version 2 layout requires migration");
static uint32_t digest(const void *s, size_t size) {
    const uint8_t *p = (const uint8_t *)s;
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < size; i++)
        h = (h ^ p[i]) * 16777619u;
    return h;
}
static uint32_t checksum(const SaveData *s) {
    return digest(s, offsetof(SaveData, checksum));
}
bool save_drag(const SaveData *s) {
    return !s->drag_off;
}
bool save_lights(const SaveData *s) {
    return s->lights != 0;
}
SaveData snapshot(const Truck *t, double clock) {
    SaveData s = {.magic = MAGIC,
                  .version = VERSION,
                  .seed = world_seed(),
                  .x = t->x,
                  .z = t->z,
                  .yaw = t->yaw,
                  .time_of_day = clock,
                  .distance = t->distance,
                  .low_gear = t->low,
                  .lights = t->lights,
                  .drag_off = !t->drag,
                  .cabin_count = world_cabin_count()};
    /* The on-disk clock is single precision. Round the last instant of
     * the day to midnight without accepting out-of-range input. */
    if (clock < 1. && s.time_of_day == 1.f) s.time_of_day = 0;
    for (int i = 0; i < s.cabin_count; i++)
        world_cabin_at(i, &s.cabin_x[i], &s.cabin_z[i]);
    s.checksum = checksum(&s);
    return s;
}
static bool valid(const SaveData *s) {
    if (s->magic != MAGIC || s->version != VERSION || s->checksum != checksum(s) || s->low_gear > 1 ||
        s->lights > 1 || s->drag_off > 1 || s->cabin_count > MAX_CABINS)
        return false;
    if (!(fabsf(s->x) <= 1e7f && fabsf(s->z) <= 1e7f && fabsf(s->yaw) <= 6.29f && s->time_of_day >= 0 &&
          s->time_of_day < 1 && s->distance >= 0 && s->distance < 1e10f))
        return false;
    for (int i = 0; i < s->cabin_count; i++)
        if (!(fabsf(s->cabin_x[i]) <= 1e7f && fabsf(s->cabin_z[i]) <= 1e7f)) return false;
    return true;
}
#define GUIDE_MAGIC 0x31475453u
_Static_assert(ANIMAL_KINDS <= GUIDE_SLOTS, "Extend the guide save format");
typedef struct {
    SaveData drive;
    int16_t region;
    uint8_t job, stage;
    uint32_t checksum;
} Checkpoint;
static bool valid_trip(int region, int job, int stage) {
    return region >= -3000 && region <= 3000 && job < JOB_COUNT &&
           stage <= (job == JOB_SURVEY   ? 3
                     : job == JOB_SUPPLY ? 1
                                         : 0);
}
typedef union {
    Checkpoint checkpoint;
    SaveData drive;
    Guide guide;
    Logbook book;
} Record;
#define BOOK_MAGIC 0x31425453u
static bool valid_record(const Record *r, size_t size) {
    if (size == sizeof(Checkpoint)) {
        const Checkpoint *c = &r->checkpoint;
        return c->checksum == digest(c, offsetof(Checkpoint, checksum)) && valid(&c->drive) &&
               valid_trip(c->region, c->job, c->stage);
    }
    if (size == sizeof(Logbook)) {
        const Logbook *b = &r->book;
        return b->magic == BOOK_MAGIC && b->checksum == digest(b, offsetof(Logbook, checksum)) &&
               b->rig < RIG_COUNT && b->kit < KIT_CARGO && b->badges < 32 && b->sites < 64 &&
               valid_trip(b->region, b->job, b->stage);
    }
    if (size == sizeof(SaveData)) return valid(&r->drive);
    return size == sizeof(Guide) && r->guide.magic == GUIDE_MAGIC &&
           r->guide.checksum == digest(&r->guide, offsetof(Guide, checksum));
}
static bool read_one(const char *path, Record *out, size_t size) {
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    bool ok = fread(out, 1, size, file) == size && fgetc(file) == EOF && !ferror(file);
    fclose(file);
    return ok && valid_record(out, size);
}
static bool read_backup(const char *path, Record *out, size_t size) {
    char bak[192];
    if (strlen(path) > 180) return false;
    snprintf(bak, sizeof bak, "%s.bak", path);
    return read_one(path, out, size) || read_one(bak, out, size);
}
static bool commit_record(const char *path, const Record *data, size_t size) {
    char temp[192], bak[192];
    if (!valid_record(data, size) || strlen(path) > 180) return false;
    snprintf(temp, sizeof temp, "%s.tmp", path);
    snprintf(bak, sizeof bak, "%s.bak", path);
    FILE *file = fopen(temp, "wb");
    if (!file) return false;
    bool ok = fwrite(data, 1, size, file) == size;
    if (fclose(file)) ok = false;
    Record probe;
    if (!ok || !read_one(temp, &probe, size) || memcmp(&probe, data, size)) {
        remove(temp);
        return false;
    }
    if (read_one(path, &probe, size) ||
        (size == sizeof(Checkpoint) && read_one(path, &probe, sizeof(SaveData)))) {
        remove(bak);
        if (rename(path, bak)) return false;
    } else
        remove(path);
    return rename(temp, path) == 0;
}
bool save_load(const char *path, SaveData *out) {
    Record r;
    if (!read_backup(path, &r, sizeof *out)) return false;
    *out = r.drive;
    return true;
}
bool save_write(const char *path, const SaveData *data) {
    Record r = {.drive = *data};
    return commit_record(path, &r, sizeof *data);
}
bool guide_load(const char *path, Guide *out) {
    Record r;
    if (!read_backup(path, &r, sizeof *out)) return false;
    *out = r.guide;
    return true;
}
bool guide_record_frame(const char *path, Guide *guide, const PhotoFrame *frame) {
    if (!frame || !frame->count) return false;
    /* One verified SD transaction for the whole photograph. A failed save
     * must not leave just the first few discoveries unlocked. */
    Record r = {.guide = *guide};
    int count = 0;
    for (int k = 0; k < ANIMAL_KINDS; k++) {
        if (!frame->number[k]) continue;
        float range = frame->range[k];
        if (frame->number[k] < 0 || !(range > 0 && range < 655.35f)) return false;
        Entry *e = &r.guide.entry[k];
        uint16_t cm = (uint16_t)lroundf(range * 100);
        if (!e->photos || cm < e->closest_cm) e->closest_cm = cm;
        if (e->photos < UINT16_MAX) e->photos++;
        count++;
    }
    if (count != frame->count) return false;
    r.guide.magic = GUIDE_MAGIC;
    r.guide.checksum = digest(&r.guide, offsetof(Guide, checksum));
    if (!commit_record(path, &r, sizeof *guide)) return false;
    *guide = r.guide;
    return true;
}
bool guide_record(const char *path, Guide *guide, int kind, float range) {
    if (kind < 0 || kind >= ANIMAL_KINDS) return false;
    PhotoFrame frame = {.count = 1, .animals = 1, .primary = kind};
    frame.range[kind] = range;
    frame.number[kind] = 1;
    return guide_record_frame(path, guide, &frame);
}
bool book_load(const char *path, Logbook *out) {
    Record r;
    if (!read_backup(path, &r, sizeof *out)) return false;
    *out = r.book;
    return true;
}
bool book_save(const char *path, const Logbook *book) {
    Record r = {.book = *book};
    r.book.magic = BOOK_MAGIC;
    r.book.checksum = digest(&r.book, offsetof(Logbook, checksum));
    return commit_record(path, &r, sizeof *book);
}

bool checkpoint_save(const char *path, const SaveData *drive, const Logbook *trip) {
    Record r = {
        .checkpoint = {.drive = *drive, .region = trip->region, .job = trip->job, .stage = trip->stage}};
    r.checkpoint.checksum = digest(&r.checkpoint, offsetof(Checkpoint, checksum));
    return commit_record(path, &r, sizeof(Checkpoint));
}
bool checkpoint_load(const char *path, SaveData *drive, Logbook *trip) {
    if (strlen(path) > 180) return false;
    char bak[192];
    snprintf(bak, sizeof bak, "%s.bak", path);
    for (int i = 0; i < 2; i++) {
        const char *file = i ? bak : path;
        Record r;
        if (read_one(file, &r, sizeof(Checkpoint))) {
            *drive = r.checkpoint.drive;
            *trip = (Logbook){.seed = drive->seed,
                              .job = r.checkpoint.job,
                              .stage = r.checkpoint.stage,
                              .region = r.checkpoint.region};
            return true;
        }
        if (read_one(file, &r, sizeof(SaveData))) {
            *drive = r.drive;
            *trip = (Logbook){.seed = drive->seed};
            return true;
        }
    }
    return false;
}
