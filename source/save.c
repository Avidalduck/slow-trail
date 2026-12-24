#define _POSIX_C_SOURCE 200809L
#include "save.h"
#include "formation.h"
#include "rig.h"
#include "rewards.h"
#include "journey.h"
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <errno.h>
#include <unistd.h>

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
/* A guest can keep a checkpoint without moving their own auto-save. */
void save_mark_world(SaveData *s, int world) {
    if ((unsigned)world >= 3) return;
    s->drag_off = (s->drag_off & 3) | ((world + 1) << 2);
    s->checksum = checksum(s);
}
int save_world(const SaveData *s, int fallback) {
    return s->drag_off >> 2 ? (s->drag_off >> 2) - 1 : fallback;
}
bool save_under_bridge(const SaveData *s) {
    return (s->drag_off & 2) != 0;
}
bool save_drag(const SaveData *s) {
    return !(s->drag_off & 1);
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
                  .drag_off = (t->drag ? 0 : 1) | (under_viaduct(t->x, t->y, t->z) ? 2 : 0),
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
        s->lights > 1 || s->drag_off > 15 || s->cabin_count > MAX_CABINS)
        return false;
    if (!(fabsf(s->x) <= 1e7f && fabsf(s->z) <= 1e7f && fabsf(s->yaw) <= 6.29f && s->time_of_day >= 0 &&
          s->time_of_day < 1 && s->distance >= 0 && s->distance < 1e10f))
        return false;
    for (int i = 0; i < s->cabin_count; i++)
        if (!(fabsf(s->cabin_x[i]) <= 1e7f && fabsf(s->cabin_z[i]) <= 1e7f)) return false;
    return true;
}
#define GUIDE_MAGIC 0x32475453u
#define LEGACY_GUIDE_MAGIC 0x31475453u
typedef struct {
    uint32_t magic;
    Entry entry[32];
    uint32_t checksum;
} LegacyGuide;
_Static_assert(sizeof(LegacyGuide) == 136 && sizeof(Guide) == 520, "Guide layout");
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
/* Versions through 7.2 end with the checksum immediately after stage.
 * Both formats cover their entire prefix with the same digest. */
typedef struct {
    uint8_t prefix[16];
    uint32_t checksum;
} LegacyBook;
// 8.0 through 11.1 included finishes but no fuel account.
typedef struct {
    uint8_t prefix[20];
    uint32_t checksum;
} FinishBook;
_Static_assert(offsetof(Logbook, earned) == 16 && offsetof(Logbook, account) == 20 &&
                   sizeof(Logbook) == 52,
               "Logbook migration");
