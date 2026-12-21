#pragma once
#include "profiles.h"

typedef struct {
    int number; /* zero if no BMP was committed */
    bool guide_failed;
    PhotoFrame frame;
    Guide guide;
} PhotoResult;

/* Main thread only. Call after the top-screen display transfer completes.
 * One outstanding shot owns a private BGR copy, frame and guide. The paths
 * point into world_files, which lives for the duration of the program. */
bool photo_start(const WorldFiles *files, const Guide *guide, const PhotoFrame *frame, const uint8_t *fb,
                 uint16_t width, uint16_t height);
bool photo_busy(void);
/* Wait only at a save or world boundary. Collect each accepted shot once. */
bool photo_collect(bool wait, PhotoResult *out);
