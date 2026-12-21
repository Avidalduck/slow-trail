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
    float moisture; /* plant cover, sand packing or snow cover. Saturated ice is 1. */
} WorldSample;

typedef struct {
    float x;
    float height;
    float dx_dz; /* tangent in XZ is (dx_dz, 1) */
} TrailPoint;

/* Set the profile before world_init. The profile and seed are independent,
 * so a convoy can use its host's climate without changing the local save. */
enum { BIOME_PINE, BIOME_REDROCK, BIOME_FROST };
void biome_set(int index);
int biome_world(void);
const char *biome_name(float x, float z);
void terrain_seed(uint32_t seed);
TrailPoint world_trail(float z);
/* The gold route forks from the main track and rejoins it downstream. */
TrailPoint world_pass(float z);
/* A faint outer shoulder route, sharing the high road at the forks. */
TrailPoint world_spur(float z);
/* A second, technical way around the lake on the east side of the
 * valley. Metres from the opening fork, in either travel direction. */
#define RIM_START 300.f
#define RIM_SPAN 800.f
#define RIM_REPEAT 1280.f
float world_rim_x(float z);
bool world_spring_bank(float x, float z);
const char *world_rim_name(void);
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
/* Centre of the uphill rock fan between pass and spur. */
float world_fan_z(int district);

/* Crosscuts run from the high trail to the valley. The timber/stone
 * span has no piers, with a second driveable surface underneath it. */
enum { CROSSCUT_COUNT = 6 };
#define CUT_HALF 14.f
#define CUT_WIDTH 3.4f
typedef struct {
    float x, z, y, west, east, grade;
} Crosscut;
Crosscut world_cut(int district, int index);
bool world_cut_clear(float x, float z, float margin);
bool world_cut_below(float x, float y, float z);
bool world_cut_rail(float x, float z);

/* An outlying court or the terraces and viaduct in the first band
 * of each district. The temple is GATE_NORTH beyond a viaduct. */
typedef struct {
    float x, z, y, road, descent;
    int band;
    uint32_t key;
} Precinct;
#define GATE_NORTH 162.f
#define GATE_DECK 13.f
#define GATE_HALF 3.1f
Precinct world_precinct(int band);
float world_gate_line(Precinct p, float v);
static inline float precinct_z(Precinct p) {
    return p.z + (p.band % 3 ? 0 : GATE_NORTH);
}

/* Cosmetic parts found in canyon crates. These are not garage kit bits. */
#define PART_LIGHT 1
#define PART_PAINT 2
#define PART_SNORKEL 4

/* Sandstone pocket on the far bank. The first one is about 500 m up the trail. */
void world_pocket(int pocket, float *x, float *z);
int world_pocket_near(float z);
/* Sandstone wash and rim. Offset is metres in +Z from the crate bowl.
 * First ford -368, mouth -150, arch -18, climb +38, overlook +155. */
float world_mesa_x(int pocket, float offset);
TrailPoint world_mesa_line(int pocket, float offset);
/* Footprint of the crate route, including the fins above the wash.
 * Recovery and navigation need this local mask in all three climates. */
float world_redrock(float x, float z);
/* 1 in the canyon bowl, 0 on the roads and outside the bowl. */
float world_canyon(float x, float z);
/* Soft marsh along the river banks. 0 on roads, fords, and reserved works. */
float world_bog(float x, float z);
void world_crate_spot(int pocket, int index, float *x, float *z, int *item);
/* Nearest crate whose bit is not set in owned, within max_dist metres. */
bool world_nearest_crate(float x, float z, float max_dist, unsigned owned, float *ox, float *oz,
                         int *item);
/* Only the arch piers and tower are solid props. The walls are terrain. */
bool world_canyon_blocked(float x, float z);

#endif
