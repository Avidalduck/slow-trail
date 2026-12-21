#pragma once
#include <stdbool.h>
#include <stdint.h>

/* One active map. Save before changing seeds. A NULL base gives a guest
 * a fresh RAM-only map. An absent file is a successful first visit.
 * On open failure the map still works, but save fails without writing. */
bool survey_open(const char *base, uint32_t seed);
bool survey_save(void);

/* Stage on the game thread. A clean or guest map gives a successful NULL
 * snapshot. Only survey_write may run on the SD thread. Complete on the
 * game thread after joining, before opening another world or saving again. */
typedef struct SurveyWrite SurveyWrite;
bool survey_stage(SurveyWrite **out);
bool survey_write(SurveyWrite *copy);
void survey_complete(SurveyWrite *copy, bool ok);

/* All three calls use only memory. Visit stamps only this location
 * and returns true if any ink changed. Light ranges from fog (0) to clear (1). */
bool survey_visit(float x, float z);
float survey_light(float x, float z);
/* Has the truck passed within 20 m of the site's nearest grid node?
 * Site labels use this coarser history. Jobs still check the live position. */
bool survey_seen(float x, float z);
