#include "world.h"
#include "station.h"
#include "formation.h"
#include "surface.h"
#include "fractures.h"
#include "wildlife.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#ifdef __3DS__
#include <3ds.h>
#else
#define linearAlloc malloc
#define linearFree free
#endif

#define TREE_MAX 7
#define ROCK_MAX 4
#define ROCK_REACH 3.8f /* 2.66 m radius + .61 m shear + .50 m tyre corner */
#define ROCK_SINK .18f
#define ROCK_BURIAL .08f
#define SCRATCH_MAX 3000
#define LIFE_MAX 8
#define PER_LEVEL (SLOT_N * SLOT_N)

typedef struct {
    float remaining, vertical, lift, spin, angle, joint, swing, face;
} Tumble;
typedef struct {
    float x, z, phase, home_x, home_z;
    Tumble fall;
    float immunity;
    float vx, vz, alert, linger, stride;
    uint8_t kind;
} Animal;
typedef struct {
    float x, z, base_y, w, h, inv_radius_sq;
    float inv_width, inv_depth, shear;
    uint16_t start, end;
} Rock;

/* Offset and scale of the exposed shoulder on large rocks, in units of
 * the primary pyramid's half-width and height. Shared by mesh and tyres. */
static const struct {
    float x, y, z, w, h;
} shoulder = {-.18f, .22f, .12f, .58f, .46f};

typedef struct {
    int cx, cz;
    Vtx *vbo;
    int n;
    uint16_t begin, end_ground;
    /* Ranges before the stitching strip is prepended to the VBO. */
    uint16_t slabs, slab_end, stones, stone_end;
    float base, top;
    float tree_x[TREE_MAX], tree_z[TREE_MAX];
    uint16_t first[TREE_MAX], end[TREE_MAX];
    int tree_count, has_cabin;
    float cabin_x, cabin_z;
    Rock rocks[ROCK_MAX];
    int rock_count, blocks;
} Chunk;
typedef struct {
    float x, z;
} Cabin;
typedef struct {
    float r, g, b;
} Color;
/* A fleeing animal may outlive the tile it was born on. Keep twice the
 * near-grid population and replace only distant entries when full. */
static Animal herd[PER_LEVEL * 2];
static int herd_count;
static uint32_t g_seed;
static bool g_new;
static Chunk g_slots[TILE_COUNT];
static int left[LAYERS], bottom[LAYERS], levels, pending, triangles, clipped;
static float origin_x, origin_z, g_px, g_pz, g_home_x, g_home_z;
static Vtx scratch[SCRATCH_MAX], *life;
static const Vtx *photo_peer;
static int peer_vertices, site_vertices, wreck_vertices;
static const Vtx *photo_sites, *photo_wreck;
void world_photo_sites(const Vtx *mesh, int n) {
    photo_sites = mesh;
    site_vertices = n;
}
void world_photo_wreck(const Vtx *mesh, int n) {
    photo_wreck = mesh;
    wreck_vertices = n;
}
static bool rendered;
static Cabin g_cabins[MAX_CABINS];
static int g_cabin_count;
static float sat(float x) {
    return x <= 0 ? 0 : x >= 1 ? 1 : x;
}
static Color mix(Color a, Color b, float k) {
    return (Color){a.r + (b.r - a.r) * k, a.g + (b.g - a.g) * k, a.b + (b.b - a.b) * k};
}
static Color shade(Color a, float k) {
    return (Color){a.r * k, a.g * k, a.b * k};
}
static uint32_t mix_hash(int x, int z, int salt) {
    uint32_t n = (uint32_t)x * 198491317u ^ (uint32_t)z * 6542989u ^ g_seed ^ (uint32_t)salt * 9737333u;
    n ^= n >> 16;
    n *= 2246822519u;
    n ^= n >> 13;
    return n;
}
static int pyramid(Vtx *v, int n, float x, float y, float z, float w, float h, Color c) {
    const float dx[5] = {-1, 1, 1, -1, -1}, dz[5] = {-1, -1, 1, 1, -1};
    const float light[4] = {.88f, 1.14f, .75f, .62f};
    for (int i = 0; i < 4; i++) {
        Color s = shade(c, light[i]);
        n = mesh_tri(v, n, SCRATCH_MAX, x + dx[i] * w, y, z + dz[i] * w, x + dx[i + 1] * w, y,
                     z + dz[i + 1] * w, x, y + h, z, s.r, s.g, s.b, 1);
    }
    return n;
}
static int add_rock(Vtx *v, int n, float x, float y, float z, float w, float h, uint32_t key) {
    Color c = mix((Color){.40f, .36f, .32f}, (Color){.66f, .62f, .56f}, (key & 255) / 255.f);
    if (biome_world() == BIOME_REDROCK) c = (Color){c.r * 1.3f, c.g * .8f, c.b * .54f};
    if (biome_world() == BIOME_FROST) c = (Color){c.b, c.g + .1f, c.r + .2f};
    n = pyramid(v, n, x, y - h * ROCK_SINK, z, w, h, c);
    if (w > .55f)
        n = pyramid(v, n, x + w * .22f, y - h * .05f, z - w * .16f, w * .48f, h * .55f, shade(c, .82f));
    if (w > 1.05f)
        n = pyramid(v, n, x + w * shoulder.x, y + h * shoulder.y, z + w * shoulder.z, w * shoulder.w,
                    h * shoulder.h, shade(c, 1.08f));
    return n;
}
/* An alpine boulder has a sheared octagonal footprint, a steeper flank
 * and a broad cap. Height is relative to the hillside below each vertex,
 * so the mesh and the tyre profile both follow the grade on a traverse. */
static float outcrop_height(const Rock *r, float dx, float dz) {
    float u = fabsf(dx - r->shear * dz) * r->inv_width;
    float v = fabsf(dz) * r->inv_depth;
    /* Ring vertices are at d = 0, .45 and 1. The two linear slopes
     * interpolate the cap (+1 to +.70) and flank (+.70 to -.18). */
    float side = u > v ? u : v;
    if (side >= 1) return 0;
    float bevel = (u + v) * (1.f / 1.4f);
    float d = side > bevel ? side : bevel;
    float fraction = d < .45f ? 1 - d * (2.f / 3.f) : 1.42f - 1.6f * d;
    return fraction > 0 ? r->h * fraction : 0;
}

typedef struct {
    float y, dx, dz;
} GroundPlane;

static int outcrop(Chunk *s, int n, float x, float y, float z, uint32_t key, int level,
                   GroundPlane plane) {
    int start = n;
    float w = 1.68f + .14f * ((key >> 24) & 7);
    float depth = 1.62f + .13f * ((key >> 27) & 7);
    float shear = -.24f + .16f * (key >> 30);
    float h = .44f * fminf(w, depth) + .11f * ((key >> 8) & 3);
    /* Mix flattened shelves and taller blocks at the same footprint. */
    static const float relief[] = {.52f, 1.16f, 1, .80f};
    h *= relief[(key >> 4) & 3];
    if (!level) {
        s->rocks[s->rock_count++] = (Rock){.x = x,
                                           .z = z,
                                           .base_y = y,
                                           .h = h,
                                           .w = fmaxf(w + depth * fabsf(shear), depth),
                                           .inv_width = 1 / w,
                                           .inv_depth = 1 / depth,
                                           .shear = shear};
    }
    Color rock = mix((Color){.28f, .31f, .37f}, (Color){.57f, .50f, .42f}, ((key >> 14) & 7) / 7.f);
    if (biome_world() == BIOME_REDROCK) rock = (Color){rock.r + .26f, rock.g * .8f, rock.b * .5f};
    float snow =
        biome_world() < 0 ? sat((y - 300) / 140) * ((key & 3) / 3.f) : biome_world() == BIOME_FROST;
    Color cap = mix(rock, (Color){.89f, .94f, .99f}, snow);
    const float u[] = {-.4f, .4f, 1, 1, .4f, -.4f, -1, -1};
    const float v[] = {-1, -1, -.4f, .4f, 1, 1, .4f, -.4f};
    const float light[] = {.86f, 1.04f, 1.12f, .92f, .81f, .63f, .56f, .70f};
    struct Corner {
        float x, y, z, bx, by, bz;
    } p[8];
    for (int i = 0; i < 8; i++) {
        float dz = depth * v[i], dx = w * u[i] + shear * dz;
        struct Corner *a = p + i;
        a->x = x + dx;
        a->z = z + dz;
        a->y = level ? y + dx * plane.dx + dz * plane.dz - .42f * level
                     : world_height(a->x, a->z) - .18f * h;
        if (level == 0) {
            a->bx = x + .45f * dx;
            a->bz = z + .45f * dz;
            a->by = world_height(a->bx, a->bz) + .70f * h;
        }
    }
    for (int i = 0; i < 8; i++) {
        const struct Corner *a = &p[i], *b = &p[(i + 1) & 7];
        Color c = shade(rock, light[i]);
        if (level) {
            n = mesh_tri(scratch, n, SCRATCH_MAX, a->x, a->y, a->z, b->x, b->y, b->z, x, y + h, z, c.r,
                         c.g, c.b, 1);
            continue;
        }
        n = mesh_tri(scratch, n, SCRATCH_MAX, a->x, a->y, a->z, b->x, b->y, b->z, a->bx, a->by, a->bz,
                     c.r, c.g, c.b, 1);
        c = shade(c, .88f);
        n = mesh_tri(scratch, n, SCRATCH_MAX, b->x, b->y, b->z, b->bx, b->by, b->bz, a->bx, a->by, a->bz,
                     c.r, c.g, c.b, 1);
        c = shade(cap, .69f + .40f * light[i]);
        n = mesh_tri(scratch, n, SCRATCH_MAX, a->bx, a->by, a->bz, b->bx, b->by, b->bz, x, y + h, z, c.r,
                     c.g, c.b, 1);
    }
    if (!level) {
        Rock *r = &s->rocks[s->rock_count - 1];
        r->start = start;
        r->end = n;
    }
    return n;
}

/* Tabulate R - sqrt(R^2 - u^2) for both tyres. Shared offsets keep a
 * larger tyre from missing a narrow peak reached by the stock tread. */
static const float offset[] = {0, .08f, .16f, .24f, .32f, .40f, .46f};
static const float stock[] = {0, .007689f, .031670f, .075326f, .147971f, .291938f};
static const float large[] = {0, .006859f, .028072f, .065896f, .125762f, .223221f, .373563f};
#include "talus.h"

static int add_cabin(Vtx *v, int n, float x, float z) {
    float y = world_height(x, z);
    bool adobe = biome_world() == BIOME_REDROCK, snow = biome_world() == BIOME_FROST;
    float peak = y + (snow ? 5.6f : 4.25f);
    n = mesh_box(v, n, SCRATCH_MAX, x, y - .24f, z, 2.9f, .6f, 2.1f, .29f, .24f, .21f, 1);
    Color wall = adobe  ? (Color){.91f, .61f, .37f}
                 : snow ? (Color){.52f, .24f, .15f}
                        : (Color){.68f, .43f, .24f};
    n = mesh_box(v, n, SCRATCH_MAX, x, y + 1.4f, z, 2.5f, 1.2f, 1.85f, wall.r, wall.g, wall.b, 1);
    if (adobe) {
        /* Flat adobe cap with projecting timber rafters. */
        n = mesh_box(v, n, SCRATCH_MAX, x, y + 2.8f, z, 2.57f, .29f, 1.93f, .82f, .455f, .28f, 1);
        for (int i = -2; i <= 2; i++)
            n = mesh_box(v, n, SCRATCH_MAX, x + i, y + 2.4f, z, .1f, .1f, 2.2f, .34f, .2f, .14f, 1);
    }
    for (int i = -1; i <= 1; i += 2) {
        if (!adobe) {
            float side = x + i * 3;
            Color roof = snow ? (Color){.89f, .94f, 1} : (Color){.72f, .17f, .12f};
            if (i < 0) roof = shade(roof, .72f);
            n = mesh_quad(v, n, SCRATCH_MAX, side, y + 2.45f, z - 2.25f, x, peak, z - 2.25f, x, peak,
                          z + 2.25f, side, y + 2.45f, z + 2.25f, roof.r, roof.g, roof.b, 1);
            float fz = z + i * 1.85f;
            n = mesh_tri(v, n, SCRATCH_MAX, x - 2.5f, y + 2.55f, fz, x + 2.5f, y + 2.55f, fz, x, peak,
                         fz, .43f, .26f, .16f, 1);
        }
        n = mesh_box(v, n, SCRATCH_MAX, x + i * 1.6f, y + 1.6f, z - 1.88f, .5f, .52f, .05f, 1, .81f,
                     .41f, 1);
        n = mesh_box(v, n, SCRATCH_MAX, x + i * 2.52f, y + 1.6f, z, .05f, .52f, .76f, 1, .81f, .41f, 1);
    }
    n = mesh_box(v, n, SCRATCH_MAX, x, y + 1.25f, z - 1.88f, .48f, .92f, .08f, adobe ? .08f : .26f,
                 adobe ? .46f : .17f, adobe ? .50f : .12f, 1);
    return mesh_box(v, n, SCRATCH_MAX, x - 1.6f, y + (snow ? 4.2f : 3.5f), z + .9f, .28f, .95f, .28f,
                    .29f, .25f, .24f, 1);
}

