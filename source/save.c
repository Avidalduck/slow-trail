#include "save.h"
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <math.h>

#define MAGIC 0x534c5452u
#define VERSION 2u
static uint32_t checksum(const SaveData *s) {
    const uint8_t *p = (const uint8_t *)s;
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < offsetof(SaveData, checksum); i++)
        h = (h ^ p[i]) * 16777619u;
    return h;
}
SaveData snapshot(const Truck *t, float clock) {
    SaveData s = {.magic = MAGIC,
                  .version = VERSION,
                  .seed = world_seed(),
                  .x = t->x,
                  .z = t->z,
                  .yaw = t->yaw,
                  .time_of_day = clock,
                  .distance = t->distance,
                  .low_gear = t->low,
                  .cabin_count = world_cabin_count()};
    for (int i = 0; i < s.cabin_count; i++)
        world_cabin_at(i, &s.cabin_x[i], &s.cabin_z[i]);
    s.checksum = checksum(&s);
    return s;
}
static bool valid(const SaveData *s) {
    if (s->magic != MAGIC || s->version != VERSION || s->checksum != checksum(s) || s->low_gear > 1 ||
        s->cabin_count > MAX_CABINS)
        return false;
    if (!(fabsf(s->x) <= 1e7f && fabsf(s->z) <= 1e7f && fabsf(s->yaw) <= 6.29f && s->time_of_day >= 0 &&
          s->time_of_day < 1 && s->distance >= 0 && s->distance < 1e10f))
        return false;
    for (int i = 0; i < s->cabin_count; i++)
        if (!(fabsf(s->cabin_x[i]) <= 1e7f && fabsf(s->cabin_z[i]) <= 1e7f)) return false;
    return true;
}
static bool read_one(const char *path, SaveData *s) {
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    SaveData tmp;
    bool ok = fread(&tmp, 1, sizeof(tmp), file) == sizeof(tmp) && fgetc(file) == EOF && !ferror(file) &&
              valid(&tmp);
    fclose(file);
    if (ok) *s = tmp;
    return ok;
}
bool save_load(const char *path, SaveData *out) {
    char bak[192];
    if (strlen(path) > 180) return false;
    snprintf(bak, sizeof(bak), "%s.bak", path);
    return read_one(path, out) || read_one(bak, out);
}
bool save_write(const char *path, const SaveData *data) {
    char temp[192], bak[192];
    if (!valid(data) || strlen(path) > 180) return false;
    snprintf(temp, sizeof(temp), "%s.tmp", path);
    snprintf(bak, sizeof(bak), "%s.bak", path);
    FILE *f = fopen(temp, "wb");
    if (!f) return false;
    bool ok = fwrite(data, 1, sizeof(*data), f) == sizeof(*data);
    if (fclose(f) || !ok) {
        remove(temp);
        return false;
    }
    SaveData check;
    if (!read_one(temp, &check)) return false;
    if (read_one(path, &check)) {
        remove(bak);
        if (rename(path, bak)) return false;
    } else
        remove(path);
    return rename(temp, path) == 0;
}