typedef union {
    LegacyBook legacy;
    Checkpoint checkpoint;
    SaveData drive;
    Guide guide;
    LegacyGuide old_guide;
    Logbook book;
} Record;
#define BOOK_MAGIC 0x31425453u
static bool valid_record(const Record *r, size_t size) {
    if (size == sizeof(Checkpoint)) {
        const Checkpoint *c = &r->checkpoint;
        return c->checksum == digest(c, offsetof(Checkpoint, checksum)) && valid(&c->drive) &&
               valid_trip(c->region, c->job, c->stage);
    }
    if (size == sizeof(Logbook) || size == sizeof(FinishBook) || size == sizeof(LegacyBook)) {
        Logbook b = {0};
        size_t bytes = size - sizeof b.checksum;
        memcpy(&b, r, bytes);
        memcpy(&b.checksum, (const uint8_t *)r + bytes, sizeof b.checksum);
        return b.magic == BOOK_MAGIC && b.checksum == digest(r, bytes) &&
               valid_rewards(b.earned, b.livery) && b.rig < RIG_COUNT && b.kit < KIT_CARGO &&
               (b.rig < RIG_BUGGY || (b.account.owned & (1u << b.rig))) && account_valid(&b.account) &&
               b.badges < 32 && b.sites < 64 && valid_trip(b.region, b.job, b.stage);
    }
    if (size == sizeof(SaveData)) return valid(&r->drive);
    if (size == sizeof(LegacyGuide))
        return r->old_guide.magic == LEGACY_GUIDE_MAGIC &&
               r->old_guide.checksum == digest(&r->old_guide, offsetof(LegacyGuide, checksum));
    return size == sizeof(Guide) && r->guide.magic == GUIDE_MAGIC &&
           r->guide.checksum == digest(&r->guide, offsetof(Guide, checksum));
}
static SaveStatus inspect_one(const char *path, Record *out, size_t size) {
    errno = 0;
    FILE *file = fopen(path, "rb");
    if (!file) return errno == ENOENT ? SAVE_EMPTY : SAVE_BLOCKED;
    bool ok = fread(out, 1, size, file) == size && fgetc(file) == EOF && !ferror(file);
    if (fclose(file)) return SAVE_BLOCKED;
    return ok && valid_record(out, size) ? SAVE_READY : SAVE_BLOCKED;
}
static bool read_one(const char *path, Record *out, size_t size) {
    return inspect_one(path, out, size) == SAVE_READY;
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
        (size == sizeof(Logbook) &&
         (read_one(path, &probe, sizeof(FinishBook)) || read_one(path, &probe, sizeof(LegacyBook)))) ||
        (size == sizeof(Guide) && read_one(path, &probe, sizeof(LegacyGuide))) ||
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
SaveStatus save_inspect(const char *path, SaveData *out) {
    if (!path || strlen(path) > 180) return SAVE_BLOCKED;
    Record r;
    SaveStatus primary = inspect_one(path, &r, sizeof *out);
    if (primary == SAVE_READY) {
        *out = r.drive;
        return SAVE_READY;
    }
    char other[192];
    snprintf(other, sizeof other, "%s.bak", path);
    SaveStatus backup = inspect_one(other, &r, sizeof *out);
    if (backup == SAVE_READY) {
        *out = r.drive;
        return SAVE_RECOVERED;
    }
    if (primary != SAVE_EMPTY || backup != SAVE_EMPTY) return SAVE_BLOCKED;
    /* A stranded temporary file may be the sole copy after an interrupted
     * first write. Never silently replace it with a different world. */
    snprintf(other, sizeof other, "%s.tmp", path);
    return inspect_one(other, &r, sizeof *out) == SAVE_EMPTY ? SAVE_EMPTY : SAVE_BLOCKED;
}
bool save_write(const char *path, const SaveData *data) {
    Record r = {.drive = *data};
    return commit_record(path, &r, sizeof *data);
}

/* Keep the original 12-byte parts.bin, including the three reserved zeros. */
typedef struct {
    uint32_t magic;
    uint8_t bits, reserved[3];
    uint32_t sum;
} PartsSave;
_Static_assert(sizeof(PartsSave) == 12, "Canyon fittings save layout");
enum { ALL_PARTS = PART_LIGHT | PART_PAINT | PART_SNORKEL, MISSING = -1, DAMAGED = -2, IO_ERROR = -3 };
static PartsSave parts_record(uint8_t bits) {
    uint32_t magic = 0x54524150u;
    return (PartsSave){.magic = magic, .bits = bits, .sum = magic ^ (0xA5C3u * bits) ^ 0x534C5452u};
}
static int read_parts(const char *path) {
    errno = 0;
    FILE *file = fopen(path, "rb");
    if (!file) return errno == ENOENT ? MISSING : IO_ERROR;
    PartsSave rec;
    bool complete = fread(&rec, 1, sizeof rec, file) == sizeof rec;
    bool extra = complete && fgetc(file) != EOF;
    bool error = ferror(file) || (!extra && !feof(file));
    if (fclose(file) || error) return IO_ERROR;
    if (!complete || extra || (rec.bits & ~ALL_PARTS)) return DAMAGED;
    PartsSave expected = parts_record(rec.bits);
    return memcmp(&rec, &expected, sizeof rec) ? DAMAGED : rec.bits;
}
static bool write_parts(const char *path, uint8_t bits) {
    PartsSave rec = parts_record(bits);
    FILE *file = fopen(path, "wb");
    if (!file) return false;
    bool ok = fwrite(&rec, 1, sizeof rec, file) == sizeof rec && !fflush(file) && !ferror(file) &&
              !fsync(fileno(file));
    if (fclose(file) || !ok) return false;
    return read_parts(path) == bits;
}
static bool sync_parts(const char *path, uint8_t *bits, bool save) {
    if (!path || !*path || strlen(path) > 180 || (*bits & ~ALL_PARTS)) return false;
    char bak[192], temp[192];
    snprintf(bak, sizeof bak, "%s.bak", path);
    snprintf(temp, sizeof temp, "%s.tmp", path);
    const char *files[] = {bak, path, temp};
    int old[3], have[3];
    bool fresh = true, readable = true, found = false;
    for (int i = 0; i < 3; ++i) {
        old[i] = read_parts(files[i]);
        fresh &= old[i] == MISSING;
        readable &= old[i] != IO_ERROR;
        found |= old[i] >= 0;
        have[i] = old[i] >= 0 ? old[i] : 0;
        *bits |= have[i];
    }
    /* A read error may hide a fitting. Do not truncate any file this time. */
    if (!readable) return false;
    if (!save) return fresh || found;

    /* libctru can delete a rename target before retrying. Instead, flush
     * and verify a complete copy in a file with no unique discoveries.
     * Usually this is .bak. A stranded legacy .tmp can also hold progress. */
    int first = 0;
    while (first < 3 && (have[first] & ~(have[(first + 1) % 3] | have[(first + 2) % 3])))
        ++first;
    if (first == 3) return true; /* Three unique fittings on disk. Nothing left to add. */
    if (old[first] != *bits && !write_parts(files[first], *bits)) return false;
    for (int i = 0; i < 2; ++i)
        if (i != first && old[i] != *bits && !write_parts(files[i], *bits)) return false;
    if (old[2] != MISSING || first == 2) remove(temp);
    return true;
}
bool parts_load(const char *path, uint8_t *bits) {
    *bits = 0;
    return sync_parts(path, bits, false);
}
bool parts_save(const char *path, uint8_t *bits) {
    return sync_parts(path, bits, true);
}

bool guide_load(const char *path, Guide *out) {
    if (!path || strlen(path) > 180) return false;
    char backup[192];
    snprintf(backup, sizeof backup, "%s.bak", path);
    /* A valid main file, even an older one, wins over the backup. Never
     * rewrite it on load. The first successful capture rotates it to .bak. */
    for (int i = 0; i < 2; ++i) {
        const char *file = i ? backup : path;
        Record r;
        if (read_one(file, &r, sizeof(Guide))) {
            *out = r.guide;
            return true;
        }
        if (read_one(file, &r, sizeof(LegacyGuide))) {
            *out = (Guide){.magic = GUIDE_MAGIC};
            /* 8.0 used only slots 0..15. Reserved bytes cannot become new sightings. */
            memcpy(out->entry, r.old_guide.entry, 16 * sizeof(Entry));
            out->checksum = digest(out, offsetof(Guide, checksum));
            return true;
        }
    }
    return false;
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
SaveStatus book_inspect(const char *path, Logbook *out) {
    if (!path || strlen(path) > 180) return SAVE_BLOCKED;
    char other[192];
    bool damaged = false;
    for (int i = 0; i < 3; i++) {
        if (i) snprintf(other, sizeof other, "%s.%s", path, i == 1 ? "bak" : "tmp");
        const char *file = i ? other : path;
        Record r;
        SaveStatus status = inspect_one(file, &r, sizeof *out);
        if (status == SAVE_EMPTY) continue;
        if (status == SAVE_READY) {
            *out = r.book;
            return i ? SAVE_RECOVERED : SAVE_READY;
        }
        static const size_t old_sizes[] = {sizeof(FinishBook), sizeof(LegacyBook)};
        for (int j = 0; j < 2; j++) {
            if (!read_one(file, &r, old_sizes[j])) continue;
            *out = (Logbook){.account = START_ACCOUNT};
            memcpy(out, &r, old_sizes[j] - sizeof out->checksum);
            return i ? SAVE_RECOVERED : SAVE_READY;
        }
        damaged = true;
    }
    return damaged ? SAVE_BLOCKED : SAVE_EMPTY;
}
bool book_load(const char *path, Logbook *out) {
    SaveStatus status = book_inspect(path, out);
    return status == SAVE_READY || status == SAVE_RECOVERED;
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