/* Wheel ruts follow the carved bench independently of the coarse grass
 * colours. Each longitudinal strip belongs to exactly one near tile. */
static int ruts(int n, float ox, float oz) {
    Color tread = biome_world() == BIOME_FROST ? (Color){.45f, .57f, .73f} : (Color){.64f, .423f, .25f};
    for (int route = 0; route < 2; route++)
        for (int k = 0; k < 10; k++) {
            float z = oz + 1.5f * k, end = z + 1.5f;
            TrailPoint a = world_trail(z), b = world_trail(end);
            if (route) {
                TrailPoint h = world_pass(z);
                if (a.x - h.x < 2 || (biome_world() >= 0 && a.x - h.x > 23)) continue;
                a = h;
                b = world_pass(end);
            }
            if (a.x < ox || a.x >= ox + CHUNK_WORLD) continue;
            float aw = hypotf(1, a.dx_dz), bw = hypotf(1, b.dx_dz);
            for (int side = -1; side <= 1; side += 2) {
                float ax = a.x + side * aw * .88f, bx = b.x + side * bw * .88f;
                float y = world_height(ax, z) + .047f, h = world_height(bx, end) + .047f;
                n = mesh_quad(scratch, n, SCRATCH_MAX, ax - aw * .17f, y, z, ax + aw * .17f, y, z,
                              bx + bw * .17f, h, end, bx - bw * .17f, h, end, tread.r, tread.g, tread.b,
                              1);
            }
        }
    return n;
}
static void remember_animal(float x, float z, int kind, float phase) {
    int replace = 0;
    float furthest = -1;
    for (int i = 0; i < herd_count; i++) {
        Animal *a = &herd[i];
        if (a->home_x == x && a->home_z == z) return;
        float dx = a->x - g_px, dz = a->z - g_pz;
        float hx = a->home_x - g_px, hz = a->home_z - g_pz;
        float score = fminf(dx * dx + dz * dz, hx * hx + hz * hz);
        if (score > furthest) {
            replace = i;
            furthest = score;
        }
    }
    if (herd_count < PER_LEVEL * 2) replace = herd_count++;
    herd[replace] =
        (Animal){.x = x, .z = z, .home_x = x, .home_z = z, .phase = phase, .kind = (uint8_t)kind};
}

enum Cover { BARE, GRASS, STRAW, BLOOMS, GLAZE };
typedef struct {
    float x, y, z;
    Color c;
    float bedding;
    enum Cover cover;
    float wood;
} Point;
static float near_grid[PER_LEVEL][CHUNK_N + 1][CHUNK_N + 1];
static Point grid[CHUNK_N + 1][CHUNK_N + 1];

/* The distant triangular surface can differ markedly from the elevation
 * field at a cliff. Grow roots and scree on that plane. For the simple
 * distant boulders this also avoids eight costly height samples each. */
static GroundPlane terrain_plane(float x, float z, int level) {
    int cells = level == 2 ? 6 : CHUNK_N;
    float inv = level == 2 ? .1f : level ? 1.f / 3 : (float)CHUNK_N / CHUNK_WORLD;
    float u = (x - grid[0][0].x) * inv, v = (z - grid[0][0].z) * inv;
    int i = u >= cells ? cells - 1 : (int)u;
    int j = v >= cells ? cells - 1 : (int)v;
    u -= i;
    v -= j;
    float a = grid[j][i].y, c = grid[j + 1][i + 1].y;
    float dx = u > v ? grid[j][i + 1].y - a : c - grid[j + 1][i].y;
    float dz = c - a - dx;
    return (GroundPlane){a + u * dx + v * dz, dx * inv, dz * inv};
}

#include "grove.h"
#include "blockfield.h"

/* Select after occupancy so a long roster never increases the number of
 * rolls per tile. Weights are local to the habitat, and the secret keeps
 * its own single ticket in 10,000, independent of roster size. */
static int resident(unsigned habitat, unsigned ticket, uint32_t draw) {
    static const uint8_t weight[] = {12, 5, 2, 0};
    if (!habitat) return -1;
    if (ticket == 9999) return BIGFOOT;
    unsigned total = 0;
    for (int k = 0; k < ANIMAL_KINDS; k++)
        if (species[k].habitats & habitat) total += weight[species[k].rarity];
    if (!total) return -1;
    draw %= total;
    for (int k = 0; k < ANIMAL_KINDS; k++) {
        if (!(species[k].habitats & habitat)) continue;
        unsigned w = weight[species[k].rarity];
        if (draw < w) return k;
        draw -= w;
    }
    return -1;
}
static bool occupied_tile(uint32_t key, float x, float z) {
    return key % 100 < 22 || (key % 5 == 0 && world_canyon(x, z) > .5f);
}

/* Vary tree density across the same large stands as the ground cover. */
static bool wooded(WorldSample a, uint32_t key) {
    int climate = biome_world();
    if (climate == BIOME_REDROCK)
        return a.height < 8 ? key % 8 == 0 : a.rock < .52f && a.moisture > .38f && key % 11 == 0;
    if (a.height > 242 + (key % 32) || a.rock >= .52f) return false;
    if (climate == BIOME_PINE) return a.moisture >= .34f && key % 10 < (a.moisture < .52f ? 3u : 6u);
    if (climate == BIOME_FROST) return a.moisture > .48f && key % 10 < 5;
    return key % 5 < 2 && a.height < 185 + (key % 32);
}

/* The launch beach is reserved for the truck. Grow palms along its
 * two shoulders while leaving a clear line under the centre arch. */
static bool palm_bank(float x, float z) {
    if (world_spring_bank(x, z)) return true;
    Precinct p = world_precinct((int)floorf(z / 1200));
    float side = fabsf(x - p.x - 80), end = fabsf(z - p.z);
    return !(p.band % 3) && side > 10 && side < 30 && end > 22 && end < 49;
}

static bool oasis_bank(float x, float z) {
    if (world_spring_bank(x, z)) return true;
    Precinct p = world_precinct((int)floorf(z / 1200));
    float side = fabsf(x - p.x - 80), end = fabsf(z - p.z);
    return !(p.band % 3) && side > 5 && side < 33 && end > 16 && end < 51;
}

/* Darken the soil beneath the crown and slightly away from the sun. Each
 * interior grid point occurs six times in the initial triangle array. Leave
 * the outer row shared with the next tile alone to avoid hard colour seams. */
static void canopy_shade(float x, float z, float h, int level) {
    float step = (CHUNK_WORLD / CHUNK_N) * (1 << level);
    float radius = (1.42f + h * .27f) / step;
    float px = (x - grid[0][0].x - h * .175f) / step;
    float pz = (z - grid[0][0].z + h * .08f) / step;
    float inv = 1 / (radius * radius);
    const int row = 6 * CHUNK_N;
    const int near[] = {0, 3, 1 - 6, 5 - row, 2 - row - 6, 4 - row - 6};
    for (int j = (int)(pz - radius) + 1; j <= pz + radius; ++j)
        for (int i = (int)(px - radius) + 1; i <= px + radius; ++i) {
            if (j < 1 || i < 1 || j >= CHUNK_N || i >= CHUNK_N) continue;
            float u = i - px, v = j - pz;
            float shadow = 1 - (u * u + v * v) * inv;
            if (shadow <= 0) continue;
            Vtx *p = scratch + j * row + i * 6;
            for (int k = 0; k < 6; ++k) {
                Vtx *q = p + near[k];
                q->r *= 1 - .48f * shadow;
                q->g *= 1 - .38f * shadow;
                q->b *= 1 - .22f * shadow;
            }
        }
}

/* Continue woods across the next two hillsides. Each pair grows on its
 * actual triangle plane, using only the coarse mesh's existing samples.
 * No distant trunks, collision entries or extra terrain queries. */
static int hillside(int n, int level, int cx, int cz) {
    int climate = biome_world();
    if (level > 4 || climate < 0 || climate == BIOME_REDROCK) return n;
    bool frost = climate == BIOME_FROST;
    for (int j = 0; j < 6; ++j)
        for (int i = 0; i < 6; ++i) {
            const Point *a = &grid[j][i], *c = &grid[j + 1][i + 1];
            float wet = .5f * (a->wood + c->wood);
            if (wet < (frost ? .48f : .38f) || a->y < 2 || c->y < 2 || a->y > 246 || c->y > 246)
                continue;
            uint32_t key = mix_hash(cx * 6 + i, cz * 6 + j, 48 + level);
            if (key % 10 >= (wet < .52f ? 4u : 8u)) continue;
            for (int t = 0; t < 2; t++) {
                const Point *b = t ? &grid[j + 1][i] : &grid[j][i + 1];
                if (b->y < 2 || b->y > 260 || b->wood < .24f) continue;
                float u = .12f + .013f * ((key >> 9) & 15);
                float v = .21f + .017f * ((key >> 13) & 15);
                float x = a->x + u * (b->x - a->x) + v * (c->x - a->x);
                float z = a->z + u * (b->z - a->z) + v * (c->z - a->z);
                float y = a->y + u * (b->y - a->y) + v * (c->y - a->y);
                float h = 6 + .52f * ((key >> 18) & 15);
                Color tint = needles(frost, key);
                if (frost)
                    tint = mix(tint, (Color){.84f, .91f, .96f}, .32f);
                else if (aspen_stand(wet, key))
                    tint = aspen_color(wet, key);
                n = treetop(n, x, y, z, h, h * .34f, tint);
                key = key * 1664525u + 1013904223u;
            }
        }
    return n;
}

static bool lane_reserved(float x, float z, WorldSample a) {
    float near_z = 24 + 300 * roundf((z - 24) / 300);
    float near_x = world_trail(near_z).x - 11;
    // Reserve the whole canopy, even where it crosses a tile boundary.
    if (fabsf(z - near_z) < 3.5f) {
        int stop = station_index(near_z);
        if (near_z == 24.f + 600.f * stop && fabsf(x - station_at(stop).x - .55f) < 3.1f)
            return true;
    }
    return (fabsf(z - world_ford_z(z)) < 10 && x >= world_trail(z).x - 2 &&
            x <= world_river_x(z) + 65) ||
           world_reserved(x, z) || world_crawl_clear(x, z) || a.trail > 0 ||
           (fabsf(x - near_x) < 4 && fabsf(z - near_z) < 4);
}

/* Keep climbable rock and tree slots stable on existing routes. If the
 * first spot is now occupied, try the other quadrants of this tile without
 * rolling a second animal. Reclassify each site at habitat boundaries. */
static void place_resident(Chunk *s, float ox, float oz, uint32_t key, unsigned habitat) {
    static const unsigned flips[] = {0, 0x800800, 0x800, 0x800000};
    for (int i = 0; i < 4; i++) {
        uint32_t pos = key ^ flips[i];
        float x = ox + CHUNK_WORLD * (((pos & 4095) + .5f) / 4096);
        float z = oz + CHUNK_WORLD * ((((pos >> 12) & 4095) + .5f) / 4096);
        bool clear = true;
        for (int j = 0; j < s->rock_count; ++j) {
            const Rock *r = &s->rocks[j];
            float dx = x - r->x, dz = z - r->z;
            float margin = (r->inv_width > 0 ? 3.6f : r->w) + .85f;
            if (dx * dx + dz * dz < margin * margin) clear = false;
        }
        for (int j = 0; j < s->tree_count; ++j) {
            float dx = x - s->tree_x[j], dz = z - s->tree_z[j];
            if (dx * dx + dz * dz < 2.25f) clear = false;
        }
        if (!clear) continue;
        if (i) {
            WorldSample a = world_sample(x, z);
            if (a.height < 0 || lane_reserved(x, z, a)) continue;
            habitat = habitat_at(x, z, a);
            if (formations_clear(x, z) && habitat != OASIS) continue;
        }
        int kind = resident(habitat, (key / 100) % 10000, mix_hash(s->cx, s->cz, 133));
        if (kind >= 0) remember_animal(x, z, kind, (key & 255) / 40.f);
        return;
    }
}

