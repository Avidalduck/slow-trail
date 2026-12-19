#include "world.h"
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
#define ROCK_REACH 2.15f /* 1.64 m widest rock + tyre corner */
#define ROCK_SINK .18f
#define ROCK_BURIAL .08f
#define SCRATCH_MAX 3000
#define LIFE_MAX 8
#define PER_LEVEL (SLOT_N * SLOT_N)

typedef struct {
    float x, z, phase, home_x, home_z;
    float vx, vz, alert, linger, stride;
    uint8_t kind;
} Animal;
typedef struct {
    float x, z, base_y, w, h, inv_radius_sq;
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
    float tree_x[TREE_MAX], tree_z[TREE_MAX];
    int tree_count, has_cabin;
    float cabin_x, cabin_z;
    Rock rocks[ROCK_MAX];
    int rock_count;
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
    n = pyramid(v, n, x, y - h * ROCK_SINK, z, w, h, c);
    if (w > .55f)
        n = pyramid(v, n, x + w * .22f, y - h * .05f, z - w * .16f, w * .48f, h * .55f, shade(c, .82f));
    if (w > 1.05f)
        n = pyramid(v, n, x + w * shoulder.x, y + h * shoulder.y, z + w * shoulder.z,
                    w * shoulder.w, h * shoulder.h, shade(c, 1.08f));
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
                if (i == 0 && level == 0 && y > 1.f && y < 195) {
                    int kind = species_roll(key);
                    if (kind >= 0) {
                        remember_animal(x, z, kind, (key & 255) / 40.f);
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
                    float base = y - ROCK_BURIAL, radius = w + .26f;
                    s->rocks[s->rock_count++] = (Rock){x, z, base, w, h, 1.f / (radius * radius)};
                    n = add_rock(scratch, n, x, base, z, w, h, key);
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
    herd_count=0;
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
void world_wildlife_step(float dt, float speed) {
    if (!(dt > 0) || !isfinite(dt) || !isfinite(speed)) return;
    dt = fminf(dt, .1f);
    float blend = 1 - expf(-dt * 6);
    for (int i = 0; i < herd_count; i++) {
        Animal *a = &herd[i];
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
        if (!world_animal_flying(a->kind) && world_height(x, z) < .6f) {
            a->vx = 0;
            a->vz = 0;
            continue;
        }
        a->x = x;
        a->z = z;
        a->stride += dt * sqrtf(motion) * 1.25f;
    }
}

/* An animal follows a small arc around its home tile. Pose and camera
 * targeting share one path so a photograph records the visible subject. */
static float animal_world(const Animal *a, float time, float *x, float *y, float *z) {
    int k = a->kind;
    bool bird = world_animal_flying(k);
    float r = bird ? 2.8f : k == MARMOT ? .45f : k == MEADOW_RABBIT ? 1.f : 2.1f;
    float heading = a->phase + time * (bird ? .89f : .32f);
    *x = a->x + r * sinf(heading);
    *z = a->z + r * cosf(heading);
    *y = world_height(*x, *z);
    if (bird)
        *y += (k == SONGBIRD ? 4.4f : k == NIGHT_OWL ? 6.5f : 8.f) + .43f * sinf(1.7f * time + a->phase);
    else if (k == MEADOW_RABBIT)
        *y += .149f * fabsf(sinf(time * species[k].pace + a->phase));
    if (a->vx * a->vx + a->vz * a->vz > .04f) {
        float arc = r * (bird ? .89f : .32f);
        return atan2f(a->vx + arc * cosf(heading), a->vz - arc * sinf(heading));
    }
    return heading + 1.5707963f;
}

typedef struct {
    const Animal *a;
    float x, y, z, face, score;
} Sighting;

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
        if (ahead < -3 || fabsf(dx * fz - dz * fx) > ahead * 1.1f + 4) continue;
        float u = q.x - g_px, w = q.z - g_pz;
        if (u * u + w * w > 46.f * 46.f) continue;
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

static void draw_life(float time, Submit submit, float cx, float cz, float fx, float fz) {
    if (!life) return;
    Sighting q[LIFE_MAX];
    int count = visible_animals(q, time, cx, cz, fx, fz), n = 0;
    for (int i = 0; i < count; i++) {
        const Animal *a = q[i].a;
        n += animal_mesh(life + n, a->kind, a->phase + a->stride, time, q[i].x - origin_x, q[i].y,
                         q[i].z - origin_z, q[i].face, q[i].score < 21.f * 21.f, false, false);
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
    draw_life(time, submit, cx, cz, fx, fz);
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

static float tyre_contact(const Rock *r, float dx, float dz, float ground, float fx, float fz) {
    /* Only close rocks reach this loop. At each rolling offset u the
     * underside of the tyre rises .42 - sqrt(.42^2 - u^2) from its bottom. */
    static const float rise[] = {0, .007689f, .031670f, .075326f, .147971f, .291938f};
    float span = fabsf(fx) + fabsf(fz);
    float top = r->h * (1.f - ROCK_SINK);
    float peak = r->base_y - ground + top;
    if (peak <= 0 || span == 0) return 0;
    float inv_span = 1.f / span, slope = r->h / r->w;
    float support = 0;
    for (int i = -5; i <= 5; ++i) {
        float u = i * .08f, x = dx + u * fx, z = dz + u * fz;
        float d = tread_distance(x, z, fx, fz, inv_span);
        if (d >= r->w) continue;
        float y = peak - d * slope;
        /* The small dark facet is inside the main pyramid. Only the raised
         * shoulder protrudes. Blend its open bottom into the main face. */
        if (r->w > 1.05f) {
            float s = tread_distance(x - r->w * shoulder.x, z - r->w * shoulder.z, fx, fz, inv_span);
            float inset = r->w * shoulder.w - s;
            if (inset > 0) {
                float lip = r->base_y - ground + r->h * shoulder.y +
                            inset * slope * (shoulder.h / shoulder.w);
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

static float rock_contact(float x, float z, bool tyre, float ground, float fx, float fz) {
    /* A tyre can touch a rock centred across a tile seam. Look up only the
     * one to four overlapping slots and reject stale entries while streaming. */
    int x0 = (int)floorf((x - ROCK_REACH) / CHUNK_WORLD);
    int x1 = (int)floorf((x + ROCK_REACH) / CHUNK_WORLD);
    int z0 = (int)floorf((z - ROCK_REACH) / CHUNK_WORLD);
    int z1 = (int)floorf((z + ROCK_REACH) / CHUNK_WORLD);
    float lift = 0;
    for (int cz = z0; cz <= z1; ++cz)
        for (int cx = x0; cx <= x1; ++cx) {
            if (!ready(0, cx, cz)) continue;
            const Chunk *s = slot(0, cx, cz);
            for (int i = 0; i < s->rock_count; ++i) {
                const Rock *r = &s->rocks[i];
                float dx = x - r->x, dz = z - r->z;
                if (tyre) {
                    /* A .42 m rolling radius and .165 m half-width fit in .46 m. */
                    if (fabsf(dx) < r->w + .46f && fabsf(dz) < r->w + .46f)
                        lift = fmaxf(lift, tyre_contact(r, dx, dz, ground, fx, fz));
                } else {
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
    return rock_contact(x, z, false, 0, 0, 0);
}

float world_tyre_lift(float x, float z, float ground, float fx, float fz) {
    return rock_contact(x, z, true, ground, fx, fz);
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
bool world_animal_flying(int kind) {
    return kind == SONGBIRD || kind == NIGHT_OWL || kind == BALD_EAGLE;
}
static int guide_model(Vtx *v, int cap, int kind, float time, float x, float y, float z, float facing,
                       bool hidden) {
    const int sides = 16;
    if (cap < ANIMAL_CAP + sides * 21) return 0;
    kind = species_id(kind);
    x -= origin_x;
    z -= origin_z;
    float lift = world_animal_flying(kind) ? 1.45f : 0.f;
    int n = animal_mesh(v, kind, .4f, time, x, y + lift, z, facing, true, true, hidden);
    /* Stepped turf base and a compact contact shadow under the feet. */
    for (int i = 0; i < sides; i++) {
        float a = i * .39269908f, b = a + .39269908f;
        float ax = cosf(a), az = sinf(a), bx = cosf(b), bz = sinf(b);
        float light = .82f + .13f * ax + .03f * (i % 2);
        n = mesh_tri(v, n, cap, x, y + .012f, z, x + ax * .83f, y + .012f, z + az * .83f, x + bx * .83f,
                     y + .012f, z + bz * .83f, .18f, .24f, .19f, 1);
        n = mesh_quad(v, n, cap, x + ax * .83f, y + .012f, z + az * .83f, x + bx * .83f, y + .012f,
                      z + bz * .83f, x + bx * 1.57f, y, z + bz * 1.57f, x + ax * 1.57f, y,
                      z + az * 1.57f, .32f, .425f, .275f, 1);
        n = mesh_quad(v, n, cap, x + ax * 1.57f, y, z + az * 1.57f, x + bx * 1.57f, y, z + bz * 1.57f,
                      x + bx * 1.61f, y - .091f, z + bz * 1.61f, x + ax * 1.61f, y - .091f,
                      z + az * 1.61f, .37f * light, .455f * light, .26f * light, 1);
        n = mesh_quad(v, n, cap, x + ax * 1.61f, y - .091f, z + az * 1.61f, x + bx * 1.61f, y - .091f,
                      z + bz * 1.61f, x + bx * 1.48f, y - .286f, z + bz * 1.48f, x + ax * 1.48f,
                      y - .286f, z + az * 1.48f, .315f * light, .231f * light, .154f * light, 1);
    }
    return n;
}
int world_gallery(Vtx *v, int cap, int kind, float time, float x, float y, float z, float facing) {
    return guide_model(v, cap, kind, time, x, y, z, facing, false);
}
int world_mystery(Vtx *v, int cap, int kind, float time, float x, float y, float z, float facing) {
    return guide_model(v, cap, kind, time, x, y, z, facing, true);
}

float world_photo_range(float cx, float cy, float cz, float fx, float fy, float fz, float time,
                        int *kind) {
    float horiz = hypotf(fx, fz), len = hypotf(horiz, fy);
    if (horiz < .001f || !life) return 0;
    Sighting q[LIFE_MAX];
    int count = visible_animals(q, time, cx, cz, fx / horiz, fz / horiz);
    float best = .91f;
    float hit = 0;
    for (int i = 0; i < count; i++) {
        int k = q[i].a->kind;
        float dx = q[i].x - cx, dy = q[i].y + species[k].center - cy, dz = q[i].z - cz;
        float dist = sqrtf(dx * dx + dy * dy + dz * dz);
        if (dist < 1.6f || dist > PHOTO_RANGE) continue;
        float dot = (dx * fx + dy * fy + dz * fz) / (len * dist);
        if (dot > best) {
            bool blocked = false;
            for (float d = 1.5f; d < dist - .6f; d += 1.5f) {
                float u = d / dist;
                if (world_height(cx + dx * u, cz + dz * u) > cy + dy * u) {
                    blocked = true;
                    break;
                }
            }
            if (blocked) continue;
            *kind = k;
            best = dot;
            hit = dist;
        }
    }
    return hit;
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
