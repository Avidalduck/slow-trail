#include "world.h"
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
#define ANIMAL_MAX 2
#define ROCK_MAX 4
#define SCRATCH_MAX 3000
#define LIFE_MAX 8
#define PER_LEVEL (SLOT_N * SLOT_N)

typedef struct {
    float x, z, phase;
    uint8_t kind;
} Animal;
typedef struct {
    float x, z, radius;
} Rock;

typedef struct {
    int cx, cz;
    Vtx *vbo;
    int n;
    float tree_x[TREE_MAX], tree_z[TREE_MAX];
    int tree_count, has_cabin;
    float cabin_x, cabin_z;
    Animal animals[ANIMAL_MAX];
    int animal_count;
    Rock rocks[ROCK_MAX];
    int rock_count;
} Chunk;
typedef struct {
    float x, z;
} Cabin;
typedef struct {
    float r, g, b;
} Color;
static uint32_t g_seed;
static bool g_new;
static Chunk g_slots[TILE_COUNT];
static int left[LAYERS], bottom[LAYERS], levels, pending, triangles, clipped;
static float origin_x, origin_z, g_px, g_pz, g_home_x, g_home_z;
static Vtx scratch[SCRATCH_MAX], *life;
static Cabin g_cabins[MAX_CABINS];
static int g_cabin_count;
static float sat(float x) {
    return fminf(1, fmaxf(0, x));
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
static int pick_animal(uint32_t key) {
    unsigned roll = key % 100u;
    if (roll < 1) return 7;
    if (roll < 2) return 6;
    if (roll < 4) return 5;
    if (roll < 7) return 3;
    if (roll < 10) return 4;
    if (roll < 13) return 8;
    if (roll < 22) return (int)((key >> 16) % 3u);
    return -1;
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
    n = pyramid(v, n, x, y - h * .18f, z, w, h, c);
    if (w > .55f)
        n = pyramid(v, n, x + w * .22f, y - h * .05f, z - w * .16f, w * .48f, h * .55f, shade(c, .82f));
    if (w > 1.05f)
        n = pyramid(v, n, x - w * .18f, y + h * .22f, z + w * .12f, w * .58f, h * .46f, shade(c, 1.08f));
    return n;
}
static int add_tree(Vtx *v, int n, float x, float y, float z, float h, uint32_t key, int level) {
    Color c = key % 11 == 0
                  ? (Color){.90f, .57f, .17f}
                  : mix((Color){.09f, .26f, .24f}, (Color){.24f, .44f, .28f}, (key & 255) / 255.f);
    if (level == 1) {
        n = pyramid(v, n, x, y - .38f, z, h * .21f, h * .72f, shade(c, .8f));
        return pyramid(v, n, x, y + .33f * h, z, h * .16f, h * .67f, c);
    }
    if (level == 0) {
        n = mesh_quad(v, n, SCRATCH_MAX, x - .14f, y - .6f, z, x + .14f, y - .6f, z, x + .1f,
                      y + h * .5f, z, x - .1f, y + h * .5f, z, .28f, .18f, .13f, 1);
        n = mesh_quad(v, n, SCRATCH_MAX, x, y - .6f, z - .14f, x, y - .6f, z + .14f, x, y + h * .5f,
                      z + .1f, x, y + h * .5f, z - .1f, .36f, .23f, .16f, 1);
        float u = h * .14f;
        n = mesh_quad(v, n, SCRATCH_MAX, x - u, y + .08f, z, x, y + .08f, z - u, x + u, y + .08f, z, x,
                      y + .08f, z + u, .18f, .29f, .19f, 1);
        n = pyramid(v, n, x, y + .16f * h, z, .21f * h, h * .53f, shade(c, .78f));
        n = pyramid(v, n, x, y + .36f * h, z, .17f * h, h * .49f, c);
        return pyramid(v, n, x, y + .55f * h, z, .12f * h, h * .45f, shade(c, 1.12f));
    }
    return pyramid(v, n, x, y - 1, z, h * .23f, h + 1, c);
}
static int add_cabin(Vtx *v, int n, float x, float z) {
    float y = world_height(x, z);
    n = mesh_box(v, n, SCRATCH_MAX, x, y - .24f, z, 2.9f, .6f, 2.1f, .29f, .24f, .21f, 1);
    n = mesh_box(v, n, SCRATCH_MAX, x, y + 1.4f, z, 2.5f, 1.2f, 1.85f, .68f, .43f, .24f, 1);
    for (int i = -1; i <= 1; i += 2) {
        float side = x + i * 3;
        n = mesh_quad(v, n, SCRATCH_MAX, side, y + 2.45f, z - 2.25f, x, y + 4.25f, z - 2.25f, x,
                      y + 4.25f, z + 2.25f, side, y + 2.45f, z + 2.25f, i > 0 ? .72f : .45f, .17f, .12f,
                      1);
        float fz = z + i * 1.85f;
        n = mesh_tri(v, n, SCRATCH_MAX, x - 2.5f, y + 2.55f, fz, x + 2.5f, y + 2.55f, fz, x, y + 4.2f,
                     fz, .43f, .26f, .16f, 1);
        n = mesh_box(v, n, SCRATCH_MAX, x + i * 1.6f, y + 1.6f, z - 1.88f, .5f, .52f, .05f, 1, .81f,
                     .41f, 1);
        n = mesh_box(v, n, SCRATCH_MAX, x + i * 2.52f, y + 1.6f, z, .05f, .52f, .76f, 1, .81f, .41f, 1);
    }
    n = mesh_box(v, n, SCRATCH_MAX, x, y + 1.25f, z - 1.88f, .48f, .92f, .08f, .26f, .17f, .12f, 1);
    return mesh_box(v, n, SCRATCH_MAX, x - 1.6f, y + 3.5f, z + .9f, .28f, .95f, .28f, .29f, .25f, .24f,
                    1);
}

/* Wheel ruts follow the carved bench independently of the coarse grass
 * colours. Each longitudinal strip belongs to exactly one near tile. */
static int ruts(int n, float ox, float oz) {
    for (int route = 0; route < 2; route++)
        for (int k = 0; k < 10; k++) {
            float z = oz + 1.5f * k, end = z + 1.5f;
            TrailPoint a = world_trail(z), b = world_trail(end);
            if (route) {
                TrailPoint h = world_pass(z);
                if (a.x - h.x < 2) continue;
                a = h;
                b = world_pass(end);
            }
            if (a.x < ox || a.x >= ox + CHUNK_WORLD) continue;
            float aw = hypotf(1, a.dx_dz), bw = hypotf(1, b.dx_dz);
            for (int side = -1; side <= 1; side += 2) {
                float ax = a.x + side * aw * .88f, bx = b.x + side * bw * .88f;
                float y = world_height(ax, z) + .047f, h = world_height(bx, end) + .047f;
                n = mesh_quad(scratch, n, SCRATCH_MAX, ax - aw * .17f, y, z, ax + aw * .17f, y, z,
                              bx + bw * .17f, h, end, bx - bw * .17f, h, end, .64f, .423f, .25f, 1);
            }
        }
    return n;
}
/* The cabin sits just off the hardpack. Its pullout is always on the
 * centreline, even on a banked bend. */
static int props(Chunk *s, int n, float ox, float oz, int level) {
    if (level > 2) return n;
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
                float near_z = 24 + 300 * roundf((z - 24) / 300);
                float near_x = world_trail(near_z).x - 11;
                if ((fabsf(z - world_ford_z(z)) < 10 && x >= world_trail(z).x - 2 &&
                     x <= world_river_x(z) + 65) ||
                    a.trail > 0 || y < .7f || (fabsf(x - near_x) < 4 && fabsf(z - near_z) < 4))
                    continue;
                int placed_animal = 0;
                if (i == 0 && level == 0 && s->animal_count < ANIMAL_MAX && y > 1.f && y < 195) {
                    int kind = pick_animal(key);
                    if (kind >= 0) {
                        s->animals[s->animal_count++] =
                            (Animal){x, z, (key & 255) / 40.f, (uint8_t)kind};
                        placed_animal = 1;
                    }
                }
                if (placed_animal) {
                    continue;
                } else if (key % 5 < 2 && y < 185 + (key % 32) && a.rock < .52f &&
                           fabsf(x - nearest_trail(x, z).x) > 5) {
                    if (!level && s->tree_count < TREE_MAX) {
                        int j = s->tree_count++;
                        s->tree_x[j] = x;
                        s->tree_z[j] = z;
                    }
                    n = add_tree(scratch, n, x, y, z, 4.3f + (key >> 24) * .024f, key, level);
                } else if (level == 0 && s->rock_count < ROCK_MAX && (key % 3) != 1 && y > .8f &&
                           y < 240 && fabsf(x - nearest_trail(x, z).x) > 7.5f) {
                    unsigned sz = key % 9u;
                    float w = sz < 4 ? .26f + (key & 7) * .025f
                              : sz < 7 ? .62f + (key & 7) * .05f
                                       : 1.15f + (key & 7) * .07f;
                    float h = sz < 4 ? .20f + ((key >> 3) & 7) * .02f
                              : sz < 7 ? .40f + ((key >> 3) & 7) * .035f
                                       : .78f + ((key >> 3) & 7) * .05f;
                    s->rocks[s->rock_count++] = (Rock){x, z, w * .90f + .38f};
                    n = add_rock(scratch, n, x, y - .08f, z, w, h, key);
                }
            }
    return n;
}
typedef struct {
    float x, y, z;
    Color c;
} Point;
static Point grid[CHUNK_N + 1][CHUNK_N + 1];

