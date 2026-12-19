#pragma once
#include <3ds.h>

#define CHUNK_N 12
#define CHUNK_SCALE 3.0f
#define CHUNK_WORLD (CHUNK_N * CHUNK_SCALE)
#define SLOT_N 7
#define MAX_CABINS 32
#define WATER_Y 1.6f

void world_init(u32 seed, int is_new);
void world_free(void);
void world_update(float x, float z);
/* Free chunk memory only after the GPU has finished the previous frame. */
void world_reclaim(void);

float world_height(float x, float z);
float world_river_x(float z);
void world_spawn(float* x, float* z);

/* pass 0 terrain, 1 water, 2 trees and cabins */
void world_draw(int pass);
/* Deer, rabbits, and birds. Drawn separately so they can move. */
void world_draw_life(float time);
/* 1 when an animal sits in the camera cone. kind 0 deer, 1 rabbit, 2 bird. */
int world_spot_animal(float cx, float cy, float cz, float fx, float fy, float fz, float time, int* kind);
const char* world_animal_name(int kind);

int world_nearest_tree(float x, float z, float max_dist, float* out_x, float* out_z);
int world_touch_cabin(float x, float z, float max_dist, float* out_x, float* out_z);

int world_cabin_count(void);
void world_cabin_at(int index, float* x, float* z);
void world_set_cabins(const float* xs, const float* zs, int count);
void world_remember_cabin(float x, float z);
void world_home(float* x, float* z);
void world_warm(float x, float z);

/* 2 = mesh resident, 1 = queued, 0 = not in the window */
int world_chunk_state(int cx, int cz);
int world_ready_count(void);
int world_pending(void);
int world_radius(void);
u32 world_freed(void);
u32 world_seed(void);
