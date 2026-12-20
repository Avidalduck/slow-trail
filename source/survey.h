#pragma once
#include <stdbool.h>
#include <stdint.h>

/* One active map. Save before changing seeds. A NULL base gives a guest
 * a fresh RAM-only map. An absent file is a successful first visit.
 * On open failure the map still works, but save fails without writing. */
bool survey_open(const char *base, uint32_t seed);
bool survey_save(void);

/* All three calls use only memory. Visit stamps only this location
 * and returns true if any ink changed. Light ranges from fog (0) to clear (1). */
bool survey_visit(float x, float z);
float survey_light(float x, float z);
/* Has the truck passed within 20 m of the site's nearest grid node?
 * Site labels use this coarser history. Jobs still check the live position. */
bool survey_seen(float x, float z);
