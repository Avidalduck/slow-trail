#pragma once
#include "mesh.h"
#include "drive.h"
#define MODEL_CAP 3696 // 3402 with all fittings and three cans, plus spray or cable.
#define SKY_CAP 1800
// The pump nozzle follows the cap of the outermost can on this rail.
#define CAN_RAIL_Z (-1.73f)
#define CAN_CAP_Y 1.38f
static inline float can_cap_x(unsigned index, unsigned count) {
    return .19f * (2.f * index + 1 - count) + .104f;
}
int truck_model(Vtx *v, const Truck *truck, int slot, bool ping);
int truck_model_with_cans(Vtx *v, const Truck *truck, int slot, bool ping, unsigned cans);
int tow_model(Vtx *v, int n, const Truck *a, const Truck *b);
int sky_model(Vtx *v, float x, float y, float z, float r, float g, float b, float clock);
