#pragma once
#include "profiles.h"

typedef struct {
    bool drive_failed, map_failed, book_failed, parts_failed, foreground;
    uint8_t parts;
    float ms;
} SaveResult;

/* One outstanding write. All calls here are made from the main thread.
 * NULL drive protects a guest's solo save. NULL book and zero parts skip
 * those files. If busy, retain changes and try again next frame. */
bool autosave_start(const WorldFiles *files, const SaveData *drive, const Logbook *book, uint8_t parts);
/* Wait only for an explicit save, a world change or shutdown. */
bool autosave_collect(bool wait, SaveResult *result);
