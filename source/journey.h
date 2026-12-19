#pragma once
#include <stdint.h>
/* The host publishes progress. Guests echo the serial with their current inputs.
 * A cumulative reward mask survives lost packets within a session. */
enum { JOB_NONE, JOB_SUPPLY, JOB_RESCUE, JOB_SURVEY, JOB_PHOTO, JOB_ASCENT, JOB_COUNT };
enum { ACTION_PULL = 1, ACTION_PHOTO = 2, JOB_DONE = 255 };
typedef struct {
    uint16_t serial;
    int16_t region;
    uint8_t job, stage, actor, progress, awards, actions;
} Journey;
