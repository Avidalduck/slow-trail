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

void atlas_reset(void);
void atlas_reveal(float x, float z);
bool atlas_update(uint32_t *pixels, AtlasView view);
Trailhead trailhead_near(int line, float z);
Site trailhead_at(Trailhead trail, float t);
Site trailhead_pin(Trailhead trail, float x, float z);