/* The cabin sits just off the hardpack. Its pullout is always on the
 * centreline, even on a banked bend. */
static int props(Chunk *s, int n, float ox, float oz, int level) {
    if (level > 2) return hillside(n, level, s->cx, s->cz);
    if (level == 0) n = ruts(n, ox, oz);
    float size = CHUNK_WORLD * (1 << level);
    float cz = 24 + 300 * ceilf((oz - 24) / 300);
    float cx = world_trail(cz).x - 11;
    if (cz < oz + size && cx >= ox && cx < ox + size) {
        s->has_cabin = 1;
        s->cabin_x = cx;
        s->cabin_z = cz;
        n = add_cabin(scratch, n, cx, cz);
    }
    /* Match nearby trees across detail boundaries. Only thin the distant
     * stand. Keep collision and animal data exclusively on the finest grid. */
    uint32_t animal_key = 0;
    unsigned home = 0;
    int span = 1 << level;
    int limit = level == 0 ? 7 : level == 1 ? 5 : 2;
    for (int jz = 0; jz < span; jz++)
        for (int ix = 0; ix < span; ix++)
            for (int i = 0; i < limit; i++) {
                uint32_t key = mix_hash(s->cx * span + ix, s->cz * span + jz, 31 + i);
                float x = ox + CHUNK_WORLD * (ix + ((key & 4095) + .5f) / 4096);
                float z = oz + CHUNK_WORLD * (jz + (((key >> 12) & 4095) + .5f) / 4096);
                WorldSample a = world_sample(x, z);
                float y = a.height;
                bool ice = surface_ice(a);
                bool candidate = !level && !i && y >= 0 && occupied_tile(key, x, z);
                if (y < 0 || (ice && !candidate)) continue;
                bool palm = biome_world() == BIOME_REDROCK && y < 8 && (key % 3) &&
                            palm_bank(x, z) && (key % 3 == 1 || !world_spring_bank(x, z));
                if (lane_reserved(x, z, a)) continue;
                unsigned habitat = candidate ? habitat_at(x, z, a) : 0;
                /* The viaduct reserves its whole basin against static props.
                 * Allow wildlife only on the exposed beaches beyond the deck. */
                bool reserved = !palm && formations_clear(x, z);
                if (candidate && (!reserved || habitat == OASIS)) {
                    home = habitat;
                    animal_key = key;
                    /* Preserve High Country rock and tree slots outside the old range. */
                    if (y > 1 && (biome_world() == BIOME_FROST || y < 195)) continue;
                }
                if (ice || (!palm && y < .7f) || reserved) continue;
                if (biome_world() >= 0 && x < world_trail(z).x - 13 &&
                    x < world_pass(z).x + 21 && x > world_spur(z).x - 18 &&
                    world_trail(z).x - world_pass(z).x > 19) continue;
                GroundPlane plane = terrain_plane(x, z, level);
                if (level) {
                    a.height = y = plane.y;
                    if (y < 0) continue;
                }
                if ((palm || wooded(a, key)) && fabsf(x - nearest_trail(x, z).x) > 5) {
                    int start = n;
                    float h = 4.3f + (key >> 24) * .024f;
                    if (level < 2) canopy_shade(x, z, h, level);
                    /* Keep every anchor but use the leaner 48-vertex model
                     * if an exceptionally busy bank has left little room. */
                    int detail = !level && n + 156 >= GARDEN_LIMIT ? 1 : level;
                    n = add_tree(n, x, a, z, h, key, detail, palm);
                    if (!level && s->tree_count < TREE_MAX) {
                        int j = s->tree_count++;
                        s->tree_x[j] = x;
                        s->tree_z[j] = z;
                        s->first[j] = start;
                        s->end[j] = n;
                    }
                } else if (y >= 212) {
                    /* Keep the largest stones visible on approach and
                     * reserve an open line along each mountain track.
                     * i == 0 and i == 1 still place the climbable outcrops.
                     * One wide slab may use a leftover slot farther off the road. */
                    if (i > 1) {
                        if (i == 2 && level == 0 && s->rock_count < ROCK_MAX && (key % 4) == 0) {
                            TrailPoint path = nearest_trail(x, z);
                            float dx = x - path.x;
                            if (dx * dx > 400.f * (1 + path.dx_dz * path.dx_dz)) {
                                float w = 1.9f + (key & 3) * .15f;
                                float h = .42f + ((key >> 3) & 3) * .06f;
                                float base = y - ROCK_BURIAL, radius = w + .26f;
                                s->rocks[s->rock_count++] =
                                    (Rock){.x = x,
                                           .z = z,
                                           .base_y = base,
                                           .w = w,
                                           .h = h,
                                           .inv_radius_sq = 1.f / (radius * radius)};
                                n = add_rock(scratch, n, x, base, z, w, h, key);
                            }
                        }
                        continue;
                    }
                    if ((i == 1 && (level > 1 || key % 2)) || (level == 2 && ((key >> 24) & 7) < 4) ||
                        (!level && s->rock_count == ROCK_MAX))
                        continue;
                    TrailPoint path = nearest_trail(x, z);
                    float dx = x - path.x;
                    if (dx * dx > 36 * (1 + path.dx_dz * path.dx_dz) &&
                        (biome_world() < 0 || plane.dx * plane.dx + plane.dz * plane.dz < 1.1f))
                        n = outcrop(s, n, x, y, z, key, level, plane);
                } else if (level == 0 && s->rock_count < ROCK_MAX && (key % 3) != 1 && y > .8f &&
                           (biome_world() != BIOME_REDROCK || a.rock > .28f) &&
                           (biome_world() != BIOME_PINE || a.moisture >= .34f || key % 9 == 0) &&
                           fabsf(x - nearest_trail(x, z).x) > 7.5f) {
                    unsigned sz = key % 9u;
                    float w = sz < 4   ? .26f + (key & 7) * .025f
                              : sz < 7 ? .62f + (key & 7) * .05f
                                       : 1.15f + (key & 7) * .07f;
                    float h = sz < 4   ? .20f + ((key >> 3) & 7) * .02f
                              : sz < 7 ? .40f + ((key >> 3) & 7) * .035f
                                       : .78f + ((key >> 3) & 7) * .05f;
                    float base = y - ROCK_BURIAL, radius = w + .26f;
                    s->rocks[s->rock_count++] = (Rock){.x = x,
                                                       .z = z,
                                                       .base_y = base,
                                                       .w = w,
                                                       .h = h,
                                                       .inv_radius_sq = 1.f / (radius * radius)};
                    n = add_rock(scratch, n, x, base, z, w, h, key);
                }
            }
    s->stones = s->stone_end = n;
    n = garden_mesh(s, n, ox, oz, level);
    if (home) place_resident(s, ox, oz, animal_key, home);
    return n;
}
static Point sample(float x, float z, int level) {
    WorldSample a = world_ground_sample(x, z);
    SurfaceKind ground = surface_ground(a);
    int climate = biome_world();
    if (climate == BIOME_FROST) {
        if (ground == SURF_ICE) {
            /* Broad seams of clear blue ice under a milky, frosted skin. */
            float vein = x * .033f - z * .057f;
            float glaze = sat(fabsf(vein - floorf(vein + .5f)) * 3);
            Color ice = mix((Color){.32f, .63f, .84f}, (Color){.58f, .86f, .96f}, glaze);
            return (Point){x, a.height, z, ice, 0, GLAZE, 0};
        }
        Color snow = mix((Color){.74f, .83f, .97f}, (Color){.995f, .99f, .98f}, a.moisture);
        snow = mix(snow, (Color){.46f, .55f, .69f}, sat((a.rock - .5f) * .72f));
        if (level < 3) {
            float packed = sat(2.8f * (a.trail - .33f) + .9f * (.37f - a.moisture));
            Color crust = mix((Color){.47f, .54f, .68f}, (Color){.82f, .90f, .98f}, a.moisture);
            snow = mix(snow, crust, packed);
        }
        return (Point){x, a.height, z, snow, 0, BARE, a.rock < .53f ? a.moisture : 0};
    }
    Color meadow = climate == BIOME_PINE
                       ? mix((Color){1, .69f, .265f}, (Color){.17f, .37f, .215f},
                             sat((a.moisture - .34f) * 2.38f))
                       : mix((Color){.78f, .68f, .37f}, (Color){.24f, .48f, .31f}, a.moisture);
    Color stone = mix((Color){.66f, .62f, .575f}, (Color){.365f, .46f, .56f}, a.moisture);
    Color c = mix(meadow, stone, sat(a.rock * 1.4f - .23f));
    /* The same seeded patches drive the tyres. Vertex interpolation softens
     * their edges while the exposed gravel and river bars stay legible. */
    if (ground == SURF_MUD)
        c = mix((Color){.43f, .30f, .20f}, (Color){.29f, .20f, .16f}, sat((a.moisture - .76f) * 4));
    else if (ground == SURF_SAND)
        c = mix((Color){.92f, .79f, .51f}, (Color){.78f, .68f, .50f}, a.moisture);
    else if (ground == SURF_ROCK)
        c = stone;
    /* Off-trail bedrock reads a little stonier. Snow and the road tint still cover it. */
    c = mix(c, stone, sat((a.rock - .4f) * 1.2f) * (1.f - a.trail));
    float snow = sat(surface_snow(a));
    c = mix(c, (Color){.94f, .95f, .93f}, snow);
    if (level < 3) {
        Color track = mix((Color){.76f, .52f, .32f}, (Color){.74f, .78f, .81f}, snow);
        c = mix(c, track, a.trail * (1 - .16f * level));
    }
    float red = climate < 0 ? world_redrock(x, z) : climate == BIOME_REDROCK;
    if (red > 0) {
        Color sand = climate < 0 ? (Color){.96f, .67f, .425f}
                                 : mix((Color){1, .76f, .505f}, (Color){.90f, .535f, .325f}, a.moisture);
        Color wall = {.85f, .437f, .30f};
        float clay = sat((a.rock - .25f) * 1.65f);
        // Bake the dipping sandstone layers into streamed vertex colours.
        // No texture units or additional shader outputs in the world pass.
        static const float layers[12] = {.80f, .94f,  1,    .98f, 1.11f, 1,
                                         .95f, 1.04f, .90f, .86f, 1.08f, 1};
        float bed = a.height * .60f + x * .009375f - z * .01875f;
        int band = (int)floorf(bed) % 12;
        if (band < 0) band += 12;
        c = mix(c, mix(sand, shade(wall, layers[band]), clay), red);
        if (climate == BIOME_REDROCK) {
            c = mix(c, (Color){1, .865f, .63f}, sat(1 - a.height * .68f));
            if (level < 3) {
                Color path = mix((Color){.975f, .64f, .38f}, (Color){.62f, .267f, .201f},
                                 sat(a.moisture * .87f + a.rock * .32f));
                c = mix(c, path, a.trail);
            }
            if (a.height >= 0 && a.height < 6 && world_spring_bank(x, z))
                c = mix(c, (Color){.46f, .51f, .205f}, sat(a.moisture + .08f));
        }
    }
    float bog = world_bog(x, z);
    if (bog > 0) c = mix(c, (Color){.31f, .215f, .145f}, bog * .90f);
    if (snow > 0 && a.height > 230 && world_crawl_clear(x, z)) {
        int r = (int)floorf(z / 3600.f);
        float bed = sat((21 - fabsf(z - world_fan_z(r))) * .08f);
        c = mix(c, (Color){.31f, .32f, .33f}, snow * bed * .76f);
    }
    bool dry_grass = false;
    int band = (int)floorf(z / 1200);
    if (climate != BIOME_PINE && !(band % 3) && z - 1200.f * band < 380) {
        Precinct p = world_precinct(band);
        float u = x - p.x, v = z - p.z;
        float warm = sat((u + 68) / 27) * sat((v + 56) / 30) * sat((206 - v) / 20) *
                     fmaxf(sat((40 - u) / 16), sat((144 - u) / 28) * sat((67 - fabsf(v)) / 29));
        Color shell = mix((Color){.81f, .43f, .275f}, (Color){.96f, .745f, .50f},
                          sat(1.05f - (a.rock - .55f) * 3.f + a.trail));
        if (warm > 0) {
            float line = fabsf(x - world_gate_line(p, v));
            // Broken shade in the folds, lit sand through both lines.
            float shadow = sat((line - 1.8f) * .25f) * sat((v - 3) / 12) * sat((132 - v) / 16);
            shell = mix(shell, (Color){.47f, .29f, .265f}, shadow * .7f * (1 - a.trail));
            dry_grass = (line > 2.6f && line < 6.2f && v > 5 && v < 134) ||
                        (fabsf(v) > 40 && fabsf(v) < 49 && fabsf(u - 80) < 29) ||
                        (fabsf(v - GATE_NORTH) < 26 && fabsf(u) > 15 && fabsf(u) < 24);
            if (dry_grass) shell = mix(shell, (Color){.87f, .54f, .20f}, .45f);
            c = mix(c, shell, warm);
        }
    }
    enum Cover cover =
        a.trail < .22f && a.rock < .61f && bog < .28f && (ground != SURF_MUD || a.moisture < .86f)
            ? (red > .25f ? STRAW : GRASS)
            : BARE;
    if (dry_grass) cover = STRAW;
    if (climate == BIOME_REDROCK && (a.height < .7f || a.moisture < .38f)) cover = BARE;
    if (climate == BIOME_PINE && cover && a.moisture < .34f) cover = BLOOMS;
    return (Point){x, a.height, z, c, red * sat((a.rock - .42f) * 2.1f), cover, a.rock < .53f ? a.moisture : 0};
}
/* Cache the colour at the terrain vertex, not a separate flat normal
 * at each of its six copies. The local concavity term darkens the foot
 * of a crag, and the upward component leaves snow on shelves only. */
