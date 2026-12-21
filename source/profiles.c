#include "profiles.h"
#include <errno.h>
#include <stdio.h>
#include <math.h>
#include <sys/stat.h>

/* World 1 keeps the original directory. An upgrade never moves a save
 * or asks a driver to choose which slot should replace their old drive. */
#define FILES(base)                                                                                     \
    {base,                                                                                              \
     base "/alpine.bin",                                                                                \
     base "/logbook.bin",                                                                               \
     base "/parts.bin",                                                                                 \
     base "/survey",                                                                                    \
     base "/guide.bin",                                                                                 \
     {base "/slot1.bin", base "/slot2.bin", base "/slot3.bin"}}
const WorldFiles world_files[WORLD_COUNT] = {FILES(SAVE_ROOT), FILES(SAVE_ROOT "/world2"),
                                             FILES(SAVE_ROOT "/world3")};
#undef FILES

static bool directory(const char *path) {
    return !mkdir(path, 0777) || errno == EEXIST;
}

bool profile_mkdir(const WorldFiles *files) {
    return directory("sdmc:/3ds") && directory(SAVE_ROOT) &&
           (files == world_files || directory(files->dir));
}

/* An empty marker keeps this independent of saved drives and checkpoints.
 * Default to the inverted Circle Pad. Write only on explicit changes. */
#define NORMAL_PAD SAVE_ROOT "/normal-pad"
bool camera_inverted(void) {
    struct stat st;
    return stat(NORMAL_PAD, &st) != 0;
}
bool camera_set_inverted(bool inverted) {
    if (inverted) return remove(NORMAL_PAD) == 0 || errno == ENOENT;
    if (!profile_mkdir(world_files)) return false;
    FILE *f = fopen(NORMAL_PAD, "wb");
    return f && !fclose(f);
}
void profile_scan(WorldSlot slots[WORLD_COUNT]) {
    for (int i = 0; i < WORLD_COUNT; i++) {
        slots[i] = (WorldSlot){0};
        slots[i].status = save_inspect(world_files[i].drive, &slots[i].save);
    }
}

static uint32_t fresh_seed(uint32_t entropy, const WorldSlot slots[WORLD_COUNT]) {
    /* Time can repeat across launches. Reject a collision even then. */
    for (;;) {
        entropy += 0x9e3779b9u;
        uint32_t s = (entropy ^ (entropy >> 16)) * 0x7feb352du;
        s = (s ^ (s >> 15)) * 0x846ca68bu;
        s ^= s >> 16;
        bool used = !s || s == 71;
        for (int i = 0; i < WORLD_COUNT; i++)
            if (slots[i].save.seed == s) used = true;
        if (!used) return s;
    }
}

bool profile_create(int index, uint32_t entropy, bool new_hw, SaveData *out) {
    if (index < 0 || index >= WORLD_COUNT) return false;
    WorldSlot slots[WORLD_COUNT];
    profile_scan(slots);
    const WorldFiles *files = &world_files[index];
    if (slots[index].status != SAVE_EMPTY || !profile_mkdir(files)) return false;
    biome_set(index);
    world_init(fresh_seed(entropy, slots), new_hw);
    /* Spawn on a navigable route in the selected region. */
    float z = 0;
    TrailPoint start = world_trail(z);
    if (index == 1) {
        world_pocket(0, NULL, &z);
        z -= 45;
        start = world_mesa_line(0, -45);
    } else if (index == 2) {
        z = 1380;
        start = world_pass(z);
    }
    Truck t = {.drag = true, .low = index == 1};
    park(&t, start.x, z, atanf(start.dx_dz));
    SaveData initial = snapshot(&t, index == 1 ? .63 : .35);
    world_free();
    /* Establish the seed on disk before allowing any dependent progress. */
    return save_write(files->drive, &initial) && save_load(files->drive, out) &&
           out->seed == initial.seed;
}
