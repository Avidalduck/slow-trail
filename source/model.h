#pragma once
#include "mesh.h"
#include "drive.h"
#define MODEL_CAP 3000
#define SKY_CAP 1800
int truck_model(Vtx *v, const Truck *truck, bool blue, bool ping);
int sky_model(Vtx *v, float x, float y, float z, float r, float g, float b, float clock);