static void light_grid(int cells, float step) {
    int climate = biome_world();
    for (int j = 0; j <= cells; ++j) {
        for (int i = 0; i <= cells; ++i) {
            Point *a = &grid[j][i];
            float left = i ? a[-1].y - a->y : 0, right = i < cells ? a[1].y - a->y : 0;
            float back = j ? grid[j - 1][i].y - a->y : 0;
            float front = j < cells ? grid[j + 1][i].y - a->y : 0;
            float dx = (right - left) * (i && i < cells ? .5f : 1);
            float dz = (front - back) * (j && j < cells ? .5f : 1);
            float inv = 1 / sqrtf(step * step + dx * dx + dz * dz);
            float ao = (i && i < cells ? left + right : 0) + (j && j < cells ? front + back : 0);
            float hollow = sat(ao * (.35f / step));
            float sun = sat((.75f * step - .61f * dx + .33f * dz) * inv);
            float steep = a->cover == GLAZE ? 0 : sat((.90f - step * inv) * 2.23f);
            Color tint = a->c;
            if (climate == BIOME_REDROCK) {
                float ledge = .055f * a->y - .0035f * a->z + .0024f * a->x;
                float seam = sat(fabsf(ledge - floorf(ledge + .5f)) * 5);
                Color clay = mix((Color){.65f, .31f, .255f}, (Color){.91f, .48f, .31f}, seam);
                tint = mix(tint, clay, steep * .92f);
            } else {
                Color granite = mix((Color){.38f, .46f, .56f}, (Color){.64f, .61f, .60f},
                                    sat(.35f + .71f * sun - .5f * hollow));
                tint = mix(tint, granite, steep);
            }
            if (a->cover == GLAZE) {
                sun = .60f + .36f * sun;
                hollow *= .2f;
            }
            float k = (.50f + .68f * sun) * (1 - .32f * hollow);
            float cold = (1 - sun) * (climate == BIOME_REDROCK ? .05f : .12f);
            a->c = (Color){tint.r * (k - .45f * cold), tint.g * k,
                            tint.b * (k + cold) + cold * .45f};
        }
    }
}
static int ground_vertex(int n, const Point *p) {
    return mesh_vert(scratch, n, SCRATCH_MAX, p->x, p->y, p->z, p->c.r, p->c.g, p->c.b, 1);
}

/* A flat water sheet cuts through the same two ground triangles used
 * by the wheels. Depth warms the shallows without a second draw pass. */
static int water_vertex(int n, const Point *p) {
    float deep = sat(-p->y * .43f);
    Color c = mix((Color){.55f, .74f, .74f}, (Color){.12f, .58f, .68f}, deep);
    return mesh_vert(scratch, n, SCRATCH_MAX, p->x, 0, p->z, c.r, c.g, c.b, 1);
}

static int shoreline(int n, const Point *a, const Point *b, const Point *c) {
    if (a->y >= 0 && b->y >= 0 && c->y >= 0) return n;
    n = water_vertex(n, a);
    n = water_vertex(n, b);
    n = water_vertex(n, c);
    if ((a->y < 0 && b->y < 0 && c->y < 0) || fabsf(a->z - c->z) + fabsf(a->x - c->x) > 6 || n + 6 > SCRATCH_MAX) return n;
    /* Rotate to the isolated vertex. Both edges now straddle sea level. */
    if ((a->y < 0) == (b->y < 0)) {
        const Point *t = a; a = c; c = t;
    } else if ((a->y < 0) == (c->y < 0)) {
        const Point *t = a; a = b; b = t;
    }
    float p = a->y / (a->y - b->y), q = a->y / (a->y - c->y);
    float x = a->x + p * (b->x - a->x), z = a->z + p * (b->z - a->z);
    float u = a->x + q * (c->x - a->x), v = a->z + q * (c->z - a->z);
    float w = a->y < 0 ? -.10f : .10f;
    float r = sat(p + w), t = sat(q + w);
    return mesh_quad(scratch, n, SCRATCH_MAX, x, .025f, z, u, .025f, v,
                     a->x + t * (c->x - a->x), .024f, a->z + t * (c->z - a->z),
                     a->x + r * (b->x - a->x), .024f, a->z + r * (b->z - a->z),
                     .87f, .96f, .95f, 1);
}
/* Scatter on the rendered triangles. A coprime walk through the 100 cells
 * avoids piling blades on a single spot. All roots follow the local plane. */
static int verge(int n, int cx, int cz) {
    int end = n + 384;
    if (end > SCRATCH_MAX - 3) end = SCRATCH_MAX - 3;
    int start = mix_hash(cx, cz, 97) % (CHUNK_N * CHUNK_N);
    bool red = biome_world() == BIOME_REDROCK;
    /* Keep both the approach and the load-bearing surfaces of the rock
     * gardens free of decorative geometry. Only check nearby rows. */
    Garden g;
    bool crawl = (cz >= 1 && cz <= 3) || near_garden((cz + .5f) * CHUNK_WORLD,
                                                     CHUNK_WORLD * .5f + 4, &g);
    for (int j = 0; j < 56 && n + 15 <= end; ++j) {
        uint32_t k = mix_hash(cx, cz, j + 101);
        int cell = (start + 37 * j) % (CHUNK_N * CHUNK_N), i = cell % CHUNK_N, r = cell / CHUNK_N;
        Point a = grid[r][i], c = grid[r + 1][i + 1];
        Point b = k & 1 ? grid[r][i + 1] : grid[r + 1][i];
        float x = (a.x + b.x + c.x) / 3, y = (a.y + b.y + c.y) / 3, z = (a.z + b.z + c.z) / 3;
        if (a.cover == GLAZE) {
            if (b.cover == GLAZE && c.cover == GLAZE && (k & 2))
                n = mesh_tri(scratch, n, SCRATCH_MAX, a.x, y + .022f, a.z, c.x, y + .022f, c.z, x,
                             y + .022f, z + .39f, .84f, .98f, 1, 1);
            continue;
        }
        if (y < -.08f) {
            float w = .14f + .03f * (k >> 28);
            n = mesh_tri(scratch, n, SCRATCH_MAX, x - w, .02f, z, x + w, .02f, z + .025f, x, .02f,
                         z + .09f, .67f, .87f, .90f, 1);
            continue;
        }
        if (y > 223 || y < 0 || fabsf(c.y - a.y) > 1 || fabsf(b.y - a.y) > .85f) continue;
        bool lush = red && y < 8 && oasis_bank(x, z);
        if (!lush && (a.bedding > .15f || b.cover == BARE || a.cover == BARE)) continue;
        if (!lush && a.cover == STRAW && k % 5) continue;
        if (crawl && world_crawl_clear(x, z)) continue;
        float t = (k >> 28) / 15.f;
        if ((lush || (red && (k & 2)) || (a.wood > .42f && k % 5 == 0)) && n + 36 <= end) {
            Color leaves = red ? mix((Color){.21f, .39f, .09f}, (Color){.66f, .71f, .19f}, t)
                               : mix((Color){.048f, .25f, .16f}, (Color){.32f, .52f, .10f}, t);
            if (!red && (k & 24) == 8) leaves = (Color){.54f, .12f, .066f};
            float w = .44f + (lush ? .55f : .34f) * t;
            canopy_shade(x, z, w, 0);
            n = crown(n, x, y + .32f * w, z, w, .83f * w, leaves, 5, k % 12);
            if (n + 24 <= end)
                n = crown(n, x + .68f * w, y + .18f * w, z - .46f * w, w * .81f, .64f * w,
                          shade(leaves, .75f), 4, 2);
            continue;
        }
        bool flowers = a.cover == BLOOMS && (k & 2);
        float h = .29f + .31f * t;
        Color gold = mix((Color){.88f, .53f, .13f}, (Color){1, .92f, .44f}, t);
        Color tip = red || a.cover == BLOOMS || a.wood < .47f ? gold
                                                            : mix((Color){.27f, .59f, .17f}, gold, t);
        if (flowers && n + 27 <= end) {
            Color petals = k & 64 ? (Color){1, .83f, .15f} : (Color){.83f, .45f, 1};
            n = crown(n, x, y + h, z, .17f, .12f, petals, 3, 0);
        }
        float gx = (k & 1 ? b.y - a.y : c.y - b.y) / 1.5f;
        float gz = (k & 1 ? c.y - b.y : b.y - a.y) / 1.5f;
        int dir = (k >> 10) % 6;
        for (int blade = -2; blade <= 2 && n + 3 <= end; ++blade) {
            float d = blade * .236f;
            float u = leaf_x[dir] * d, v = leaf_z[dir] * d + (blade & 1 ? -.14f : .08f);
            float px = x + u, py = y + u * gx + v * gz - .095f, pz = z + v;
            float dx = (blade & 1) ? -.104f : .096f, dz = .11f;
            float dy = dx * gx + dz * gz;
            Corner l = {px - dx, py - dy, pz - dz}, rgt = {px + dx, py + dy, pz + dz};
            Corner peak = {px + .51f * h + u * .37f, py + h * (blade & 1 ? .93f : 1.22f), pz + v * .27f};
            n = leaf(n, l, rgt, peak, shade(tip, .42f), tip);
        }
    }
    return n;
}
/* Neighbouring quadrants never need skirts in the interior. At a ring
 * boundary fill the vertical space between the two piecewise-linear
 * profiles. Both are sampled at the endpoints, including negative tiles. */
static int stitch(int n, int level, int cells, int axis, int edge) {
    if (level == levels - 1) return n;
    Point *fine[CHUNK_N + 1] = {0};
    for (int i = 0; i <= cells; i++) fine[i] = axis ? &grid[i][edge] : &grid[edge][i];
    if (level != 1) {
        for (int i = 0; i < cells; i += 2)
            for (int j = 0; j < 3; ++j) n = ground_vertex(n, fine[i + j]);
        return n;
    }

    /* Here ten 3 m intervals meet three 10 m intervals. Merge the two
     * polylines, omitting the degenerate triangles at either end. */
    Point coarse = *fine[0];
    for (int i = 1; i < cells; i++) {
        if (i == 3 || i == 7) {
            n = ground_vertex(n, &coarse);
            n = ground_vertex(n, fine[i]);
            coarse = *fine[i];
            float delta = i == 3 ? 1 : -1;
            if (axis) coarse.z += delta;
            else coarse.x += delta;
            coarse.y = world_ground_sample(coarse.x, coarse.z).height;
            n = ground_vertex(n, &coarse);
        }
        n = ground_vertex(n, &coarse);
        n = ground_vertex(n, fine[i]);
        n = ground_vertex(n, fine[i + 1]);
    }
    return n;
}

