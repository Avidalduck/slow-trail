#pragma once
#include <stdint.h>
#include "mesh.h"

typedef struct {
    const char *name;
    float wetness, snow;  /* standing moisture and fresh cover for tyre contact */
    float rain, snowfall; /* current precipitation, independent of cover */
    float fog, cloud, storm, flash;
} Weather;

/* Evaluate at a normalized time of day and an altitude in metres. All
 * intensities are in [0, 1]. No integration state to restore on joining. */
Weather weather_at(float day, float altitude, uint32_t seed);
void weather_tint(Weather w, float *sr, float *sg, float *sb, float *tr, float *tg, float *tb);
void weather_sky(Vtx *v, int n, Weather w, float sr, float sg, float sb);

/* Eye XZ relative to the terrain's streaming origin, Y above sea level.
 * Use animation seconds here so a stopped game clock can still show rain. */
#define WEATHER_CAP (320 * 3)
int weather_model(Vtx *v, Weather w, float cx, float cy, float cz, float time);
