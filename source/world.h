#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "terrain.h"
#include "mesh.h"

#define MAX_CABINS 32
#define WATER_Y 0.0f
#define CHUNK_N 10
#define CHUNK_WORLD 15.0f
#define SLOT_N 6
#define LAYERS 7
#define TILE_COUNT (SLOT_N * SLOT_N * LAYERS)

/* world_update / world_free must run with the previous frame drained.
 * Uploads use a common origin near the driver for the PICA's float24 ALU. */
void world_init(uint32_t seed, bool is_new);
void world_free(void);
void world_update(float x, float z);
void world_warm(float x, float z);
void world_spawn(float *x, float *z);
void world_home(float *x, float *z);
float world_origin_x(void);
float world_origin_z(void);
/* Integral indices into the 1.5 m near mesh. */
float world_grid_height(int i, int j);
bool world_mesh_ready(float x, float z);
float world_mesh_height(float x, float z);
/* Near ground and the actual solid stone faces above it. Does not include
 * foliage, shadows, loose scree or the independent bridge deck. */
float world_contact_height(float x, float z);
typedef void (*Submit)(const Vtx *, int);
/* Camera vector need not be normalized. Keep all six faces of a
 * terrain tile in view, including the ground behind a raised boom. */
void world_draw_eye(float cx, float cy, float cz, float dx, float dy, float dz,
                    float far_plane, float time, Submit submit);
void world_draw(float cx, float cz, float fx, float fz, float far_plane, float time, Submit submit);
#define PHOTO_RANGE 30.f
#define PHOTO_FAR 46.f
#define PHOTO_HALF_TAN .487732589f /* tan(52 degrees / 2) at 1x */
/* Advance once after streaming, including while aiming the camera. */
void world_wildlife_step(float dt, float speed);
/* Contact uses the current rendered animal and a moving truck footprint.
 * The viewer simulates nearby remote trucks locally, with no extra traffic. */
void world_animal_contact(float dt, float time, float x, float y, float z, float yaw, float speed,
                          float slide);
float world_photo_range(float cx, float cy, float cz, float fx, float fy, float fz, float time,
                        int *kind);
int world_spot_animal(float cx, float cy, float cz, float fx, float fy, float fz, float time, int *kind);
enum AnimalKind {
#define ANIMAL(id, ...) id,
#include "species.def"
#undef ANIMAL
    ANIMAL_KINDS
};
_Static_assert(ANIMAL_KINDS <= UINT8_MAX, "Animal and guide indices must fit in a byte");
/* Ordered by local habitat with the concealed entry last. Return global IDs. */
int world_field_list(int climate, uint8_t ids[ANIMAL_KINDS]);
const char *world_habitat_hint(int kind, int climate, int index);
/* One shutter counts each species once. Keep the number of individuals
 * and closest range per species, with the central subject selected first. */
typedef struct {
    int count, animals, primary; /* primary == -1 if empty */
    float range[ANIMAL_KINDS];
    int number[ANIMAL_KINDS];
    bool truck_view;
} PhotoFrame;
/* Supply the packed peer trucks' submitted vertices after world_draw.
 * The pointer is borrowed until the next frame. */
void world_photo_peer(const Vtx *mesh, int n);
void world_photo_sites(const Vtx *mesh, int n);
void world_photo_wreck(const Vtx *mesh, int n);
PhotoFrame world_photo_frame(float cx, float cy, float cz, float fx, float fy, float fz, float time,
                             float zoom);
const char *world_animal_name(int kind);
int world_animal_count(void);
const char *world_animal_note(int kind);
const char *world_animal_fact(int kind);
const char *world_animal_rarity(int kind);
bool world_animal_flying(int kind);
bool world_animal_secret(int kind);
bool world_animal_rare(int kind);
/* Posed creature for the field guide. Vertices are relative to the streaming origin.
 * facing uses the drive frame: 0 looks along +Z, forward is (sin facing, cos facing). */
float world_field_focus(int kind);
int world_field_model(Vtx *v, int cap, int kind, float time, float x, float y, float z, float facing,
                      int climate, bool hidden);
int world_gallery(Vtx *v, int cap, int kind, float time, float x, float y, float z, float facing);
int world_mystery(Vtx *v, int cap, int kind, float time, float x, float y, float z, float facing);
int world_nearest_tree(float x, float z, float max_dist, float *out_x, float *out_z);
int world_touch_cabin(float x, float z, float max_dist, float *out_x, float *out_z);
/* Trees and cabins block driving. Rocks add to suspension height in metres. */
int world_obstacle(float x, float z);
typedef struct {
    float fx, fz, nose_rise, side_rise;
} Bumper;
bool world_block_wall(float x, float z, float y, Bumper bumper);
/* The wash is by the first cabin (district 0). Use a pass district for
 * the ridge and a pocket index for the mesa. t = 0..1 is the rock run,
 * -1..0 leads in from the road for the wash and ridge. */
enum CrawlLine { CRAWL_PRIMER, CRAWL_GRANITE, CRAWL_MESA, CRAWL_COUNT };
enum { MARBLE_PASS = CRAWL_COUNT, TRAIL_COUNT };
const char *world_crawl_name(int line);
void world_crawl_line(int line, int district, float t, float *x, float *z);
bool world_crawl_clear(float x, float z);
float world_rock_lift(float x, float z);
/* Height above bare ground under a rolling tyre. (fx,fz) is unit forward. */
float world_tyre_lift(float x, float z, float ground, float fx, float fz);
/* Use the fitted tyre radius (.42 or .47 m). The stock wrapper above uses .42 m. */
float world_tyre_lift_sized(float x, float z, float ground, float fx, float fz, float radius);
/* Roll of the wheel and hub support on the local terrain plane.
 * On a bank the tread meets a tilted slab to one side of the hub. */
typedef struct {
    float sin_roll, cos_roll, support;
} TyrePlane;
float world_tyre_contact(float x, float z, float ground, float fx, float fz, float radius,
                         const TyrePlane *plane);
int world_cabin_count(void);
void world_cabin_at(int index, float *x, float *z);
void world_set_cabins(const float *xs, const float *zs, int count);
void world_remember_cabin(float x, float z);
int world_ready_count(void);
int world_pending(void);
uint32_t world_seed(void);
int world_tris(void);
int world_clipped(void);