static void build(Chunk *s, int cx, int cz, int level) {
    int cells = level < 2 ? CHUNK_N : 6;
    float step = (CHUNK_WORLD / cells) * (1 << level);
    float ox = cx * cells * step, oz = cz * cells * step;
    int n = 0;
    memset(s, 0, sizeof(*s));
    s->cx = cx;
    s->cz = cz;
    for (int z = 0; z <= cells; z++)
        for (int x = 0; x <= cells; x++)
            grid[z][x] = sample(ox + x * step, oz + z * step, level);
    if (!level)
        for (int z = 0; z <= cells; z++)
            for (int x = 0; x <= cells; x++)
                near_grid[s - g_slots][z][x] = grid[z][x].y;
    light_grid(cells, step);
    bool water = false;
    for (int z = 0; z < cells; z++)
        for (int x = 0; x < cells; x++) {
            Point *a = &grid[z][x], *c = &grid[z + 1][x + 1];
            n = ground_vertex(n, a);
            n = ground_vertex(n, a + 1);
            n = ground_vertex(n, c);
            n = ground_vertex(n, a);
            n = ground_vertex(n, c);
            n = ground_vertex(n, c - 1);
            water |= a->y < 0 || a[1].y < 0 || c->y < 0 || c[-1].y < 0;
        }
    if (water) {
        for (int z = 0; z < cells; z++)
            for (int x = 0; x < cells; x++) {
                Point *a = &grid[z][x], *c = &grid[z + 1][x + 1];
                n = shoreline(n, a, a + 1, c);
                n = shoreline(n, a, c, c - 1);
            }
    }
    s->slabs = n;
    n = blockfield(s, n, level);
    s->slab_end = n;
    n = props(s, n, ox, oz, level);
    if (level == 0) {
        float ford = world_ford_z(oz);
        for (int i = 0; i < 4; i++) {
            float x = i < 2 ? world_trail(ford).x + 5 : world_river_x(ford) - 23;
            float z = ford + (i % 2 ? 6 : -6);
            if (x >= ox && x < ox + CHUNK_WORLD && z >= oz && z < oz + CHUNK_WORLD) {
                float y = world_height(x, z);
                n = mesh_box(scratch, n, SCRATCH_MAX, x, y + .76f, z, .09f, .87f, .09f, .31f, .22f, .15f,
                             1);
                n = mesh_box(scratch, n, SCRATCH_MAX, x, y + 1.6f, z, .12f, .22f, .12f, .97f, .61f, .15f,
                             1);
            }
        }
    }
    if (!level) n = verge(n, cx, cz);
    /* Rotate the X join ahead of the mesh on upload. Opening either
     * boundary then costs a range adjustment, never another draw. */
    int end = n;
    n = stitch(n, level, cells, 0, (cz & 1) * cells);
    int split = n;
    n = stitch(n, level, cells, 1, (cx & 1) * cells);
    s->begin = n - split;
    s->end_ground = s->begin + end;
    for (int i = 0; i < s->tree_count; i++) {
        s->first[i] += s->begin;
        s->end[i] += s->begin;
    }
    if (n == SCRATCH_MAX) clipped++;
    s->base = s->top = scratch[0].y;
    for (int i = 0; i < n; i++) {
        if (scratch[i].y < s->base) s->base = scratch[i].y;
        if (scratch[i].y > s->top) s->top = scratch[i].y;
        scratch[i].x -= origin_x;
        scratch[i].z -= origin_z;
    }
    s->vbo = linearAlloc(n * sizeof(Vtx));
    if (s->vbo) {
        memcpy(s->vbo, scratch + split, s->begin * sizeof(Vtx));
        memcpy(s->vbo + s->begin, scratch, split * sizeof(Vtx));
        s->n = n;
    }
}

static int wrap(int i) {
    int r = i % SLOT_N;
    return r < 0 ? r + SLOT_N : r;
}
static Chunk *slot(int l, int x, int z) {
    return &g_slots[l * PER_LEVEL + wrap(z) * SLOT_N + wrap(x)];
}
static bool ready(int l, int x, int z) {
    Chunk *s = slot(l, x, z);
    return s->vbo && s->cx == x && s->cz == z;
}
bool world_mesh_ready(float x, float z) {
    return ready(0, (int)floorf(x / CHUNK_WORLD), (int)floorf(z / CHUNK_WORLD));
}

/* Match the two actual rendered triangles, including negative coordinates.
 * All four corners belong to one cached tile even on a streaming seam. */
float world_mesh_height(float x, float z) {
    const float step = CHUNK_WORLD / CHUNK_N;
    int i = (int)floorf(x / step), j = (int)floorf(z / step);
    float u = (x - i * step) / step, v = (z - j * step) / step;
    int cx = i / CHUNK_N - (i % CHUNK_N < 0);
    int cz = j / CHUNK_N - (j % CHUNK_N < 0);
    float a, b, c;
    if (ready(0, cx, cz)) {
        const float (*g)[CHUNK_N + 1] = near_grid[slot(0, cx, cz) - g_slots];
        i -= cx * CHUNK_N;
        j -= cz * CHUNK_N;
        a = g[j][i];
        b = u > v ? g[j][i + 1] : g[j + 1][i];
        c = g[j + 1][i + 1];
    } else {
        a = world_grid_height(i, j);
        b = world_grid_height(i + (u > v), j + (u <= v));
        c = world_grid_height(i + 1, j + 1);
    }
    return u > v ? a * (1 - u) + c * v + b * (u - v) : a * (1 - v) + c * u + b * (v - u);
}

float world_grid_height(int i, int j) {
    int cx = i / CHUNK_N - (i % CHUNK_N < 0);
    int cz = j / CHUNK_N - (j % CHUNK_N < 0);
    /* Terrain starts at vertex zero, but cells by the river can include
     * water, so use the compact height array rather than a VBO stride. */
    if (ready(0, cx, cz))
        return near_grid[slot(0, cx, cz) - g_slots][j - cz * CHUNK_N][i - cx * CHUNK_N];
    float step = CHUNK_WORLD / CHUNK_N;
    return world_ground_sample(i * step, j * step).height;
}
#include "footing.h"

static void release(Chunk *s) {
    if (s->vbo) linearFree(s->vbo);
    memset(s, 0, sizeof(*s));
}
void world_free(void) {
    footing.valid = false;
    formations_free();
    rendered = false;
    for (int i = 0; i < TILE_COUNT; i++)
        release(&g_slots[i]);
    if (life) linearFree(life);
    life = NULL;
}
void world_init(uint32_t seed, bool is_new) {
    footing.valid = false;
    herd_count = 0;
    g_seed = seed;
    terrain_seed(seed);
    formations_init(seed);
    g_new = is_new;
    levels = is_new ? 7 : 6;
    origin_x = origin_z = 0;
    clipped = 0;
    pending = levels * PER_LEVEL;
    g_cabin_count = 0;
    g_home_z = 24;
    g_home_x = world_trail(g_home_z).x - 11;
    world_remember_cabin(g_home_x, g_home_z);
    life = linearAlloc(LIFE_MAX * ANIMAL_CAP * sizeof(Vtx));
}
void world_home(float *x, float *z) {
    *x = g_home_x;
    *z = g_home_z;
}
void world_spawn(float *x, float *z) {
    *x = 0;
    *z = 0;
}
float world_origin_x(void) {
    return origin_x;
}
float world_origin_z(void) {
    return origin_z;
}
uint32_t world_seed(void) {
    return g_seed;
}
int world_ready_count(void) {
    int count = 0;
    for (int i = 0; i < TILE_COUNT; i++)
        if (g_slots[i].vbo) count++;
    return count;
}
int world_pending(void) {
    return pending;
}
int world_tris(void) {
    return triangles;
}
int world_clipped(void) {
    return clipped;
}

static void rebase(float x, float z) {
    if (fabsf(x - origin_x) < 1024 && fabsf(z - origin_z) < 1024) return;
    float nx = roundf(x / 1024) * 1024, nz = roundf(z / 1024) * 1024;
    for (int i = 0; i < TILE_COUNT; i++) {
        Chunk *s = &g_slots[i];
        for (int k = 0; k < s->n; k++) {
            s->vbo[k].x += origin_x - nx;
            s->vbo[k].z += origin_z - nz;
        }
    }
    origin_x = nx;
    origin_z = nz;
}
/* Each six-by-six ring contains nine groups of four tiles. Decide once
 * per streaming update which of those groups can be drawn. A group
 * needs a complete parent to each side so neighbouring levels can
 * never differ by more than one while another ring is loading. */
_Static_assert(SLOT_N == 6, "Each streaming ring contains three by three quartets");
static unsigned groups[LAYERS];
static bool quartet(int l, int x, int z) {
    unsigned i = (unsigned)(x - left[l]) >> 1;
    unsigned j = (unsigned)(z - bottom[l]) >> 1;
    return i < 3 && j < 3 && ((groups[l] >> (3 * j + i)) & 1);
}
static void update_groups(void) {
    for (int l = levels - 1; l >= 0; --l) {
        groups[l] = 0x1ff;
        if (!pending) continue;
        for (int j = 0; j < 3; ++j)
            for (int i = 0; i < 3; ++i) {
                int x = left[l] + 2 * i, z = bottom[l] + 2 * j;
                bool ok = ready(l, x, z) && ready(l, x + 1, z) && ready(l, x, z + 1) &&
                          ready(l, x + 1, z + 1);
                /* Keep full wheel contact detail near the truck even if a
                 * fast crossing outruns a coarse tile at the outer edge. */
                float span = CHUNK_WORLD * (1 << l);
                if (ok && l < levels - 2 && (fabsf((x + 1) * span - g_px) > 3 * span - 20 ||
                                             fabsf((z + 1) * span - g_pz) > 3 * span - 20)) {
                    int a = x / 2, b = z / 2;
                    ok = quartet(l + 1, (a & ~1) + ((a & 1) ? 2 : -2), b & ~1) &&
                         quartet(l + 1, a & ~1, (b & ~1) + ((b & 1) ? 2 : -2));
                }
                if (!ok) groups[l] &= ~(1u << (3 * j + i));
            }
    }
}
/* Each ring covers whole 2x2 groups of children. When a border moves,
 * keep drawing the parent until all four replacement tiles are available. */
static void stream(float x, float z, int budget) {
    rendered = false;
    g_px = x;
    g_pz = z;
    rebase(x, z);
    formations_update(x, z);
    if (!pending && budget < TILE_COUNT && left[0] == 2 * (int)floorf(x / (2 * CHUNK_WORLD)) - 2 &&
        bottom[0] == 2 * (int)floorf(z / (2 * CHUNK_WORLD)) - 2)
        return;
    footing.valid = false;
    pending = 0;
    for (int l = 0; l < levels; l++) {
        float span = CHUNK_WORLD * (1 << l);
        left[l] = 2 * (int)floorf(x / (span * 2)) - 2;
        bottom[l] = 2 * (int)floorf(z / (span * 2)) - 2;
        for (int j = 0; j < SLOT_N; j++)
            for (int i = 0; i < SLOT_N; i++) {
                int tx = left[l] + i, tz = bottom[l] + j;
                Chunk *s = slot(l, tx, tz);
                if (ready(l, tx, tz)) continue;
                if (s->vbo) release(s);
                if (budget > 0) {
                    build(s, tx, tz, l);
                    budget--;
                }
                if (!s->vbo) pending++;
            }
    }
    update_groups();
}
void world_update(float x, float z) {
    stream(x, z, g_new ? 3 : 2);
}
void world_warm(float x, float z) {
    stream(x, z, TILE_COUNT);
}
/* The body bounces and loses angular momentum on contact. A second
 * damped joint lags each impulse, then gathers the feet under the body.
 * Substep the springs for the same landing at 15 and 60 Hz. */
