#pragma once
#include "world.h"

/* Streamed at the same safe point as the terrain. Coordinates elsewhere
 * are absolute. Only the final GPU batch is relative to the local origin. */
void formations_init(uint32_t seed);
void formations_free(void);
void formations_update(float x, float z);
int formations_mesh(const Vtx **vertices);
int formation_faces(const Vtx **vertices);
bool formations_clear(float x, float z);
bool under_viaduct(float x, float y, float z);
bool viaduct_pier(float x, float z);
bool formations_solid(float x, float z);
float formations_lift(float x, float z, float ground, float fx, float fz, float radius,
                      const TyrePlane *plane);
bool formations_block(float x, float z, float y, Bumper bumper);
/* Conservative clearance for parking and blind convoy arrivals. */
static inline bool formations_wall(float x, float z, float y, float fx, float fz) {
    return formations_block(x, z, y, (Bumper){fx, fz, 0, 0});
}
