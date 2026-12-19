#ifndef SLOW_TRAIL_TERRAIN_H
#define SLOW_TRAIL_TERRAIN_H

#include <stdint.h>
#include <stdbool.h>

/* Coordinates are in metres. Y is up, +Z follows the route at the origin.
 * The sampler has no chunk boundaries. Use the same seed for drawing and
 * driving, and change it only between worlds. */
typedef struct {
    float height;
    float trail;    /* 1 on the dirt track, fading to 0 on the verge */
    float rock;     /* bedrock exposure, before any slope-based shading */
    float moisture; /* dry straw (0) to deep green (1) */
} WorldSample;

typedef struct {
    float x;
    float height;
    float dx_dz; /* tangent in XZ is (dx_dz, 1) */
} TrailPoint;

void terrain_seed(uint32_t seed);
TrailPoint world_trail(float z);
/* The gold route forks from the main track and rejoins it downstream. */
TrailPoint world_pass(float z);
/* A faint outer shoulder route, sharing the high road at the forks. */
TrailPoint world_spur(float z);
TrailPoint nearest_trail(float x, float z);
WorldSample world_sample(float x, float z);
float world_height(float x, float z);
/* The rendered riverbed continues uninterrupted underneath the bridge.
 * Driving and the dashboard use world_sample, including the deck. */
WorldSample world_ground_sample(float x, float z);
bool world_reserved(float x, float z);
float world_river_x(float z);
float world_water(float x, float z);
/* The nearest shallow crossing spans both banks at this z. */
float world_ford_z(float z);

/* Cosmetic parts found in canyon crates. These are not garage kit bits. */
#define PART_LIGHT 1
#define PART_PAINT 2
#define PART_SNORKEL 4

/* Sandstone pocket on the far bank. The first one is about 500 m up the trail. */
void world_pocket(int pocket, float *x, float *z);
int world_pocket_near(float z);
/* 1 in the canyon bowl, 0 on the roads and outside the bowl. */
float world_canyon(float x, float z);
/* Soft marsh along the river banks. 0 on roads, fords, and reserved works. */
float world_bog(float x, float z);
void world_crate_spot(int pocket, int index, float *x, float *z, int *item);
/* Nearest crate whose bit is not set in owned, within max_dist metres. */
bool world_nearest_crate(float x, float z, float max_dist, unsigned owned, float *ox, float *oz,
                         int *item);
/* Sandstone walls, the arch feet, and the rim tower. The canyon centre stays open. */
bool world_canyon_blocked(float x, float z);

#endif