static Point sample(float x, float z, int level) {
    WorldSample a = world_sample(x, z);
    Color meadow = mix((Color){.78f, .68f, .37f}, (Color){.24f, .48f, .31f}, a.moisture);
    Color stone = mix((Color){.55f, .48f, .43f}, (Color){.34f, .39f, .46f}, a.moisture);
    Color c = mix(meadow, stone, sat(a.rock * 1.4f - .23f));
    c = mix(c, (Color){.94f, .95f, .93f}, sat((a.height - 262) * .015f + (a.moisture - .5f) * 1.2f));
    if (a.height < 2) c = mix((Color){.78f, .71f, .53f}, c, sat(a.height * .5f));
    if (level < 3) c = mix(c, (Color){.76f, .52f, .32f}, a.trail * (1 - .16f * level));
    return (Point){x, a.height, z, c};
}
static int triangle(int n, Point a, Point b, Point c, float light) {
    Point p[3] = {a, b, c};
    for (int i = 0; i < 3; i++) {
        Color t = shade(p[i].c, light);
        n = mesh_vert(scratch, n, SCRATCH_MAX, p[i].x, p[i].y, p[i].z, t.r, t.g, t.b, 1);
    }
    return n;
}
static float lighting(float dx, float dz, float step) {
    float sunlight = (.78f * step - .57f * dx + .28f * dz) / sqrtf(step * step + dx * dx + dz * dz);
    return .55f + .62f * fmaxf(0, sunlight);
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
    for (int z = 0; z < cells; z++)
        for (int x = 0; x < cells; x++) {
            Point a = grid[z][x], b = grid[z][x + 1], c = grid[z + 1][x + 1], d = grid[z + 1][x];
            n = triangle(n, a, b, c, lighting(b.y - a.y, c.y - b.y, step));
            n = triangle(n, a, c, d, lighting(c.y - d.y, d.y - a.y, step) * .982f);
            if (a.y < 0 || b.y < 0 || c.y < 0 || d.y < 0) {
                float k = (fabsf(a.z - world_ford_z(a.z)) < 10 ? .15f : 0) +
                          (mix_hash(cx * cells + x, cz * cells + z, 19) & 31) / 1024.f;
                n = mesh_quad(scratch, n, SCRATCH_MAX, a.x, 0, a.z, b.x, 0, b.z, c.x, 0, c.z, d.x, 0,
                              d.z, .15f + k, .49f + k, .55f + k, 1);
            }
        }
    /* Downward skirts span the longest chord on the next coarser grid. */
    for (int i = 0; i < cells; i++)
        for (int side = 0; side < 4; side++) {
            int e = (side & 1) * cells;
            Point a = side < 2 ? grid[e][i] : grid[i][e], b = side < 2 ? grid[e][i + 1] : grid[i + 1][e];
            float depth = step * 3;
            n = mesh_quad(scratch, n, SCRATCH_MAX, a.x, a.y, a.z, b.x, b.y, b.z, b.x, b.y - depth, b.z,
                          a.x, a.y - depth, a.z, a.c.r * .82f, a.c.g * .82f, a.c.b * .82f, 1);
        }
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
    if (n == SCRATCH_MAX) clipped++;
    for (int i = 0; i < n; i++) {
        scratch[i].x -= origin_x;
        scratch[i].z -= origin_z;
    }
    s->vbo = linearAlloc(n * sizeof(Vtx));
    if (s->vbo) {
        memcpy(s->vbo, scratch, n * sizeof(Vtx));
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
static void release(Chunk *s) {
    if (s->vbo) linearFree(s->vbo);
    memset(s, 0, sizeof(*s));
}
void world_free(void) {
    for (int i = 0; i < TILE_COUNT; i++)
        release(&g_slots[i]);
    if (life) linearFree(life);
    life = NULL;
}
void world_init(uint32_t seed, bool is_new) {
    g_seed = seed;
    terrain_seed(seed);
    g_new = is_new;
    levels = is_new ? 7 : 6;
    origin_x = origin_z = 0;
    clipped = 0;
    pending = levels * PER_LEVEL;
    g_cabin_count = 0;
    g_home_z = 24;
    g_home_x = world_trail(g_home_z).x - 11;
    world_remember_cabin(g_home_x, g_home_z);
    life = linearAlloc(LIFE_MAX * 420 * sizeof(Vtx));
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
/* Each ring covers whole 2x2 groups of children. When a border moves,
 * keep drawing the parent until all four replacement tiles are available. */
static void stream(float x, float z, int budget) {
    g_px = x;
    g_pz = z;
    rebase(x, z);
    if (!pending && budget < TILE_COUNT && left[0] == 2 * (int)floorf(x / (2 * CHUNK_WORLD)) - 2 &&
        bottom[0] == 2 * (int)floorf(z / (2 * CHUNK_WORLD)) - 2)
        return;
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
}
void world_update(float x, float z) {
    stream(x, z, g_new ? 3 : 2);
}
void world_warm(float x, float z) {
    stream(x, z, TILE_COUNT);
}
static void animal_world(const Animal *a, float time, float *x, float *y, float *z) {
    int kind = a->kind;
    float span = kind == 2 ? 2.6f : kind == 6 ? 1.5f : kind == 8 ? 0.35f : 0.7f;
    float wander = sinf(time * 0.45f + a->phase) * span;
    *x = a->x + cosf(a->phase) * wander;
    *z = a->z + sinf(a->phase) * wander;
    *y = world_height(*x, *z);
    if (kind == 2)
        *y += 4.4f + sinf(time * 2.1f + a->phase) * 0.7f;
    else if (kind == 6)
        *y += 6.5f + sinf(time * 1.1f + a->phase) * 0.35f;
    else if (kind == 1 || kind == 8)
        *y += fabsf(sinf(time * 3.2f + a->phase)) * (kind == 8 ? 0.08f : 0.18f);
}

static int life_vert(Vtx *v, int n, float x, float y, float z, float r, float g, float b) {
    return mesh_vert(v, n, 420, x, y, z, r, g, b, 1.0f);
}

static int life_box(Vtx *v, int n, float yaw, float ox, float oy, float oz, float cx, float cy, float cz,
                    float hx, float hy, float hz, float r, float g, float b) {
    Vtx local[36];
    int count = mesh_box(local, 0, 36, cx, cy, cz, hx, hy, hz, r, g, b, 1.0f);
    float cyaw = cosf(yaw);
    float syaw = sinf(yaw);
    int i;
    for (i = 0; i < count; i++) {
        float x = local[i].x;
        float z = local[i].z;
        n = life_vert(v, n, ox + x * cyaw + z * syaw, oy + local[i].y, oz - x * syaw + z * cyaw, r, g,
                      b);
    }
    return n;
}

static int wings(Vtx *v, int n, float x, float y, float z, float face, float span, float lift, float r,
                 float g, float b) {
    n = mesh_quad(v, n, 420, x, y, z, x + cosf(face) * span, y + lift, z - sinf(face) * span,
                  x + cosf(face) * span, y + lift * 0.2f, z - sinf(face) * span, x, y + 0.02f, z, r, g,
                  b, 1);
    return mesh_quad(v, n, 420, x, y, z, x - cosf(face) * span, y + lift, z + sinf(face) * span,
                     x - cosf(face) * span, y + lift * 0.2f, z + sinf(face) * span, x, y + 0.02f, z,
                     r * 0.86f, g * 0.86f, b * 0.86f, 1);
}

static int build_posed(Vtx *v, int kind, float phase, float time, float x, float y, float z, float face) {
    int n = 0;
    if (kind == 2) {
        float wing = sinf(time * 6.0f + phase) * 0.55f;
        n = life_box(v, n, face, x, y, z, 0, 0, 0, 0.10f, 0.08f, 0.22f, 0.55f, 0.50f, 0.46f);
        return wings(v, n, x, y, z, face, 0.7f, wing, 0.72f, 0.70f, 0.64f);
    }
    if (kind == 6) {
        float wing = sinf(time * 2.4f + phase) * 0.35f;
        n = life_box(v, n, face, x, y, z, 0, 0, 0, 0.16f, 0.14f, 0.18f, 0.42f, 0.36f, 0.28f);
        n = life_box(v, n, face, x, y, z, -0.07f, 0.08f, 0.16f, 0.035f, 0.035f, 0.02f, 0.95f, 0.86f,
                     0.35f);
        n = life_box(v, n, face, x, y, z, 0.07f, 0.08f, 0.16f, 0.035f, 0.035f, 0.02f, 0.95f, 0.86f,
                     0.35f);
        return wings(v, n, x, y, z, face, 0.85f, wing, 0.55f, 0.48f, 0.38f);
    }
    if (kind == 1 || kind == 8) {
        float s = kind == 8 ? 0.62f : 1.f;
        float r = kind == 8 ? 0.55f : 0.62f, g = kind == 8 ? 0.40f : 0.58f, b = kind == 8 ? 0.22f : 0.50f;
        n = life_box(v, n, face, x, y, z, 0, 0.28f * s, 0, 0.16f * s, 0.12f * s, 0.22f * s, r, g, b);
        n = life_box(v, n, face, x, y, z, 0, 0.46f * s, 0.20f * s, 0.08f * s, 0.08f * s, 0.10f * s,
                     r + 0.08f, g + 0.08f, b + 0.08f);
        n = life_box(v, n, face, x, y, z, -0.05f * s, 0.62f * s, 0.18f * s, 0.03f, 0.12f * s, 0.03f,
                     0.75f, 0.70f, 0.62f);
        return life_box(v, n, face, x, y, z, 0.05f * s, 0.62f * s, 0.18f * s, 0.03f, 0.12f * s, 0.03f,
                        0.75f, 0.70f, 0.62f);
    }
    if (kind == 3) {
        n = life_box(v, n, face, x, y, z, 0, 0.42f, 0, 0.12f, 0.14f, 0.32f, 0.86f, 0.42f, 0.16f);
        n = life_box(v, n, face, x, y, z, 0, 0.36f, 0.02f, 0.08f, 0.08f, 0.22f, 0.93f, 0.86f, 0.72f);
        n = life_box(v, n, face, x, y, z, 0, 0.58f, 0.36f, 0.08f, 0.08f, 0.12f, 0.90f, 0.48f, 0.18f);
        n = life_box(v, n, face, x, y, z, 0, 0.48f, -0.42f, 0.08f, 0.06f, 0.16f, 0.92f, 0.50f, 0.20f);
        return n;
    }
    if (kind == 4) {
        n = life_box(v, n, face, x, y, z, 0, 0.62f, 0, 0.16f, 0.20f, 0.32f, 0.72f, 0.70f, 0.64f);
        n = life_box(v, n, face, x, y, z, 0, 0.92f, 0.34f, 0.09f, 0.10f, 0.14f, 0.78f, 0.76f, 0.70f);
        n = life_box(v, n, face, x, y, z, -0.06f, 1.12f, 0.28f, 0.02f, 0.10f, 0.02f, 0.45f, 0.38f,
                     0.28f);
        n = life_box(v, n, face, x, y, z, 0.06f, 1.12f, 0.28f, 0.02f, 0.10f, 0.02f, 0.45f, 0.38f, 0.28f);
        return n;
    }
    if (kind == 7) {
        n = life_box(v, n, face, x, y, z, 0, 0.85f, 0, 0.32f, 0.28f, 0.55f, 0.24f, 0.16f, 0.11f);
        n = life_box(v, n, face, x, y, z, 0, 1.05f, 0.62f, 0.16f, 0.14f, 0.18f, 0.28f, 0.18f, 0.12f);
        n = life_box(v, n, face, x, y, z, 0, 0.42f, 0.28f, 0.08f, 0.16f, 0.08f, 0.16f, 0.11f, 0.08f);
        n = life_box(v, n, face, x, y, z, 0, 0.42f, -0.28f, 0.08f, 0.16f, 0.08f, 0.16f, 0.11f, 0.08f);
        return n;
    }
    {
        float s = kind == 5 ? 1.45f : 1.f;
        float r = kind == 5 ? 0.36f : 0.45f, g = kind == 5 ? 0.24f : 0.30f, b = kind == 5 ? 0.14f : 0.18f;
        n = life_box(v, n, face, x, y, z, 0, 0.72f * s, 0, 0.18f * s, 0.22f * s, 0.40f * s, r, g, b);
        n = life_box(v, n, face, x, y, z, 0, 1.05f * s, 0.42f * s, 0.10f * s, 0.12f * s, 0.16f * s,
                     r + 0.07f, g + 0.06f, b + 0.04f);
        n = life_box(v, n, face, x, y, z, -0.10f * s, 0.32f * s, 0.22f * s, 0.04f, 0.16f * s, 0.04f,
                     0.30f, 0.20f, 0.12f);
        n = life_box(v, n, face, x, y, z, 0.10f * s, 0.32f * s, 0.22f * s, 0.04f, 0.16f * s, 0.04f,
                     0.30f, 0.20f, 0.12f);
        n = life_box(v, n, face, x, y, z, -0.10f * s, 0.32f * s, -0.22f * s, 0.04f, 0.16f * s, 0.04f,
                     0.30f, 0.20f, 0.12f);
        n = life_box(v, n, face, x, y, z, 0.10f * s, 0.32f * s, -0.22f * s, 0.04f, 0.16f * s, 0.04f,
                     0.30f, 0.20f, 0.12f);
        if (kind == 5) {
            n = life_box(v, n, face, x, y, z, -0.16f, 1.55f, 0.48f, 0.16f, 0.03f, 0.03f, 0.42f, 0.30f,
                         0.18f);
            n = life_box(v, n, face, x, y, z, 0.16f, 1.55f, 0.48f, 0.16f, 0.03f, 0.03f, 0.42f, 0.30f,
                         0.18f);
        }
        return n;
    }
}

static int build_animal(Vtx *v, const Animal *a, float time) {
    float x, y, z;
    animal_world(a, time, &x, &y, &z);
    return build_posed(v, a->kind, a->phase, time, x, y, z, a->phase + time * 0.2f);
}

static void draw_life(float time, Submit submit) {
    if (!life) return;
    int count = 0, n = 0;
    for (int i = 0; i < PER_LEVEL && count < LIFE_MAX; i++) {
        Chunk *s = &g_slots[i];
        for (int j = 0; s->vbo && j < s->animal_count && count < LIFE_MAX; j++) {
            Animal *a = &s->animals[j];
            float dx = a->x - g_px, dz = a->z - g_pz;
            if (dx * dx + dz * dz > 46 * 46) continue;
            n += build_animal(life + n, a, time);
            count++;
        }
    }
    for (int i = 0; i < n; i++) {
        life[i].x -= origin_x;
        life[i].z -= origin_z;
    }
    if (n) {
        submit(life, n);
        triangles += n / 3;
    }
}
typedef struct {
    float x, z, fx, fz, far;
    Submit submit;
} View;
static void draw_tile(const View *v, int l, int x, int z) {
    float size = CHUNK_WORLD * (1 << l);
    float dx = (x + .5f) * size - v->x, dz = (z + .5f) * size - v->z;
    float f = dx * v->fx + dz * v->fz, side = fabsf(dx * v->fz - dz * v->fx);
    float margin = 1.04f * size + 6;
    if (f < -margin || f > v->far + margin || side > f * 1.05f + margin) return;
    if (l > 0 && ready(l - 1, 2 * x, 2 * z) && ready(l - 1, 2 * x + 1, 2 * z) &&
        ready(l - 1, 2 * x, 2 * z + 1) && ready(l - 1, 2 * x + 1, 2 * z + 1)) {
        for (int j = 0; j < 2; j++)
            for (int i = 0; i < 2; i++)
                draw_tile(v, l - 1, 2 * x + i, 2 * z + j);
    } else {
        Chunk *s = slot(l, x, z);
        if (s->vbo) {
            v->submit(s->vbo, s->n);
            triangles += s->n / 3;
        }
    }
}
void world_draw(float cx, float cz, float fx, float fz, float far_plane, float time, Submit submit) {
    View view = {cx, cz, fx, fz, far_plane, submit};
    triangles = 0;
    int l = levels - 1;
    for (int i = 0; i < SLOT_N; i++)
        for (int j = 0; j < SLOT_N; j++)
            draw_tile(&view, l, left[l] + i, bottom[l] + j);
    draw_life(time, submit);
}
int world_obstacle(float x, float z) {
    for (int i = 0; i < PER_LEVEL; i++) {
        Chunk *s = &g_slots[i];
        if (!s->vbo) continue;
        if (s->has_cabin && fabsf(x - s->cabin_x) < 3.1f && fabsf(z - s->cabin_z) < 2.45f) return 1;
        for (int t = 0; t < s->tree_count; t++) {
            float dx = s->tree_x[t] - x, dz = s->tree_z[t] - z;
            if (dx * dx + dz * dz < .88f) return 1;
        }
        for (int r = 0; r < s->rock_count; r++) {
            float dx = s->rocks[r].x - x, dz = s->rocks[r].z - z;
            float reach = s->rocks[r].radius;
            if (dx * dx + dz * dz < reach * reach) return 1;
        }
    }
    return 0;
}
const char *world_animal_name(int kind) {
    switch (kind) {
    case 1: return "rabbit";
    case 2: return "bird";
    case 3: return "fox";
    case 4: return "goat";
    case 5: return "elk";
    case 6: return "owl";
    case 7: return "bear";
    case 8: return "marmot";
    default: return "deer";
    }
}

int world_animal_count(void) {
    return 9;
}

const char *world_animal_note(int kind) {
    switch (kind) {
    case 1: return "Meadow rabbit    /    Animal";
    case 2: return "Songbird    /    Bird";
    case 3: return "Red fox    /    Animal";
    case 4: return "Alpine goat    /    Animal";
    case 5: return "High-country elk    /    Animal";
    case 6: return "Night owl    /    Bird";
    case 7: return "Trail bear    /    Animal";
    case 8: return "Rock marmot    /    Animal";
    default: return "Valley deer    /    Animal";
    }
}

int world_gallery(Vtx *v, int cap, int kind, float time, float x, float y, float z, float facing) {
    int i, n;
    float scale, lift, ox, oz;
    /* build_posed writes at most 420 vertices straight into v. */
    if (cap < 420) return 0;
    if (kind < 0 || kind >= world_animal_count()) kind = 0;
    lift = (kind == 2 || kind == 6) ? 0.9f : 0.f;
    scale = kind == 8 ? 2.35f : (kind == 1 || kind == 2) ? 2.05f : (kind == 5 || kind == 7) ? 1.28f : 1.65f;
    n = build_posed(v, kind, 0.4f, time, 0, 0, 0, facing);
    ox = world_origin_x();
    oz = world_origin_z();
    for (i = 0; i < n; i++) {
        float lx = v[i].x, ly = v[i].y, lz = v[i].z;
        v[i].x = x - ox + lx * scale;
        v[i].y = y + lift + ly * scale;
        v[i].z = z - oz + lz * scale;
    }
    for (i = 0; i < 8 && n + 3 <= cap; i++) {
        float a = i * 0.78539816f, b = a + 0.78539816f;
        n = mesh_tri(v, n, cap, x - ox, y + 0.02f, z - oz, x - ox + cosf(a) * 1.55f, y + 0.02f,
                     z - oz + sinf(a) * 1.55f, x - ox + cosf(b) * 1.55f, y + 0.02f,
                     z - oz + sinf(b) * 1.55f, 0.34f, 0.40f, 0.30f, 1);
    }
    return n;
}

int world_spot_animal(float cx, float cy, float cz, float fx, float fy, float fz, float time,
                      int *kind) {
    float flen = sqrtf(fx * fx + fy * fy + fz * fz);
    float best = 0.86f;
    int hit = 0;
    int slot, i;
    if (flen < 0.001f) return 0;
    fx /= flen;
    fy /= flen;
    fz /= flen;
    for (slot = 0; slot < SLOT_N * SLOT_N; slot++) {
        Chunk *s = &g_slots[slot];
        if (!s->vbo) continue;
        for (i = 0; i < s->animal_count; i++) {
            float x, y, z, dx, dy, dz, dist, dot;
            animal_world(&s->animals[i], time, &x, &y, &z);
            dx = x - cx;
            dy = (y + 0.6f) - cy;
            dz = z - cz;
            dist = sqrtf(dx * dx + dy * dy + dz * dz);
            if (dist < 3.2f || dist > 24.0f) continue;
            dot = (dx * fx + dy * fy + dz * fz) / dist;
            if (dot > best) {
                best = dot;
                *kind = s->animals[i].kind;
                hit = 1;
            }
        }
    }
    return hit;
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