static void tumble_step(Animal *a, float dt) {
    Tumble *b = &a->fall;
    float old = world_height(a->x, a->z);
    float nx = a->x + a->vx * dt, nz = a->z + a->vz * dt;
    float ground = world_height(nx, nz);
    if (ground >= 0 && ground - old < .55f + b->lift && !world_obstacle(nx, nz)) {
        a->x = nx;
        a->z = nz;
        b->lift = fmaxf(0, b->lift + fminf(.6f, old - ground));
    } else {
        a->vx *= -.18f;
        a->vz *= -.18f;
    }
    int steps = (int)ceilf(dt * 90);
    float h = dt / steps;
    for (int i = 0; i < steps; i++) {
        b->remaining = fmaxf(0, b->remaining - h);
        b->vertical -= 9.81f * h;
        b->lift += h * b->vertical;
        if (b->lift <= 0) {
            b->lift = 0;
            if (b->vertical < -.7f) {
                b->swing += copysignf(-b->vertical, b->spin);
                b->spin *= .67f;
                b->vertical *= -.24f;
            } else
                b->vertical = 0;
        }
        float slow = 1 - h * (b->lift > 0 ? .86f : 4.5f);
        a->vx *= slow;
        a->vz *= slow;
        b->spin *= slow;
        b->angle += h * b->spin;
        b->swing -= h * (43 * b->joint + 5 * b->swing + 1.6f * b->spin);
        b->joint += h * b->swing;
        if (b->remaining < .55f) {
            b->angle = remainderf(b->angle, 6.2831853f);
            b->angle *= b->remaining / (b->remaining + h);
        }
    }
    if (!b->remaining) {
        a->immunity = 1.5f;
        a->alert = 0;
        a->linger = 3;
    }
}
void world_wildlife_step(float dt, float speed) {
    rendered = false;
    if (!(dt > 0) || !isfinite(dt) || !isfinite(speed)) return;
    dt = fminf(dt, .1f);
    float blend = 1 - expf(-dt * 6);
    for (int i = 0; i < herd_count; i++) {
        Animal *a = &herd[i];
        if (a->fall.remaining > 0) {
            tumble_step(a, dt);
            continue;
        }
        a->immunity = fmaxf(0, a->immunity - dt);
        int grade = wariness(a->kind);
        float dx = a->x - g_px, dz = a->z - g_pz;
        float d2 = dx * dx + dz * dz;
        if (d2 > 28.f * 28.f && a->linger == 0 && a->x == a->home_x && a->z == a->home_z) continue;
        float range = startle_range(a->kind, speed);
        bool alarm = d2 < range * range;
        if (alarm) {
            if (a->linger <= 0) a->alert = .50f - .08f * grade;
            a->linger = 2.f + .51f * grade;
        } else
            a->linger = fmaxf(0, a->linger - dt);
        a->alert = fmaxf(0, a->alert - dt);
        float vx = 0, vz = 0;
        if (a->linger > 0 && a->alert <= 0) {
            /* Use its seed heading if the truck passes directly underneath. */
            if (d2 < .01f) {
                dx = sinf(a->phase);
                dz = cosf(a->phase);
                d2 = 1;
            }
            float rate = (3.3f + grade * 1.7f) / sqrtf(d2);
            if (species[a->kind].form == FORM_TURTLE)
                rate *= .18f;
            else if (species[a->kind].center > 0 && species[a->kind].center < .2f)
                rate *= .55f;
            vx = dx * rate;
            vz = dz * rate;
        } else if (!alarm && d2 > 34.f * 34.f && (a->x != a->home_x || a->z != a->home_z)) {
            float hx = a->home_x - a->x, hz = a->home_z - a->z;
            float r = 1.1f / fmaxf(1.f, hypotf(hx, hz));
            vx = hx * r;
            vz = hz * r;
        }
        a->vx += (vx - a->vx) * blend;
        a->vz += (vz - a->vz) * blend;
        float motion = a->vx * a->vx + a->vz * a->vz;
        if (motion < .001f) {
            if (fabsf(a->home_x - a->x) + fabsf(a->home_z - a->z) < .05f) {
                a->x = a->home_x;
                a->z = a->home_z;
            }
            continue;
        }
        float x = a->x + a->vx * dt, z = a->z + a->vz * dt;
        if (!world_animal_flying(a->kind) && world_height(x, z) < 0) {
            a->vx = 0;
            a->vz = 0;
            continue;
        }
        a->x = x;
        a->z = z;
        a->stride += dt * sqrtf(motion) * 1.25f;
    }
}

static bool hops(int k) {
    enum Body f = species[k].form;
    return f == FORM_RABBIT || f == FORM_JACK || f == FORM_SNOWHARE || f == FORM_JUMPER ||
           f == FORM_FROG;
}
static float roaming_radius(int k) {
    if (world_animal_flying(k)) return 2.8f;
    if (hops(k)) return species[k].form == FORM_FROG ? .55f : 1.f;
    if (species[k].form == FORM_TURTLE) return .31f;
    if (species[k].center < .33f || species[k].form == FORM_MARMOT) return .45f;
    return 2.1f;
}

/* An animal follows a small arc around its home tile. Pose and camera
 * targeting share one path so a photograph records the visible subject. */
static float animal_world(const Animal *a, float time, float *x, float *y, float *z) {
    int k = a->kind;
    bool bird = world_animal_flying(k);
    if (a->fall.remaining > 0) {
        *x = a->x;
        *z = a->z;
        *y = world_height(*x, *z) + a->fall.lift;
        return a->fall.face;
    }
    float r = roaming_radius(k);
    if (a->immunity > 0) r *= 1.f - a->immunity / 1.5f;
    float heading = a->phase + time * (bird ? .89f : .32f);
    *x = a->x + r * sinf(heading);
    *z = a->z + r * cosf(heading);
    *y = world_height(*x, *z);
    if (bird) {
        float altitude = k == GREAT_BLUE_HERON            ? 5.3f
                         : k == NIGHT_OWL                 ? 6.5f
                         : species[k].form == FORM_RAPTOR ? 8.f
                                                          : 4.4f;
        *y += (1.f - a->immunity / 1.5f) * (altitude + .43f * sinf(1.7f * time + a->phase));
    } else {
        /* A bank-side animal can turn beside the water without sinking into it. */
        if (*y < 0) {
            *x = a->x;
            *z = a->z;
            *y = world_height(*x, *z);
        }
        if (hops(k)) *y += .149f * fabsf(sinf(time * species[k].pace + a->phase));
    }
    if (a->vx * a->vx + a->vz * a->vz > .04f) {
        float arc = r * (bird ? .89f : .32f);
        return atan2f(a->vx + arc * cosf(heading), a->vz - arc * sinf(heading));
    }
    return heading + 1.5707963f;
}

/* Sweep a rounded animal volume against the truck in its own frame.
 * Velocity bounds the sweep, so resets or Meet never hit a whole valley. */
void world_animal_contact(float dt, float time, float x, float y, float z, float yaw, float speed,
                          float slide) {
    if (!(dt > 0) || !isfinite(x + y + z + time + yaw + speed + slide) ||
        speed * speed + slide * slide < .09f)
        return;
    dt = fminf(dt, .1f);
    float s = sinf(yaw), c = cosf(yaw);
    for (int i = 0; i < herd_count; i++) {
        Animal *a = &herd[i];
        if (a->fall.remaining || a->immunity || fabsf(a->x - x) > 10 || fabsf(a->z - z) > 10) continue;
        float ax, ay, az;
        float face = animal_world(a, time, &ax, &ay, &az);
        float center = species[a->kind].center;
        float radius = .16f + .30f * center;
        if (ay + center + radius < y + .14f || ay + center - radius > y + 2.05f) continue;
        float u = (ax - x) * c - (az - z) * s, v = (ax - x) * s + (az - z) * c;
        float du = slide - a->vx * c + a->vz * s, dv = speed - a->vx * s - a->vz * c;
        float sq = du * du + dv * dv;
        if (sq < .04f || (u + du * dt) * du + (v + dv * dt) * dv <= 0) continue;
        float back = fminf(dt, fmaxf(0, -(u * du + v * dv) / sq));
        u += back * du;
        v += back * dv;
        float side = fmaxf(0, fabsf(u) - .95f), nose = fmaxf(0, fabsf(v) - 2.03f);
        if (side * side + nose * nose > radius * radius) continue;
        float force = fminf(1, sqrtf(sq) / (18 + center * 3));
        float sign = u > 0 ? 1 : -1;
        float out = sign * (1.7f + force * 3), along = copysignf(force * 6, dv);
        a->x = ax;
        a->z = az;
        a->vx = c * out + s * along;
        a->vz = c * along - s * out;
        a->fall = (Tumble){.face = face,
                           .remaining = .94f + force * .81f,
                           .spin = -sign * (2.3f + force * 12),
                           .swing = sign * (2 + force * 9),
                           .lift = fmaxf(0, ay - world_height(ax, az)),
                           .vertical = .44f + force * 3.55f};
    }
}

typedef struct {
    const Animal *a;
    float x, y, z, face, score;
    const Vtx *mesh;
    int vertices;
} Sighting;

static struct {
    Sighting animal[LIFE_MAX];
    int count;
    float time, x, z, fx, fz;
} seen;

/* Limit submissions without losing the animal in the viewfinder to a
 * more distant one behind the camera. Always keep a visible Bigfoot. */
static int visible_animals(Sighting *out, float time, float cx, float cz, float fx, float fz) {
    int count = 0;
    for (int i = 0; i < herd_count; i++) {
        const Animal *a = &herd[i];
        float dx = a->x - cx, dz = a->z - cz;
        if (dx * dx + dz * dz > 65.f * 65.f) continue;
        Sighting q = {.a = a};
        q.face = animal_world(a, time, &q.x, &q.y, &q.z);
        dx = q.x - cx;
        dz = q.z - cz;
        float ahead = dx * fx + dz * fz;
        /* At 80 degrees the upper corners of the image see birds above
         * and slightly behind the lens. Keep those for 3D clipping. */
        bool overhead = world_animal_flying(a->kind) && dx * dx + dz * dz <= 9.f * 9.f;
        if (!overhead && (ahead < -3 || fabsf(dx * fz - dz * fx) > ahead * 1.1f + 4)) continue;
        float u = q.x - g_px, w = q.z - g_pz;
        if (u * u + w * w > PHOTO_FAR * PHOTO_FAR) continue;
        q.score = a->kind == BIGFOOT ? -1.f : dx * dx + dz * dz;
        int k = count;
        while (k > 0 && out[k - 1].score > q.score) {
            if (k < LIFE_MAX) out[k] = out[k - 1];
            k--;
        }
        if (k < LIFE_MAX) {
            out[k] = q;
            if (count < LIFE_MAX) count++;
        }
    }
    return count;
}

static int pose_sighting(Vtx *v, const Sighting *q, float time) {
    const Animal *a = q->a;
    const Tumble *b = &a->fall;
    return articulated_mesh(v, a->kind, a->phase + a->stride, time, q->x - origin_x, q->y,
                            q->z - origin_z, q->face, q->score < 21.f * 21.f, false, false,
                            b->remaining ? b->joint : 0, b->remaining ? b->angle : 0);
}
static void draw_life(float time, Submit submit, float cx, float cz, float fx, float fz) {
    if (!life) return;
    /* The viewfinder reuses the exact poses in this frame's draw call. */
    seen.count = visible_animals(seen.animal, time, cx, cz, fx, fz);
    seen.time = time;
    seen.x = cx;
    seen.z = cz;
    seen.fx = fx;
    seen.fz = fz;
    int n = 0;
    for (int i = 0; i < seen.count; i++) {
        Sighting *q = &seen.animal[i];
        q->mesh = life + n;
        q->vertices = pose_sighting(life + n, q, time);
        n += q->vertices;
    }
    rendered = true;
    if (n) {
        submit(life, n);
        triangles += n / 3;
    }
}
typedef struct {
    float x, z, fx, fz, far;
    Submit submit;
    float y, horizontal, vertical;
} View;

/* The projection is 52 degrees vertically, 400:240 horizontally.
 * Project the entire tile, including its props and seams, onto the
 * camera axes. Use the nearest and farthest depths of that box. A
 * parent can be much flatter than its children, so test leaves only. */
