#pragma once
#include "mesh.h"
#include "drive.h"
#define MODEL_CAP 3000
#define SKY_CAP 1800
int truck_model(Vtx *v, const Truck *truck, bool blue, bool ping);
int headlight_beam(Vtx *v, const Truck *truck);
int sky_model(Vtx *v, float x, float y, float z, float r, float g, float b, float clock);
