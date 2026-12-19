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

#endif
