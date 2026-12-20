#pragma once
#include "drive.h"
#include "mesh.h"

/* Local truck only. Clear on recovery or a change of world. */
#define RUTS_CAP 996
void ruts_clear(void);
void ruts_step(const Truck *t, float dt);
int ruts_draw(Vtx *v, float origin_x, float origin_z);
