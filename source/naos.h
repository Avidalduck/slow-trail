#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "mesh.h"

/* Flat terrace, 36 x 46 m. The centre aisle runs along Z. Appends absolute
 * world coordinates, at most 7500 / 2400 / 798 vertices for LOD 0 / 1 / 2. */
int naos_model(Vtx *v, int n, int cap, float cx, float y, float cz, uint32_t key, int lod);
/* Truck-centre clearance in metres relative to the centre of the terrace. */
bool naos_blocked(float x, float z, uint32_t key);
