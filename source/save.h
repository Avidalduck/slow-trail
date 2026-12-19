#pragma once
#include <stddef.h>
#include "drive.h"
#include "world.h"
typedef struct {
    uint32_t magic, version, seed;
    float x, z, yaw, time_of_day, distance;
    /* The last two bytes used to be zero-filled padding. The negative
     * drag flag preserves drag-on, lights-off defaults in old saves. */
    uint8_t low_gear, cabin_count, lights, drag_off;
    float cabin_x[MAX_CABINS], cabin_z[MAX_CABINS];
    uint32_t checksum;
} SaveData;
SaveData snapshot(const Truck *t, double clock);
bool save_drag(const SaveData *s);
bool save_lights(const SaveData *s);
bool save_write(const char *path, const SaveData *data);
bool save_load(const char *path, SaveData *out);

/* Per-handheld collection survives guest sessions and solo save upgrades.
 * Slot numbers are stable. Leave room for additional species. */
#define GUIDE_SLOTS 32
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

int photo_path(const char *dir, char *path, size_t capacity);

#define DAY_SECONDS 900
static inline double advance_day(double day, float elapsed) {
    day += elapsed / (double)DAY_SECONDS;
    return day >= 1.0 ? day - 1.0 : day;
}
