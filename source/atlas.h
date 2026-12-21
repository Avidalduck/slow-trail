#pragma once
#include "landmarks.h"
#include "world.h"

/* A map tile is four by four texels. The visible window is at most
 * 120 x 96. A toroidal texture lets the GPU scroll between CPU updates. */
#define ATLAS_SIZE 128
typedef struct {
    float x, z;
    int stride; /* metres per texel */
} AtlasView;
typedef struct {
    int line, region;
} Trailhead;

/* The dashboard shows the nearest three. The full map can browse every
 * remembered cabin, including ones outside the streamed terrain. */
enum { CABINS_PER_PAGE = 4 };
typedef struct {
    float x, z, dist;
    int index;
} CabinRow;
typedef struct {
    CabinRow rows[MAX_CABINS];
    int count, selected;
    AtlasView view;
} CabinMap;
int cabin_rows(CabinRow *rows, int limit, float x, float z);
void cabin_name(char name[12], float z);
void cabin_map_open(CabinMap *map, AtlasView view);
void cabin_select(CabinMap *map, int step, int page, int tapped);

void atlas_reset(void);
void atlas_reveal(float x, float z);
bool atlas_update(uint32_t *pixels, AtlasView view);
Trailhead trailhead_near(int line, float z);
Site trailhead_at(Trailhead trail, float t);
Site trailhead_pin(Trailhead trail, float x, float z);
