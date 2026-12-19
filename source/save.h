#pragma once
#include "drive.h"
#include "world.h"
typedef struct {
    uint32_t magic, version, seed;
    float x, z, yaw, time_of_day, distance;
    uint8_t low_gear, cabin_count, pad[2];
    float cabin_x[MAX_CABINS], cabin_z[MAX_CABINS];
    uint32_t checksum;
} SaveData;
SaveData snapshot(const Truck *t, float clock);
bool save_write(const char *path, const SaveData *data);
bool save_load(const char *path, SaveData *out);
