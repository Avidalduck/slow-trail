#pragma once
#include <stdbool.h>
#include "mesh.h"

enum { SITE_MINE, SITE_TOWER, SITE_FALLS, SITE_CAVE, SITE_BRIDGE, SITE_CAMP, SITE_COUNT };
typedef struct {
    float x, z;
} Site;

#define SITE_CAP 10000
#define BRIDGE_LENGTH 60.f
#define BRIDGE_WIDTH 6.f
#define BRIDGE_HEIGHT 4.f

/* Regions are 3600 m long, including those south of the start. */
Site site_at(int kind, int region);
bool site_blocked(float x, float z);
/* Vtx positions use the same floating origin as world_draw. */
int sites_model(Vtx *v, float cx, float cz, float time);
