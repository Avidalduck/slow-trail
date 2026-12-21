#pragma once
#include "mesh.h"
#include "drive.h"
#define MODEL_CAP 3696 // 3456 for a fully equipped Scout, plus spray or cable.
#define SKY_CAP 1800
int truck_model(Vtx *v, const Truck *truck, int slot, bool ping);
int tow_model(Vtx *v, int n, const Truck *a, const Truck *b);
int sky_model(Vtx *v, float x, float y, float z, float r, float g, float b, float clock);
