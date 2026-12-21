#pragma once
#include "terrain.h"

typedef enum { SURF_TRAIL, SURF_ROCK, SURF_MUD, SURF_SAND, SURF_SNOW, SURF_WATER, SURF_ICE } SurfaceKind;

typedef struct {
    SurfaceKind kind;
    float grip; /* fraction of available tyre force */
    float drag; /* extra rolling resistance, m/s² */
} Surface;

/* Reuse the seeded fields the mesh already samples. Keep the thin outer
 * track (.42 trail) exposed, with a packed centre on the two main roads. */
static inline float surface_snow(WorldSample s) {
    int climate = biome_world();
    if (climate >= 0) return climate == BIOME_FROST;
    return (s.height - 262) * .015f + (s.moisture - .5f) * 1.2f;
}

/* Only the lake and river planes have fully saturated, rock-free ice.
 * A boulder lifting a tread through the snow gets its own traction. */
static inline bool surface_ice(WorldSample s) {
    return s.moisture == 1 && s.rock == 0 && biome_world() == BIOME_FROST;
}

static inline SurfaceKind surface_ground(WorldSample s) {
    int climate = biome_world();
    if (climate == BIOME_FROST) return surface_ice(s) ? SURF_ICE : SURF_SNOW;
    if (climate == BIOME_REDROCK) return s.trail >= .5f || s.rock >= .55f ? SURF_ROCK : SURF_SAND;
    if (climate < 0 && surface_snow(s) >= .5f) return SURF_SNOW;
    if (s.trail >= .5f) return SURF_TRAIL;
    if (s.rock >= .55f) return SURF_ROCK;
    if (s.height < 2.8f) return SURF_SAND;
    if (s.moisture >= .76f) return SURF_MUD;
    if (climate < 0 && s.moisture <= .18f) return SURF_SAND;
    return SURF_TRAIL;
}

/* The grip scale is calibrated to the truck's torque curve. Depth is
 * metres of water above the contact. Weather varies from 0 to 1. */
static inline Surface surface_at(WorldSample s, float depth, float wetness, float snow) {
    if (depth > .01f) return (Surface){SURF_WATER, .58f, .55f};
    int climate = biome_world();
    SurfaceKind kind = surface_ground(s);
    if (kind == SURF_ICE) return (Surface){kind, .27f, .035f};
    if (climate == BIOME_FROST) {
        /* Wind-packed crowns and wheel tracks carry better than deep drifts. */
        float powder = s.moisture * (1 - s.trail) * (1 - .65f * s.rock);
        return (Surface){kind, .80f - .16f * powder - .08f * snow, .22f + .53f * powder + .19f * snow};
    }
    if (climate == BIOME_REDROCK && kind == SURF_SAND)
        return (Surface){kind, .64f + .14f * s.moisture, .83f - .33f * s.moisture};
    if (kind == SURF_SNOW)
        return (Surface){SURF_SNOW, .74f - .08f * wetness - .05f * snow, .32f + .20f * snow};
    Surface a;
    if (kind == SURF_ROCK)
        a = (Surface){kind, .84f - .24f * wetness, .12f};
    else if (kind == SURF_MUD)
        a = (Surface){kind, .55f - .08f * wetness, .95f + .42f * wetness};
    else if (kind == SURF_SAND)
        a = (Surface){kind, .65f - .04f * wetness, .69f};
    else {
        float grass = (1 - s.trail) * s.moisture;
        a = (Surface){kind, 1 - .25f * grass - .18f * wetness, .28f * grass + .08f * wetness};
    }
    /* Build cover gradually. Fresh snow cannot firm up a bog underneath. */
    if (snow > 0 && climate < 0) {
        float grip = .69f - .08f * wetness;
        if (a.grip > grip) a.grip += snow * (grip - a.grip);
        if (a.drag < .52f) a.drag += snow * (.52f - a.drag);
        if (snow >= .5f) a.kind = SURF_SNOW;
    }
    return a;
}
