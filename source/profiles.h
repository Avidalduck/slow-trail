#pragma once
#include "save.h"

#define SAVE_ROOT "sdmc:/3ds/slowtrail"
enum { WORLD_COUNT = 3, CHECKPOINT_COUNT = 3 };
typedef struct {
    const char *dir, *drive, *book, *parts, *survey, *guide;
    const char *checkpoint[CHECKPOINT_COUNT];
} WorldFiles;
extern const WorldFiles world_files[WORLD_COUNT];

typedef struct {
    SaveStatus status;
    SaveData save;
} WorldSlot;

/* One Circle Pad preference per handheld, shared by every world. */
bool camera_inverted(void);
bool camera_set_inverted(bool inverted);
void profile_scan(WorldSlot slots[WORLD_COUNT]);
bool profile_mkdir(const WorldFiles *files);
/* Run only from the title, with no world or save worker running. */
bool profile_create(int index, uint32_t entropy, bool new_hw, SaveData *out);