static bool in_view(const View *v, const Chunk *s, float size, float ahead, float side) {
    float h = v->horizontal, k = v->vertical;
    float reach = (.5f * size + 7.5f) * (fabsf(v->fx) + fabsf(v->fz));
    float y = .5f * (s->top + s->base) - v->y;
    float dy = .5f * (s->top - s->base);
    float depth = h * ahead + k * y, extent = h * reach + fabsf(k) * dy;
    float far = depth + extent;
    if (far < 0 || depth - extent > v->far || side > .82f * far + reach) return false;
    float up = h * y - k * ahead;
    return fabsf(up) <= .49f * far + h * dy + fabsf(k) * reach;
}
static void draw_tile(const View *v, int l, int x, int z) {
    float size = CHUNK_WORLD * (1 << l);
    float dx = (x + .5f) * size - v->x, dz = (z + .5f) * size - v->z;
    float f = dx * v->fx + dz * v->fz, side = fabsf(dx * v->fz - dz * v->fx);
    float margin = 1.04f * size + 6;
    if (!v->horizontal && !v->vertical &&
        (f < -margin || f > v->far + margin || side > f * 1.05f + margin)) return;
    if (l > 0 && quartet(l - 1, 2 * x, 2 * z)) {
        for (int j = 0; j < 2; j++)
            for (int i = 0; i < 2; i++)
                draw_tile(v, l - 1, 2 * x + i, 2 * z + j);
    } else {
        Chunk *s = slot(l, x, z);
        if (s->vbo && s->cx == x && s->cz == z) {
            if ((v->horizontal || v->vertical) && !in_view(v, s, size, f, side)) return;
            /* A close orbit may put a tree crown between the truck and
             * lens. Omit just that tree, retaining collision and scenery.
             * A first-person photo has no camera boom and sees every tree. */
            float bx = g_px - v->x, bz = g_pz - v->z;
            float d2 = bx * bx + bz * bz;
            int ax = x & ~1, az = z & ~1;
            int first = quartet(l, ax + ((x & 1) ? 2 : -2), az) ? s->begin : 0;
            int end = quartet(l, ax, az + ((z & 1) ? 2 : -2)) ? s->end_ground : s->n;
            if (!l && d2 > 2 && d2 < 24 * 24 && fabsf(dx) < 38 && fabsf(dz) < 38) {
                for (int i = 0; i < s->tree_count; ++i) {
                    float tx = s->tree_x[i] - v->x, tz = s->tree_z[i] - v->z;
                    float dot = tx * bx + tz * bz;
                    float cross = tx * bz - tz * bx;
                    if (dot > d2 || dot < -2 * sqrtf(d2) || cross * cross > 4.84f * d2) continue;
                    int count = s->first[i] - first;
                    if (count) v->submit(s->vbo + first, count);
                    triangles += count / 3;
                    first = s->end[i];
                }
            }
            if (end > first) v->submit(s->vbo + first, end - first);
            triangles += (end - first) / 3;
        }
    }
}
static void draw_scene(View view, float time) {
    Submit submit = view.submit;
    world_photo_peer(NULL, 0);
    world_photo_sites(NULL, 0);
    world_photo_wreck(NULL, 0);
    triangles = 0;
    int l = levels - 1;
    for (int i = 0; i < SLOT_N; i++)
        for (int j = 0; j < SLOT_N; j++)
            draw_tile(&view, l, left[l] + i, bottom[l] + j);
    const Vtx *outcrops;
    int count = formations_mesh(&outcrops);
    if (count) {
        submit(outcrops, count);
        triangles += count / 3;
    }
    draw_life(time, submit, view.x, view.z, view.fx, view.fz);
}
void world_draw_eye(float cx, float cy, float cz, float dx, float dy, float dz,
                    float far_plane, float time, Submit submit) {
    float span = hypotf(dx, dz), d = fmaxf(.0001f, hypotf(span, dy));
    draw_scene((View){cx, cz, span ? dx / span : 0, span ? dz / span : 1, far_plane, submit,
                      cy, span / d, dy / d}, time);
}
/* Survey and mesh tools without a vertical field of view. */
void world_draw(float cx, float cz, float fx, float fz, float far_plane, float time, Submit submit) {
    draw_scene((View){cx, cz, fx, fz, far_plane, submit, 0, 0, 0}, time);
}
int world_obstacle(float x, float z) {
    if (station_solid(x, z) || formations_solid(x, z)) return 1;
    for (int i = 0; i < PER_LEVEL; i++) {
        Chunk *s = &g_slots[i];
        if (!s->vbo) continue;
        if (s->has_cabin && fabsf(x - s->cabin_x) < 3.1f && fabsf(z - s->cabin_z) < 2.45f) return 1;
        for (int t = 0; t < s->tree_count; t++) {
            float dx = s->tree_x[t] - x, dz = s->tree_z[t] - z;
            if (dx * dx + dz * dz < .88f) return 1;
        }
    }
    return 0;
}

/* Smallest axis-aligned square centred on the rock that touches a tread
 * segment. Project onto X, Z and the normal to the segment. This covers
 * the full .165 m half-width, even if the apex is between sample points. */
static inline float tread_distance(float x, float z, float fx, float fz, float inv_span) {
    float a = fabsf(x) - .165f * fabsf(fz);
    float b = fabsf(z) - .165f * fabsf(fx);
    float c = fabsf(x * fx + z * fz) * inv_span;
    return fmaxf(c, fmaxf(a, b));
}

static float tyre_contact(const Rock *r, float dx, float dz, float ground, float fx, float fz,
                          float radius) {
    const float *rise = radius > .42f ? large : stock;
    int end = radius > .42f ? 6 : 5;
    if (r->inv_width > 0) {
        /* Sample both edges and the middle of the tread. Alpine heights
         * already follow the ground beneath the wheel. */
        float best = 0;
        if (fx == 0 && fz == 0) return 0;
        for (int i = -end; i <= end; i++) {
            float u = i < 0 ? -offset[-i] : offset[i];
            for (int j = -1; j <= 1; j++) {
                float v = j * .165f;
                float y = outcrop_height(r, dx + u * fx + v * fz, dz + u * fz - v * fx);
                y -= rise[abs(i)];
                if (y > best) best = y;
            }
        }
        return best;
    }
    float span = fabsf(fx) + fabsf(fz);
    float top = r->h * (1.f - ROCK_SINK);
    float peak = r->base_y - ground + top;
    if (peak <= 0 || span == 0) return 0;
    float inv_span = 1.f / span, slope = r->h / r->w;
    float support = 0;
    for (int i = -end; i <= end; ++i) {
        float u = i < 0 ? -offset[-i] : offset[i];
        float x = dx + u * fx, z = dz + u * fz;
        float d = tread_distance(x, z, fx, fz, inv_span);
        if (d >= r->w) continue;
        float y = peak - d * slope;
        /* The small dark facet is inside the main pyramid. Only the raised
         * shoulder protrudes. Blend its open bottom into the main face. */
        if (r->w > 1.05f) {
            float s = tread_distance(x - r->w * shoulder.x, z - r->w * shoulder.z, fx, fz, inv_span);
            float inset = r->w * shoulder.w - s;
            if (inset > 0) {
                float lip =
                    r->base_y - ground + r->h * shoulder.y + inset * slope * (shoulder.h / shoulder.w);
                y = fmaxf(y, fminf(lip, y + 2.f * inset));
            }
        }
        /* A mesh anchored on a steep drop can overhang the terrain.
         * Taper its exposed rim to zero and bound lift by the rock itself. */
        y = fminf(y, fminf(top, 2.f * (r->w - d)));
        support = fmaxf(support, y - rise[abs(i)]);
    }
    return support;
}

float world_tyre_contact(float x, float z, float ground, float fx, float fz, float radius,
                         const TyrePlane *plane) {
    /* A tyre can touch a rock centred across a tile seam. Look up only the
     * one to four overlapping slots and reject stale entries while streaming. */
    int x0 = (int)floorf((x - ROCK_REACH) / CHUNK_WORLD);
    int x1 = (int)floorf((x + ROCK_REACH) / CHUNK_WORLD);
    int z0 = (int)floorf((z - ROCK_REACH) / CHUNK_WORLD);
    int z1 = (int)floorf((z + ROCK_REACH) / CHUNK_WORLD);
    float lift = formations_lift(x, z, ground, fx, fz, radius, plane);
    lift = fmaxf(lift, bed_lift(x, z, ground, fx, fz, radius, plane));
    for (int cz = z0; cz <= z1; ++cz)
        for (int cx = x0; cx <= x1; ++cx) {
            if (!ready(0, cx, cz)) continue;
            const Chunk *s = slot(0, cx, cz);
            if (s->blocks) lift = fmaxf(lift, garden_contact(s, x, z, radius, ground, fx, fz, plane));
            for (int i = 0; i < s->rock_count; ++i) {
                const Rock *r = &s->rocks[i];
                float dx = x - r->x, dz = z - r->z;
                if (radius > 0) {
                    /* A .47 m rolling radius and .165 m half-width fit in .50 m. */
                    if (fabsf(dx) < r->w + .50f && fabsf(dz) < r->w + .50f)
                        lift = fmaxf(lift, tyre_contact(r, dx, dz, ground, fx, fz, radius));
                } else {
                    if (r->inv_width > 0) {
                        if (fabsf(dx) < r->w && fabsf(dz) < r->w)
                            lift = fmaxf(lift, outcrop_height(r, dx, dz));
                        continue;
                    }
                    /* The belly slides over a rounded profile with no sharp rim. */
                    float k = 1.f - (dx * dx + dz * dz) * r->inv_radius_sq;
                    float peak = r->h * (1.f - ROCK_SINK) - ROCK_BURIAL;
                    if (k > 0) lift = fmaxf(lift, peak * k * k * k);
                }
            }
        }
    return lift;
}

float world_rock_lift(float x, float z) {
    return world_tyre_contact(x, z, 0, 0, 0, 0, NULL);
}

float world_tyre_lift_sized(float x, float z, float ground, float fx, float fz, float radius) {
    return world_tyre_contact(x, z, ground, fx, fz, radius, NULL);
}

float world_tyre_lift(float x, float z, float ground, float fx, float fz) {
    return world_tyre_lift_sized(x, z, ground, fx, fz, .42f);
}

static int species_id(int kind) {
    return kind >= 0 && kind < ANIMAL_KINDS ? kind : VALLEY_DEER;
}
const char *world_animal_name(int kind) {
    return species[species_id(kind)].name;
}
const char *world_animal_note(int kind) {
    return species[species_id(kind)].title;
}
const char *world_animal_fact(int kind) {
    return species[species_id(kind)].note;
}
const char *world_animal_rarity(int kind) {
    static const char *const names[] = {"Common", "Uncommon", "Rare", "Legendary"};
    return names[wariness(species_id(kind))];
}
int world_animal_count(void) {
    return ANIMAL_KINDS;
}
int world_field_list(int climate, uint8_t ids[ANIMAL_KINDS]) {
    unsigned mask = habitat_mask(climate);
    int count = 0;
    /* First matching habitat determines the shelf. A visitor's discoveries
     * retain their global numbers, even if the host changes climate. */
    for (unsigned h = 1; h <= LAKE; h <<= 1) {
        if (!(mask & h)) continue;
        for (int k = 0; k < ANIMAL_KINDS; ++k) {
            unsigned homes = species[k].habitats & mask;
            if (k != BIGFOOT && (homes & -homes) == h) ids[count++] = k;
        }
    }
    ids[count++] = BIGFOOT;
    return count;
}
const char *world_habitat_hint(int kind, int climate, int index) {
    if ((unsigned)kind >= ANIMAL_KINDS || kind == BIGFOOT || index < 0) return "";
    unsigned h = species[kind].habitats & habitat_mask(climate);
    while (h && index--)
        h &= h - 1;
    return habitat_name(h & -h);
}
bool world_animal_flying(int kind) {
    return species[species_id(kind)].center == 0;
}
bool world_animal_rare(int kind) {
    return wariness(species_id(kind)) >= WILD_RARE;
}
bool world_animal_secret(int kind) {
    return wariness(species_id(kind)) == WILD_LEGENDARY;
}
/* A snake needs a lower sight line than a bull moose. Derive the
 * centred height from the same anatomical target used for photography. */
float world_field_focus(int kind) {
    const Species *a = &species[species_id(kind)];
    if (!a->center) return 1.35f;
    return fminf(1.35f, fmaxf(.75f, .29f + .94f * a->center * a->zoom / a->size));
}
int world_field_model(Vtx *v, int cap, int kind, float time, float x, float y, float z, float facing,
                      int climate, bool hidden) {
    if (hidden && world_animal_secret(kind)) return 0;
    const int sides = 16;
    if (cap < ANIMAL_CAP + sides * 21) return 0;
    kind = species_id(kind);
    x -= origin_x;
    z -= origin_z;
    float lift = world_animal_flying(kind) ? 1.45f : 0.f;
    int n = animal_mesh(v, kind, .4f, time, x, y + lift, z, facing, true, true, hidden);
    /* The pedestal follows the book being viewed, even in a guest save. */
    Color top = {.32f, .425f, .275f}, edge = {.37f, .455f, .26f}, lower = {.315f, .231f, .154f};
    if (climate == BIOME_REDROCK) {
        top = (Color){.83f, .58f, .33f};
        edge = (Color){.83f, .41f, .21f};
        lower = (Color){.51f, .226f, .153f};
    } else if (climate == BIOME_FROST) {
        top = (Color){.72f, .82f, .89f};
        edge = (Color){.44f, .642f, .78f};
        lower = (Color){.29f, .384f, .51f};
    }
    Color contact = shade(top, .54f);
    for (int i = 0; i < sides; i++) {
        float a = i * .39269908f, b = a + .39269908f;
        float ax = cosf(a), az = sinf(a), bx = cosf(b), bz = sinf(b);
        float light = .82f + .13f * ax + .03f * (i % 2);
        n = mesh_tri(v, n, cap, x, y + .012f, z, x + ax * .83f, y + .012f, z + az * .83f, x + bx * .83f,
                     y + .012f, z + bz * .83f, contact.r, contact.g, contact.b, 1);
        n = mesh_quad(v, n, cap, x + ax * .83f, y + .012f, z + az * .83f, x + bx * .83f, y + .012f,
                      z + bz * .83f, x + bx * 1.79f, y, z + bz * 1.79f, x + ax * 1.79f, y,
                      z + az * 1.79f, top.r, top.g, top.b, 1);
        n = mesh_quad(v, n, cap, x + ax * 1.79f, y, z + az * 1.79f, x + bx * 1.79f, y, z + bz * 1.79f,
                      x + bx * 1.83f, y - .091f, z + bz * 1.83f, x + ax * 1.83f, y - .091f,
                      z + az * 1.83f, edge.r * light, edge.g * light, edge.b * light, 1);
        n = mesh_quad(v, n, cap, x + ax * 1.83f, y - .091f, z + az * 1.83f, x + bx * 1.83f, y - .091f,
                      z + bz * 1.83f, x + bx * 1.70f, y - .286f, z + bz * 1.70f, x + ax * 1.70f,
                      y - .286f, z + az * 1.70f, lower.r * light, lower.g * light, lower.b * light, 1);
    }
    return n;
}
int world_gallery(Vtx *v, int cap, int kind, float time, float x, float y, float z, float facing) {
    return world_field_model(v, cap, kind, time, x, y, z, facing, biome_world(), false);
}
int world_mystery(Vtx *v, int cap, int kind, float time, float x, float y, float z, float facing) {
    return world_field_model(v, cap, kind, time, x, y, z, facing, biome_world(), true);
}

