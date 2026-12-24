#pragma once
#include <math.h>
#include "landmarks.h"
#include "world.h"
#include "drive.h"

// Prefer the shoulder between the road and the cabin. On cliff roads,
// switch shoulders if a formation would put the pump above the traffic.
// Test the Z strip first so physics doesn't resample distant roads.
static inline int station_index(float z) {
    return (int)floorf((z - 24) / 600.f + .5f);
}
static inline Site station_at(int i) {
    float z = 24.f + 600.f * i;
    float road = world_trail(z).x;
    float x = road - 5.7f, h = world_height(road, z);
    if (fabsf(world_height(x, z) - h) > 1.25f) x = road + 5.7f;
    return (Site){x, z};
}
static inline bool station_solid(float x, float z) {
    int i = station_index(z);
    if (fabsf(z - (24.f + i * 600.f)) > 1.92f) return false;
    return fabsf(x - station_at(i).x) < 1.15f;
}
static inline bool at_station(const Truck *t) {
    int i = station_index(t->z);
    if (fabsf(t->z - (24.f + i * 600.f)) > 16) return false;
    Site s = station_at(i);
    return hypotf(t->x - s.x, t->z - s.z) <= 16 && fabsf(t->y - world_height(s.x, s.z)) < 4;
}
enum { STATION_CAP = 3600 };
int station_model(Vtx *v, float cx, float cz);
int pouring(Vtx *v, int n, const Truck *t, const Truck *donor, float progress, bool pump, unsigned cans);
