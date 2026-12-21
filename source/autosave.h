#pragma once
#include "save.h"

#define SAVE_DIR "sdmc:/3ds/slowtrail"
#define SAVE_PATH SAVE_DIR "/alpine.bin"
#define BOOK_PATH SAVE_DIR "/logbook.bin"
#define PARTS_PATH SAVE_DIR "/parts.bin"
#define SURVEY_PATH SAVE_DIR "/survey"

typedef struct {
    bool drive_failed, map_failed, book_failed, parts_failed, foreground;
    uint8_t parts;
    float ms;
} SaveResult;

/* One outstanding write. All calls here are made from the main thread.
 * NULL drive protects a guest's solo save. NULL book and zero parts skip
 * those files. If busy, retain changes and try again next frame. */
bool autosave_start(const SaveData *drive, const Logbook *book, uint8_t parts);
/* Wait only for an explicit save, a world change or shutdown. */
bool autosave_collect(bool wait, SaveResult *result);