/* Work in the renderer's local coordinates. Test the actual submitted
 * triangles, including the shapes of tree crowns, rocks and cabin roofs.
 * A point on the far side of a ridge must not unlock an entry. */
void world_photo_peer(const Vtx *mesh, int n) {
    photo_peer = mesh;
    peer_vertices = mesh && n > 0 ? n : 0;
}
static Joint cross3(Joint a, Joint b) {
    return joint(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}
static float dot3(Joint a, Joint b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
static bool obstructs(const Vtx *v, int n, Joint eye, Joint ray, float near) {
    float low = eye.y + fminf(0, ray.y), high = eye.y + fmaxf(0, ray.y);
    for (int i = 0; i + 2 < n; i += 3) {
        const Vtx *a = v + i, *b = a + 1, *c = a + 2;
        /* Reject triangles entirely below or above the sight line. */
        if ((a->y < low && b->y < low && c->y < low) || (a->y > high && b->y > high && c->y > high))
            continue;
        Joint u = joint(b->x - a->x, b->y - a->y, b->z - a->z);
        Joint w = joint(c->x - a->x, c->y - a->y, c->z - a->z);
        Joint p = cross3(ray, w);
        float det = dot3(u, p);
        if (fabsf(det) < 1e-7f) continue;
        Joint d = joint(eye.x - a->x, eye.y - a->y, eye.z - a->z);
        float x = dot3(d, p);
        if (det > 0 ? x < 0 || x > det : x > 0 || x < det) continue;
        Joint q = cross3(d, u);
        float y = dot3(ray, q);
        if (det > 0 ? y < 0 || x + y > det : y > 0 || x + y < det) continue;
        float t = dot3(w, q) / det;
        if (t > near && t < 1.f) return true;
    }
    return false;
}
typedef struct {
    Joint eye, forward, side, up;
    float tangent;
    bool drawn;
    const Chunk *blocker;
} Lens;
static bool clear_shot(Lens *lens, const Sighting *target, Joint ray, float depth) {
    Joint eye = lens->eye;
    float inv = 1.f / fmaxf(.0001f, ray.x * ray.x + ray.z * ray.z);
    float near = .27f / depth;
    /* If the centre was hidden, try that same tile first for the head
     * and extremities. Never hold a VBO pointer past this frame. */
    if (lens->blocker && obstructs(lens->blocker->vbo + lens->blocker->begin,
                                     lens->blocker->end_ground - lens->blocker->begin, eye, ray, near)) return false;
    if (lens->drawn) {
        const Vtx *formation;
        int count = formations_mesh(&formation);
        if (obstructs(formation, count, eye, ray, near) ||
            obstructs(photo_peer, peer_vertices, eye, ray, near) ||
            obstructs(photo_sites, site_vertices, eye, ray, near) ||
            obstructs(photo_wreck, wreck_vertices, eye, ray, near))
            return false;
        /* Test only animals close to the shot line. */
        for (int i = 0; i < seen.count; ++i) {
            const Sighting *other = &seen.animal[i];
            if (other == target) continue;
            float dx = other->x - origin_x - eye.x, dz = other->z - origin_z - eye.z;
            float u = sat((dx * ray.x + dz * ray.z) * inv);
            dx -= u * ray.x;
            dz -= u * ray.z;
            if (dx * dx + dz * dz < 4 && obstructs(other->mesh, other->vertices, eye, ray, near))
                return false;
        }
    }
    /* At 46 m the shot can reach the first coarse ring. Exclude parent
     * tiles replaced by children, and skip whole chunks away from the ray. */
    for (int i = 0; i < 2 * PER_LEVEL; i++) {
        const Chunk *s = &g_slots[i];
        if (!s->vbo || s == lens->blocker) continue;
        float span = i < PER_LEVEL ? CHUNK_WORLD : 2 * CHUNK_WORLD;
        float x = (s->cx + .5f) * span - origin_x - eye.x, z = (s->cz + .5f) * span - origin_z - eye.z;
        float t = sat((x * ray.x + z * ray.z) * inv);
        x -= t * ray.x;
        z -= t * ray.z;
        float radius = .71f * span + 4;
        if (x * x + z * z > radius * radius) continue;
        if (i >= PER_LEVEL) {
            int a = 2 * s->cx, b = 2 * s->cz;
            if (ready(0, a, b) && ready(0, a + 1, b) && ready(0, a, b + 1) && ready(0, a + 1, b + 1))
                continue;
        }
        if (obstructs(s->vbo + s->begin, s->end_ground - s->begin, eye, ray, near)) {
            lens->blocker = s;
            return false;
        }
    }
    return true;
}

static bool framed(const Lens *lens, Joint ray, float depth, float margin) {
    return depth >= .27f &&
           fabsf(dot3(ray, lens->side)) <= depth * lens->tangent * (400.f / 240.f) + margin &&
           fabsf(dot3(ray, lens->up)) <= depth * lens->tangent + margin;
}

/* A subject at the edge or behind a bush can have a perfectly visible
 * head or wing with its centre hidden. Only in that case, test the most
 * widely separated in-frame points on the animated mesh. */
static bool partial_shot(Lens *lens, const Sighting *q, float time) {
    const Vtx *mesh = q->mesh ? q->mesh : scratch;
    int n = q->mesh ? q->vertices : pose_sighting(scratch, q, time);
    float limit[4] = {-2, -2, -2, -2};
    Joint samples[4];
    for (int i = 0; i < n; i++) {
        Joint p = joint(mesh[i].x - lens->eye.x, mesh[i].y - lens->eye.y, mesh[i].z - lens->eye.z);
        float d = dot3(p, lens->forward);
        if (!framed(lens, p, d, 0)) continue;
        float x = dot3(p, lens->side) / d, y = dot3(p, lens->up) / d;
        float corner[4] = {y, x, -x, -y};
        for (int j = 0; j < 4; j++)
            if (corner[j] > limit[j]) {
                limit[j] = corner[j];
                samples[j] = p;
            }
    }
    for (int j = 0; j < 4; j++)
        if (limit[j] > -2 && clear_shot(lens, q, samples[j], dot3(samples[j], lens->forward)))
            return true;
    return false;
}

PhotoFrame world_photo_frame(float cx, float cy, float cz, float fx, float fy, float fz, float time,
                             float zoom) {
    PhotoFrame frame = {.primary = -1};
    float horiz = hypotf(fx, fz), len = hypotf(horiz, fy);
    if (!life || horiz < .001f || zoom < 1 || !isfinite(cx + cy + cz + len + time + zoom)) return frame;
    Joint forward = joint(fx / len, fy / len, fz / len), side = joint(fz / horiz, 0, -fx / horiz);
    bool drawn = rendered && seen.x == cx && seen.z == cz && seen.time == time &&
                 fabsf(seen.fx - fx / horiz) < .0001f && fabsf(seen.fz - fz / horiz) < .0001f;
    Lens lens = {joint(cx - origin_x, cy, cz - origin_z),
                 forward,
                 side,
                 cross3(forward, side),
                 PHOTO_HALF_TAN / zoom,
                 drawn,
                 NULL};
    Sighting local[LIFE_MAX];
    const Sighting *q = drawn ? seen.animal : local;
    int count = drawn ? seen.count : visible_animals(local, time, cx, cz, fx / horiz, fz / horiz);
    float far = fminf(PHOTO_FAR, PHOTO_RANGE * zoom);
    float best = -1;
    for (int i = 0; i < count; i++) {
        if (q[i].a->fall.remaining || q[i].a->immunity) continue;
        int k = q[i].a->kind;
        Joint ray = joint(q[i].x - cx, q[i].y + species[k].center - cy, q[i].z - cz);
        float d = dot3(ray, forward), dist = sqrtf(dot3(ray, ray));
        if (dist < 1.6f || dist > far || !framed(&lens, ray, d, 2.5f)) continue;
        lens.blocker = NULL;
        if (!(framed(&lens, ray, d, 0) && clear_shot(&lens, q + i, ray, d)) &&
            !partial_shot(&lens, q + i, time))
            continue;
        if (!frame.number[k]) frame.count++;
        frame.number[k]++;
        frame.animals++;
        if (!frame.range[k] || dist < frame.range[k]) frame.range[k] = dist;
        if (d / dist > best) {
            frame.primary = k;
            best = d / dist;
        }
    }
    return frame;
}
float world_photo_range(float cx, float cy, float cz, float fx, float fy, float fz, float time,
                        int *kind) {
    PhotoFrame frame = world_photo_frame(cx, cy, cz, fx, fy, fz, time, 1);
    if (!frame.count) return 0;
    if (kind) *kind = frame.primary;
    return frame.range[frame.primary];
}

int world_spot_animal(float cx, float cy, float cz, float fx, float fy, float fz, float time,
                      int *kind) {
    return world_photo_range(cx, cy, cz, fx, fy, fz, time, kind) > 0;
}

int world_nearest_tree(float x, float z, float max_dist, float *out_x, float *out_z) {
    int i, t;
    float best = max_dist;
    int hit = 0;
    for (i = 0; i < SLOT_N * SLOT_N; i++) {
        Chunk *s = &g_slots[i];
        if (!s->vbo) continue;
        for (t = 0; t < s->tree_count; t++) {
            float dx = s->tree_x[t] - x;
            float dz = s->tree_z[t] - z;
            float d = sqrtf(dx * dx + dz * dz);
            if (d < best) {
                best = d;
                *out_x = s->tree_x[t];
                *out_z = s->tree_z[t];
                hit = 1;
            }
        }
    }
    return hit;
}

int world_touch_cabin(float x, float z, float max_dist, float *out_x, float *out_z) {
    int i;
    float best = max_dist;
    int hit = 0;
    for (i = 0; i < SLOT_N * SLOT_N; i++) {
        Chunk *s = &g_slots[i];
        float dx, dz, d;
        if (!s->vbo || !s->has_cabin) continue;
        dx = s->cabin_x - x;
        dz = s->cabin_z - z;
        d = sqrtf(dx * dx + dz * dz);
        if (d < best) {
            best = d;
            *out_x = s->cabin_x;
            *out_z = s->cabin_z;
            hit = 1;
        }
    }
    return hit;
}

int world_cabin_count(void) {
    return g_cabin_count;
}

void world_cabin_at(int index, float *x, float *z) {
    if (index < 0 || index >= g_cabin_count) {
        *x = 0;
        *z = 0;
        return;
    }
    *x = g_cabins[index].x;
    *z = g_cabins[index].z;
}

void world_set_cabins(const float *xs, const float *zs, int count) {
    int i;
    if (count > MAX_CABINS) count = MAX_CABINS;
    if (count < 0) count = 0;
    g_cabin_count = count;
    for (i = 0; i < count; i++) {
        g_cabins[i].x = xs[i];
        g_cabins[i].z = zs[i];
    }
}

void world_remember_cabin(float x, float z) {
    int i;

    for (i = 0; i < g_cabin_count; i++) {
        if (fabsf(g_cabins[i].x - x) < 2.0f && fabsf(g_cabins[i].z - z) < 2.0f) return;
    }
    if (g_cabin_count == MAX_CABINS) {
        /* Keep home and the most recent discoveries. */
        memmove(g_cabins + 1, g_cabins + 2, (MAX_CABINS - 2) * sizeof *g_cabins);
        g_cabin_count--;
    }
    g_cabins[g_cabin_count].x = x;
    g_cabins[g_cabin_count].z = z;
    g_cabin_count++;
}
