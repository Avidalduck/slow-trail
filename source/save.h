#pragma once
#include <stddef.h>
#include "drive.h"
#include "account.h"
#include "world.h"
typedef struct {
    uint32_t magic, version, seed;
    float x, z, yaw, time_of_day, distance;
    /* The last two bytes used to be zero-filled padding. The negative
     * drag flag preserves drag-on, lights-off defaults in old saves.
     * Bit 1 of drag_off records the water level under the viaduct.
     * Bits 2-3 store world+1 for travel snapshots and checkpoints.
     * Zero selects the owning folder for older saves. */
    uint8_t low_gear, cabin_count, lights, drag_off;
    float cabin_x[MAX_CABINS], cabin_z[MAX_CABINS];
    uint32_t checksum;
} SaveData;
SaveData snapshot(const Truck *t, double clock);
void save_mark_world(SaveData *s, int world);
int save_world(const SaveData *s, int fallback);
bool save_under_bridge(const SaveData *s);
bool save_drag(const SaveData *s);
bool save_lights(const SaveData *s);
bool save_write(const char *path, const SaveData *data);
bool save_load(const char *path, SaveData *out);
/* Only a confirmed absence is a free slot. */
typedef enum { SAVE_EMPTY, SAVE_READY, SAVE_RECOVERED, SAVE_BLOCKED } SaveStatus;
SaveStatus save_inspect(const char *path, SaveData *out);

/* Canyon fittings only accumulate. Load returns all recoverable bits even on
 * I/O trouble. No files is a clean first run. Save merges the SD copies back
 * into *bits before writing. Retry a failed save with these bits intact. */
bool parts_load(const char *path, uint8_t *bits);
bool parts_save(const char *path, uint8_t *bits);

/* Per-handheld collection survives guest sessions and solo save upgrades.
 * Slot numbers are stable. All 128 IDs are in use as of Wildlife 9.1. */
#define GUIDE_SLOTS 128
typedef struct {
    uint16_t photos, closest_cm;
} Entry;
typedef struct {
    uint32_t magic;
    Entry entry[GUIDE_SLOTS];
    uint32_t checksum;
} Guide;
bool guide_load(const char *path, Guide *out);
bool guide_record(const char *path, Guide *guide, int kind, float range);
bool guide_record_frame(const char *path, Guide *guide, const PhotoFrame *frame);

#define DAY_SECONDS 900
static inline double advance_day(double day, float elapsed) {
    day += elapsed / (double)DAY_SECONDS;
    return day >= 1.0 ? day - 1.0 : day;
}

/* Independent of the three checkpoints. Gear belongs to the handheld.
 * Only a solo/host trip is resumed. Never persist guest input or awards in transit. */
typedef struct {
    uint32_t magic, seed;
    uint8_t badges, sites, rig, kit;
    int16_t region;
    uint8_t job, stage;
    uint16_t earned, livery;
    Account account;
    uint32_t checksum;
} Logbook;
SaveStatus book_inspect(const char *path, Logbook *out);
bool book_load(const char *path, Logbook *out);
bool book_save(const char *path, const Logbook *book);

/* Checkpoints bind the expedition stage to a specific truck position.
 * Older slots contain the unextended SaveData record. */
bool checkpoint_save(const char *path, const SaveData *drive, const Logbook *trip);
bool checkpoint_load(const char *path, SaveData *drive, Logbook *trip);
