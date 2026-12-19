#include "world.h"
#include "mesh.h"

#include <3ds.h>
#include <citro3d.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define SCRATCH_MAX 3600
#define TREE_MAX 8
#define ANIMAL_MAX 3
#define JOB_MAX 96
#define RETIRE_MAX 32

typedef struct {
    float x, z, phase;
    u8 kind;
} Animal;

typedef struct {
    int cx, cz;
    int ready;
    Vtx* vbo;
    int n_terrain;
    int n_water;
    int n_props;
    float tree_x[TREE_MAX];
    float tree_z[TREE_MAX];
    int tree_count;
    int has_cabin;
    float cabin_x, cabin_z;
    Animal animals[ANIMAL_MAX];
    int animal_count;
} Chunk;

typedef struct {
    int cx, cz;
} Job;

typedef struct {
    float x, z;
} Cabin;

static u32 g_seed = 1;
static int g_new = 0;
static int g_radius = 2;
static Chunk g_slots[SLOT_N * SLOT_N];
static Vtx g_scratch[SCRATCH_MAX];
static Job g_jobs[JOB_MAX];
static int g_job_count = 0;
static u32 g_freed = 0;
static int g_pcx = 0;
static int g_pcz = 0;
static float g_px = 0.0f;
static float g_pz = 0.0f;
static Vtx* g_life_vbo = NULL;
static int g_has_player = 0;
static Cabin g_cabins[MAX_CABINS];
static int g_cabin_count = 0;
static float g_home_x = 0;
static float g_home_z = 0;
static Vtx* g_retire[RETIRE_MAX];
static int g_retire_n = 0;

void world_remember_cabin(float x, float z);

static float smoothstep(float e0, float e1, float x)
{
    float t = (x - e0) / (e1 - e0);
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    return t * t * (3.0f - 2.0f * t);
}

static float hash2(int x, int z)
{
    u32 n = (u32)x * 374761393u ^ (u32)z * 668265263u ^ g_seed * 1442695041u;
    n = (n ^ (n >> 13)) * 1274126177u;
    n ^= n >> 16;
    return (float)(n & 65535u) / 65535.0f;
}

static u32 mix_hash(int x, int z, int salt)
{
    u32 n = (u32)x * 198491317u ^ (u32)z * 6542989u ^ g_seed ^ (u32)salt * 9737333u;
    n ^= n >> 16;
    n *= 2246822519u;
    n ^= n >> 13;
    return n;
}

static float value_noise(float x, float z)
{
    int x0 = (int)floorf(x);
    int z0 = (int)floorf(z);
    float tx = smoothstep(0.0f, 1.0f, x - (float)x0);
    float tz = smoothstep(0.0f, 1.0f, z - (float)z0);
    float a = hash2(x0, z0);
    float b = hash2(x0 + 1, z0);
    float c = hash2(x0, z0 + 1);
    float d = hash2(x0 + 1, z0 + 1);
    float ab = a + (b - a) * tx;
    float cd = c + (d - c) * tx;
    return ab + (cd - ab) * tz;
}

static float fbm(float x, float z)
{
    float sum = 0.0f;
    float amp = 0.5f;
    float freq = 1.0f;
    float norm = 0.0f;
    int i;
    for (i = 0; i < 4; i++) {
        sum += amp * value_noise(x * freq, z * freq);
        norm += amp;
        amp *= 0.5f;
        freq *= 2.05f;
    }
    return sum / norm;
}

float world_river_x(float z)
{
    float phase = (float)(g_seed & 255u) * 0.025f;
    float amp = 46.0f + (float)(g_seed % 37u);
    return sinf(z * 0.0075f + phase) * amp
        + sinf(z * 0.0022f + phase * 0.3f) * 78.0f;
}

float world_height(float x, float z)
{
    float d = fabsf(x - world_river_x(z));
    /* Hills grow in over a long distance so low gear can crawl them. */
    float away = smoothstep(22.0f, 150.0f, d);
    float shore = smoothstep(5.0f, 16.0f, d);
    float ridge = fbm(x * 0.0034f, z * 0.0031f);
    float mountains = ridge * ridge * 18.0f;
    float rolls = (fbm(x * 0.012f, z * 0.012f) - 0.45f) * 5.5f;
    float valley = smoothstep(0.46f, 0.16f, fbm(x * 0.0052f + 23.0f, z * 0.0046f)) * 6.0f;
    float bumps = (fbm(x * 0.042f, z * 0.042f) - 0.5f) * 1.15f;
    float land = WATER_Y + 0.65f + (mountains + rolls - valley) * away
        + bumps * smoothstep(12.0f, 36.0f, d);
    if (land < WATER_Y + 0.2f) land = WATER_Y + 0.2f;
    {
        float bed = WATER_Y - 1.25f;
        float h = bed + (land - bed) * shore;
        float trail = 1.0f - smoothstep(0.0f, 3.2f, fabsf(d - 18.0f));
        if (d > 10.0f && h > WATER_Y + 0.3f) h -= trail * 0.22f;
        return h;
    }
}

void world_spawn(float* x, float* z)
{
    *z = 0.0f;
    *x = world_river_x(0.0f) + 16.0f;
}

static void color_at(float x, float z, float h, float slope, float* r, float* g, float* b)
{
    float d = fabsf(x - world_river_x(z));
    float n = hash2((int)floorf(x * 0.4f), (int)floorf(z * 0.4f));
    float rr, gg, bb;
    float trail;
    float light;

    if (h < WATER_Y + 0.35f) {
        rr = 0.73f; gg = 0.66f; bb = 0.40f;
    } else if (h > 14.5f) {
        rr = 0.86f; gg = 0.88f; bb = 0.90f;
    } else if (slope > 0.48f || h > 11.0f) {
        rr = 0.48f + n * 0.06f;
        gg = 0.44f + n * 0.04f;
        bb = 0.38f + n * 0.03f;
    } else if (h < 4.2f) {
        rr = 0.22f + n * 0.05f;
        gg = 0.40f + n * 0.08f;
        bb = 0.18f + n * 0.04f;
    } else {
        rr = 0.30f + n * 0.08f;
        gg = 0.48f + n * 0.14f;
        bb = 0.20f + n * 0.05f;
    }

    trail = 1.0f - smoothstep(0.0f, 2.8f, fabsf(d - 18.0f));
    if (h > WATER_Y + 0.45f && trail > 0.0f) {
        rr = rr + (0.62f - rr) * trail;
        gg = gg + (0.46f - gg) * trail;
        bb = bb + (0.26f - bb) * trail;
    }

    light = 0.68f + (1.0f - slope) * 0.32f;
    if (light < 0.55f) light = 0.55f;
    *r = rr * light;
    *g = gg * light;
    *b = bb * light;
}

static int slot_index(int cx, int cz)
{
    int sx = cx % SLOT_N;
    int sz = cz % SLOT_N;
    if (sx < 0) sx += SLOT_N;
    if (sz < 0) sz += SLOT_N;
    return sz * SLOT_N + sx;
}

static Chunk* slot_for(int cx, int cz)
{
    return &g_slots[slot_index(cx, cz)];
}

static void retire_vbo(Vtx* vbo)
{
    if (!vbo) return;
    if (g_retire_n < RETIRE_MAX) g_retire[g_retire_n++] = vbo;
    else linearFree(vbo);
}

void world_reclaim(void)
{
    int i;
    for (i = 0; i < g_retire_n; i++) linearFree(g_retire[i]);
    g_retire_n = 0;
}

static void free_chunk(Chunk* s)
{
    if (s->vbo) {
        retire_vbo(s->vbo);
        s->vbo = NULL;
    }
    if (s->ready) g_freed++;
    s->ready = 0;
    s->n_terrain = 0;
    s->n_water = 0;
    s->n_props = 0;
    s->tree_count = 0;
    s->has_cabin = 0;
    s->animal_count = 0;
}

static int job_has(int cx, int cz)
{
    int i;
    for (i = 0; i < g_job_count; i++) {
        if (g_jobs[i].cx == cx && g_jobs[i].cz == cz) return 1;
    }
    return 0;
}

static void enqueue(int cx, int cz)
{
    if (g_job_count >= JOB_MAX) return;
    if (job_has(cx, cz)) return;
    g_jobs[g_job_count].cx = cx;
    g_jobs[g_job_count].cz = cz;
    g_job_count++;
}

static int take_nearest(int pcx, int pcz, int* cx, int* cz)
{
    int i, best, best_d;
    if (g_job_count <= 0) return 0;
    best = 0;
    best_d = 1000000;
    for (i = 0; i < g_job_count; i++) {
        int d = abs(g_jobs[i].cx - pcx) + abs(g_jobs[i].cz - pcz);
        if (d < best_d) {
            best_d = d;
            best = i;
        }
    }
    *cx = g_jobs[best].cx;
    *cz = g_jobs[best].cz;
    g_jobs[best] = g_jobs[g_job_count - 1];
    g_job_count--;
    return 1;
}

static int add_tree(Vtx* v, int n, float x, float y, float z, float scale, float shade)
{
    float trunk_h = 1.35f * scale;
    float trunk_w = 0.16f * scale;
    float leaf_h = 2.15f * scale;
    float leaf_w = 1.05f * scale;
    float ly = y + trunk_h * 0.85f;
    float cr = 0.18f * shade;
    float cg = 0.38f + 0.08f * shade;
    float cb = 0.16f * shade;
    float lr = 0.22f * shade;
    float lg = 0.48f + 0.14f * shade;
    float lb = 0.20f * shade;

    n = mesh_quad(v, n, SCRATCH_MAX,
        x - trunk_w, y, z, x + trunk_w, y, z,
        x + trunk_w, y + trunk_h, z, x - trunk_w, y + trunk_h, z,
        cr, cg, cb, 1);
    n = mesh_quad(v, n, SCRATCH_MAX,
        x, y, z - trunk_w, x, y, z + trunk_w,
        x, y + trunk_h, z + trunk_w, x, y + trunk_h, z - trunk_w,
        cr, cg, cb, 1);
    n = mesh_quad(v, n, SCRATCH_MAX,
        x - leaf_w, ly, z, x + leaf_w, ly, z,
        x + leaf_w, ly + leaf_h, z, x - leaf_w, ly + leaf_h, z,
        lr, lg, lb, 1);
    n = mesh_quad(v, n, SCRATCH_MAX,
        x, ly, z - leaf_w, x, ly, z + leaf_w,
        x, ly + leaf_h, z + leaf_w, x, ly + leaf_h, z - leaf_w,
        lr * 0.92f, lg * 0.95f, lb, 1);
    return n;
}

static int add_cabin(Vtx* v, int n, float x, float z)
{
    float y = world_height(x, z);
    n = mesh_box(v, n, SCRATCH_MAX, x, y + 0.12f, z, 1.85f, 0.12f, 1.55f, 0.45f, 0.32f, 0.20f, 1);
    n = mesh_box(v, n, SCRATCH_MAX, x, y + 1.25f, z, 1.40f, 0.95f, 1.15f, 0.93f, 0.88f, 0.76f, 1);
    n = mesh_box(v, n, SCRATCH_MAX, x, y + 2.35f, z - 0.05f, 1.70f, 0.22f, 1.45f, 0.62f, 0.24f, 0.18f, 1);
    n = mesh_box(v, n, SCRATCH_MAX, x + 0.85f, y + 2.85f, z - 0.55f, 0.16f, 0.42f, 0.16f, 0.35f, 0.28f, 0.24f, 1);
    n = mesh_box(v, n, SCRATCH_MAX, x, y + 0.85f, z + 1.16f, 0.28f, 0.48f, 0.04f, 0.28f, 0.18f, 0.12f, 1);
    return n;
}

static int add_rock(Vtx* v, int n, float x, float y, float z, float scale, float tilt)
{
    float y0 = y + 0.02f;
    float y1 = y0 + 0.28f + 0.45f * scale;
    float ax = x + tilt;
    float az = z + tilt * 0.35f;
    float x0 = x - 0.42f * scale;
    float x1 = x + 0.55f * scale;
    float z0 = z - 0.38f * scale;
    float z1 = z + 0.48f * scale;
    float r = 0.42f + scale * 0.06f;
    float g = 0.40f;
    float b = 0.36f;
    n = mesh_tri(v, n, SCRATCH_MAX, x0, y0, z0, x1, y0, z0, ax, y1, az, r, g, b, 1);
    n = mesh_tri(v, n, SCRATCH_MAX, x1, y0, z0, x1, y0, z1, ax, y1, az, r * 0.86f, g * 0.86f, b * 0.86f, 1);
    n = mesh_tri(v, n, SCRATCH_MAX, x1, y0, z1, x0, y0, z1, ax, y1, az, r * 0.75f, g * 0.75f, b * 0.78f, 1);
    n = mesh_tri(v, n, SCRATCH_MAX, x0, y0, z1, x0, y0, z0, ax, y1, az, r * 0.92f, g * 0.90f, b * 0.88f, 1);
    return n;
}

static void place_cabin(Chunk* s, Vtx* v, int* n, float x, float z)
{
    if (s->has_cabin) return;
    if (*n + 36 * 5 >= SCRATCH_MAX) return;
    s->has_cabin = 1;
    s->cabin_x = x;
    s->cabin_z = z;
    *n = add_cabin(v, *n, x, z);
}

static void build_chunk(Chunk* s, int cx, int cz)
{
    float ox = (float)cx * CHUNK_WORLD;
    float oz = (float)cz * CHUNK_WORLD;
    int n = 0;
    int x, z, t;
    const int gn = CHUNK_N + 1;
    float hgt[CHUNK_N + 1][CHUNK_N + 1];

    if (s->vbo) {
        retire_vbo(s->vbo);
        s->vbo = NULL;
    }
    s->ready = 0;
    s->tree_count = 0;
    s->has_cabin = 0;
    s->animal_count = 0;

    for (z = 0; z < gn; z++) {
        for (x = 0; x < gn; x++) {
            hgt[z][x] = world_height(ox + (float)x * CHUNK_SCALE, oz + (float)z * CHUNK_SCALE);
        }
    }

    for (z = 0; z < CHUNK_N; z++) {
        for (x = 0; x < CHUNK_N; x++) {
            float x0 = ox + (float)x * CHUNK_SCALE;
            float z0 = oz + (float)z * CHUNK_SCALE;
            float x1 = x0 + CHUNK_SCALE;
            float z1 = z0 + CHUNK_SCALE;
            float h00 = hgt[z][x];
            float h10 = hgt[z][x + 1];
            float h01 = hgt[z + 1][x];
            float h11 = hgt[z + 1][x + 1];
            float slope = (fabsf(h10 - h00) + fabsf(h01 - h00) + fabsf(h11 - h10) + fabsf(h11 - h01))
                / (CHUNK_SCALE * 2.2f);
            if (slope > 1.0f) slope = 1.0f;
            {
                float r, g, b;
                color_at((x0 + x1) * 0.5f, (z0 + z1) * 0.5f, (h00 + h10 + h01 + h11) * 0.25f, slope, &r, &g, &b);
                n = mesh_tri(g_scratch, n, SCRATCH_MAX, x0, h00, z0, x1, h10, z0, x1, h11, z1, r, g, b, 1);
                n = mesh_tri(g_scratch, n, SCRATCH_MAX, x0, h00, z0, x1, h11, z1, x0, h01, z1, r * 0.96f, g * 0.96f, b * 0.96f, 1);
            }
        }
    }

    /* Short walls under each edge hide cracks between chunks. */
    for (z = 0; z < CHUNK_N; z++) {
        float z0 = oz + (float)z * CHUNK_SCALE;
        float z1 = z0 + CHUNK_SCALE;
        float h0, h1;
        h0 = hgt[z][0];
        h1 = hgt[z + 1][0];
        n = mesh_quad(g_scratch, n, SCRATCH_MAX, ox, h0, z0, ox, h1, z1, ox, h1 - 1.8f, z1, ox, h0 - 1.8f, z0, 0.20f, 0.28f, 0.14f, 1);
        h0 = hgt[z][CHUNK_N];
        h1 = hgt[z + 1][CHUNK_N];
        n = mesh_quad(g_scratch, n, SCRATCH_MAX, ox + CHUNK_WORLD, h0, z0, ox + CHUNK_WORLD, h1, z1, ox + CHUNK_WORLD, h1 - 1.8f, z1, ox + CHUNK_WORLD, h0 - 1.8f, z0, 0.20f, 0.28f, 0.14f, 1);
    }
    for (x = 0; x < CHUNK_N; x++) {
        float x0 = ox + (float)x * CHUNK_SCALE;
        float x1 = x0 + CHUNK_SCALE;
        float h0, h1;
        h0 = hgt[0][x];
        h1 = hgt[0][x + 1];
        n = mesh_quad(g_scratch, n, SCRATCH_MAX, x0, h0, oz, x1, h1, oz, x1, h1 - 1.8f, oz, x0, h0 - 1.8f, oz, 0.20f, 0.28f, 0.14f, 1);
        h0 = hgt[CHUNK_N][x];
        h1 = hgt[CHUNK_N][x + 1];
        n = mesh_quad(g_scratch, n, SCRATCH_MAX, x0, h0, oz + CHUNK_WORLD, x1, h1, oz + CHUNK_WORLD, x1, h1 - 1.8f, oz + CHUNK_WORLD, x0, h0 - 1.8f, oz + CHUNK_WORLD, 0.20f, 0.28f, 0.14f, 1);
    }
    s->n_terrain = n;

    /* Small water cells only where the whole cell is under the surface.
       One big quad across a chunk clips into huge flickering triangles. */
    for (z = 0; z < CHUNK_N; z++) {
        for (x = 0; x < CHUNK_N; x++) {
            float h00 = hgt[z][x];
            float h10 = hgt[z][x + 1];
            float h01 = hgt[z + 1][x];
            float h11 = hgt[z + 1][x + 1];
            float top = h00;
            if (h10 > top) top = h10;
            if (h01 > top) top = h01;
            if (h11 > top) top = h11;
            if (top < WATER_Y + 0.02f) {
                float x0 = ox + (float)x * CHUNK_SCALE;
                float z0 = oz + (float)z * CHUNK_SCALE;
                n = mesh_quad(g_scratch, n, SCRATCH_MAX,
                    x0, WATER_Y, z0,
                    x0 + CHUNK_SCALE, WATER_Y, z0,
                    x0 + CHUNK_SCALE, WATER_Y, z0 + CHUNK_SCALE,
                    x0, WATER_Y, z0 + CHUNK_SCALE,
                    0.30f, 0.52f, 0.66f, 1);
            }
        }
    }
    s->n_water = n - s->n_terrain;

    for (t = 0; t < 10 && s->tree_count < TREE_MAX; t++) {
        u32 hsh = mix_hash(cx, cz, t + 3);
        float lx = (float)(hsh & 1023u) / 1023.0f * (CHUNK_WORLD - 2.0f) + 1.0f;
        float lz = (float)((hsh >> 10) & 1023u) / 1023.0f * (CHUNK_WORLD - 2.0f) + 1.0f;
        float wx = ox + lx;
        float wz = oz + lz;
        float y = world_height(wx, wz);
        float dist = fabsf(wx - world_river_x(wz));
        float scale;
        if (y < WATER_Y + 0.9f || y > 12.2f) continue;
        if (dist < 20.0f) continue;
        if ((hsh % 5u) == 0u) continue;
        scale = 0.85f + (float)(hsh & 255u) / 255.0f * 0.55f;
        s->tree_x[s->tree_count] = wx;
        s->tree_z[s->tree_count] = wz;
        s->tree_count++;
        n = add_tree(g_scratch, n, wx, y, wz, scale, 0.75f + (float)((hsh >> 8) & 127u) / 200.0f);
    }

    {
        int rocks = 0;
        for (t = 0; t < 9 && rocks < 5; t++) {
            u32 hsh = mix_hash(cx, cz, 40 + t);
            float lx = (float)(hsh & 1023u) / 1023.0f * (CHUNK_WORLD - 2.0f) + 1.0f;
            float lz = (float)((hsh >> 10) & 1023u) / 1023.0f * (CHUNK_WORLD - 2.0f) + 1.0f;
            float wx = ox + lx;
            float wz = oz + lz;
            float y = world_height(wx, wz);
            float dist = fabsf(wx - world_river_x(wz));
            float slope = fabsf(world_height(wx + 1.5f, wz) - y) + fabsf(world_height(wx, wz + 1.5f) - y);
            if (y < WATER_Y + 0.5f) continue;
            if (dist > 12.0f && dist < 24.0f) continue;
            if (slope < 0.25f && (hsh % 3u) != 0u) continue;
            n = add_rock(g_scratch, n, wx, y, wz, 0.55f + (float)(hsh & 127u) / 90.0f, ((hsh & 1u) ? 0.12f : -0.10f));
            rocks++;
        }
    }

    for (t = 0; t < 8 && s->animal_count < ANIMAL_MAX; t++) {
        u32 hsh = mix_hash(cx, cz, 70 + t);
        float lx = (float)(hsh & 1023u) / 1023.0f * (CHUNK_WORLD - 4.0f) + 2.0f;
        float lz = (float)((hsh >> 10) & 1023u) / 1023.0f * (CHUNK_WORLD - 4.0f) + 2.0f;
        float wx = ox + lx;
        float wz = oz + lz;
        float y = world_height(wx, wz);
        float dist = fabsf(wx - world_river_x(wz));
        Animal* a;
        if (y < WATER_Y + 0.7f || y > 15.0f) continue;
        if (dist < 16.0f) continue;
        if ((hsh % 4u) == 0u) continue;
        a = &s->animals[s->animal_count++];
        a->x = wx;
        a->z = wz;
        a->phase = (float)(hsh & 255u) / 40.0f;
        {
            u32 roll = (hsh >> 16) % 5u;
            if (roll <= 2u) a->kind = 0;
            else if (roll == 3u) a->kind = 1;
            else a->kind = 2;
        }
    }

    if (g_home_x >= ox && g_home_x < ox + CHUNK_WORLD && g_home_z >= oz && g_home_z < oz + CHUNK_WORLD)
        place_cabin(s, g_scratch, &n, g_home_x, g_home_z);

    {
        u32 hsh = mix_hash(cx, cz, 99);
        if ((hsh % 8u) == 2u) {
            float lx = 6.0f + (float)(hsh & 255u) / 255.0f * (CHUNK_WORLD - 12.0f);
            float lz = 6.0f + (float)((hsh >> 8) & 255u) / 255.0f * (CHUNK_WORLD - 12.0f);
            float wx = ox + lx;
            float wz = oz + lz;
            float y = world_height(wx, wz);
            float dist = fabsf(wx - world_river_x(wz));
            if (y > WATER_Y + 0.8f && y < 11.0f && dist > 18.0f && dist < 42.0f)
                place_cabin(s, g_scratch, &n, wx, wz);
        }
    }

    s->n_props = n - s->n_terrain - s->n_water;
    if (n <= 0) return;

    s->vbo = (Vtx*)linearAlloc((size_t)n * sizeof(Vtx));
    if (!s->vbo) return;
    memcpy(s->vbo, g_scratch, (size_t)n * sizeof(Vtx));
    s->cx = cx;
    s->cz = cz;
    s->ready = 1;
}

static int in_window(int cx, int cz, int pcx, int pcz)
{
    return abs(cx - pcx) <= g_radius && abs(cz - pcz) <= g_radius;
}

void world_init(u32 seed, int is_new)
{
    g_seed = seed ? seed : 1u;
    g_new = is_new;
    g_radius = is_new ? 3 : 2;
    g_job_count = 0;
    g_freed = 0;
    g_has_player = 0;
    g_cabin_count = 0;
    memset(g_slots, 0, sizeof(g_slots));
    world_spawn(&g_home_x, &g_home_z);
    g_home_z = 22.0f;
    g_home_x = world_river_x(g_home_z) + 16.0f;
    world_remember_cabin(g_home_x, g_home_z);
}

void world_warm(float x, float z)
{
    int i;
    for (i = 0; i < 30; i++) {
        world_update(x, z);
        if (g_job_count == 0) break;
    }
}

void world_home(float* x, float* z)
{
    *x = g_home_x;
    *z = g_home_z;
}

void world_free(void)
{
    int i;
    for (i = 0; i < SLOT_N * SLOT_N; i++) free_chunk(&g_slots[i]);
    world_reclaim();
    if (g_life_vbo) {
        linearFree(g_life_vbo);
        g_life_vbo = NULL;
    }
    g_freed = 0;
    g_job_count = 0;
}

void world_update(float x, float z)
{
    int pcx = (int)floorf(x / CHUNK_WORLD);
    int pcz = (int)floorf(z / CHUNK_WORLD);
    int i, dx, dz, built;
    int budget;

    g_pcx = pcx;
    g_pcz = pcz;
    g_px = x;
    g_pz = z;
    g_has_player = 1;

    for (i = 0; i < SLOT_N * SLOT_N; i++) {
        Chunk* s = &g_slots[i];
        if (!s->ready) continue;
        if (!in_window(s->cx, s->cz, pcx, pcz)) free_chunk(s);
    }

    i = 0;
    while (i < g_job_count) {
        if (!in_window(g_jobs[i].cx, g_jobs[i].cz, pcx, pcz)) {
            g_jobs[i] = g_jobs[g_job_count - 1];
            g_job_count--;
        } else {
            i++;
        }
    }

    for (dz = -g_radius; dz <= g_radius; dz++) {
        for (dx = -g_radius; dx <= g_radius; dx++) {
            int cx = pcx + dx;
            int cz = pcz + dz;
            Chunk* s = slot_for(cx, cz);
            if (!(s->ready && s->cx == cx && s->cz == cz)) enqueue(cx, cz);
        }
    }

    budget = (g_job_count > 14) ? (g_new ? 3 : 2) : (g_new ? 2 : 1);
    built = 0;
    while (built < budget && g_job_count > 0) {
        int cx, cz;
        Chunk* s;
        if (!take_nearest(pcx, pcz, &cx, &cz)) break;
        if (!in_window(cx, cz, pcx, pcz)) continue;
        s = slot_for(cx, cz);
        if (s->ready && s->cx == cx && s->cz == cz) continue;
        if (s->ready) free_chunk(s);
        build_chunk(s, cx, cz);
        built++;
    }
}

static void bind_and_draw(Chunk* s, int first, int count)
{
    C3D_BufInfo* buf;
    if (count <= 0 || !s->vbo) return;
    buf = C3D_GetBufInfo();
    BufInfo_Init(buf);
    BufInfo_Add(buf, s->vbo, sizeof(Vtx), 2, 0x10);
    C3D_DrawArrays(GPU_TRIANGLES, first, count);
}

static void animal_world(const Animal* a, float time, float* x, float* y, float* z)
{
    float span = (a->kind == 2) ? 2.6f : 0.65f;
    float wander = sinf(time * 0.45f + a->phase) * span;
    *x = a->x + cosf(a->phase) * wander;
    *z = a->z + sinf(a->phase) * wander;
    *y = world_height(*x, *z);
    if (a->kind == 2) *y += 4.4f + sinf(time * 2.1f + a->phase) * 0.7f;
    else if (a->kind == 1) *y += fabsf(sinf(time * 3.2f + a->phase)) * 0.18f;
}

static void draw_dyn(Vtx* v, int n)
{
    C3D_BufInfo* buf;
    if (n <= 0) return;
    buf = C3D_GetBufInfo();
    BufInfo_Init(buf);
    BufInfo_Add(buf, v, sizeof(Vtx), 2, 0x10);
    C3D_DrawArrays(GPU_TRIANGLES, 0, n);
}

static int life_vert(Vtx* v, int n, float x, float y, float z, float r, float g, float b)
{
    return mesh_vert(v, n, 420, x, y, z, r, g, b, 1.0f);
}

static int life_box(Vtx* v, int n, float yaw, float ox, float oy, float oz,
    float cx, float cy, float cz, float hx, float hy, float hz,
    float r, float g, float b)
{
    Vtx local[36];
    int count = mesh_box(local, 0, 36, cx, cy, cz, hx, hy, hz, r, g, b, 1.0f);
    float cyaw = cosf(yaw);
    float syaw = sinf(yaw);
    int i;
    for (i = 0; i < count; i++) {
        float x = local[i].x;
        float z = local[i].z;
        n = life_vert(v, n, ox + x * cyaw + z * syaw, oy + local[i].y, oz - x * syaw + z * cyaw, r, g, b);
    }
    return n;
}

static int build_animal(Vtx* v, const Animal* a, float time)
{
    float x, y, z;
    float face = a->phase + time * 0.2f;
    animal_world(a, time, &x, &y, &z);
    if (a->kind == 2) {
        float wing = sinf(time * 6.0f + a->phase) * 0.55f;
        int n = 0;
        n = life_box(v, n, face, x, y, z, 0.0f, 0.0f, 0.0f, 0.10f, 0.08f, 0.22f, 0.55f, 0.50f, 0.46f);
        n = mesh_quad(v, n, 420,
            x, y, z, x + cosf(face) * 0.7f, y + wing, z - sinf(face) * 0.7f,
            x + cosf(face) * 0.7f, y + wing * 0.2f, z - sinf(face) * 0.7f, x, y + 0.02f, z,
            0.72f, 0.70f, 0.64f, 1);
        n = mesh_quad(v, n, 420,
            x, y, z, x - cosf(face) * 0.7f, y + wing, z + sinf(face) * 0.7f,
            x - cosf(face) * 0.7f, y + wing * 0.2f, z + sinf(face) * 0.7f, x, y + 0.02f, z,
            0.62f, 0.60f, 0.55f, 1);
        return n;
    }
    if (a->kind == 1) {
        int n = 0;
        n = life_box(v, n, face, x, y, z, 0.0f, 0.28f, 0.0f, 0.16f, 0.12f, 0.22f, 0.62f, 0.58f, 0.50f);
        n = life_box(v, n, face, x, y, z, 0.0f, 0.46f, 0.20f, 0.08f, 0.08f, 0.10f, 0.70f, 0.66f, 0.58f);
        n = life_box(v, n, face, x, y, z, -0.05f, 0.62f, 0.18f, 0.03f, 0.12f, 0.03f, 0.75f, 0.70f, 0.62f);
        n = life_box(v, n, face, x, y, z, 0.05f, 0.62f, 0.18f, 0.03f, 0.12f, 0.03f, 0.75f, 0.70f, 0.62f);
        return n;
    }
    {
        int n = 0;
        n = life_box(v, n, face, x, y, z, 0.0f, 0.72f, 0.0f, 0.18f, 0.22f, 0.40f, 0.45f, 0.30f, 0.18f);
        n = life_box(v, n, face, x, y, z, 0.0f, 1.05f, 0.42f, 0.10f, 0.12f, 0.16f, 0.52f, 0.36f, 0.22f);
        n = life_box(v, n, face, x, y, z, -0.10f, 0.32f, 0.22f, 0.04f, 0.16f, 0.04f, 0.30f, 0.20f, 0.12f);
        n = life_box(v, n, face, x, y, z, 0.10f, 0.32f, 0.22f, 0.04f, 0.16f, 0.04f, 0.30f, 0.20f, 0.12f);
        n = life_box(v, n, face, x, y, z, -0.10f, 0.32f, -0.22f, 0.04f, 0.16f, 0.04f, 0.30f, 0.20f, 0.12f);
        n = life_box(v, n, face, x, y, z, 0.10f, 0.32f, -0.22f, 0.04f, 0.16f, 0.04f, 0.30f, 0.20f, 0.12f);
        return n;
    }
}

void world_draw_life(float time)
{
    static Vtx scratch[420];
    int slot_i[8], anim_i[8];
    float near_d[8];
    int nnear = 0;
    int slot, i, k;
    if (!g_has_player) return;
    if (!g_life_vbo) g_life_vbo = (Vtx*)linearAlloc(sizeof(scratch));
    if (!g_life_vbo) return;

    for (slot = 0; slot < SLOT_N * SLOT_N; slot++) {
        Chunk* s = &g_slots[slot];
        if (!s->ready) continue;
        for (i = 0; i < s->animal_count; i++) {
            float x, y, z, dx, dz, d2;
            int place;
            animal_world(&s->animals[i], time, &x, &y, &z);
            (void)y;
            dx = x - g_px;
            dz = z - g_pz;
            d2 = dx * dx + dz * dz;
            if (d2 > 36.0f * 36.0f) continue;
            place = nnear;
            if (nnear == 8 && d2 >= near_d[7]) continue;
            if (nnear < 8) nnear++;
            else place = 7;
            while (place > 0 && d2 < near_d[place - 1]) {
                near_d[place] = near_d[place - 1];
                slot_i[place] = slot_i[place - 1];
                anim_i[place] = anim_i[place - 1];
                place--;
            }
            near_d[place] = d2;
            slot_i[place] = slot;
            anim_i[place] = i;
        }
    }

    for (k = 0; k < nnear; k++) {
        Chunk* s = &g_slots[slot_i[k]];
        int n = build_animal(scratch, &s->animals[anim_i[k]], time);
        if (n <= 0) continue;
        memcpy(g_life_vbo, scratch, (size_t)n * sizeof(Vtx));
        draw_dyn(g_life_vbo, n);
    }
}

const char* world_animal_name(int kind)
{
    if (kind == 1) return "rabbit";
    if (kind == 2) return "bird";
    return "deer";
}

int world_spot_animal(float cx, float cy, float cz, float fx, float fy, float fz, float time, int* kind)
{
    float flen = sqrtf(fx * fx + fy * fy + fz * fz);
    float best = 0.86f;
    int hit = 0;
    int slot, i;
    if (flen < 0.001f) return 0;
    fx /= flen;
    fy /= flen;
    fz /= flen;
    for (slot = 0; slot < SLOT_N * SLOT_N; slot++) {
        Chunk* s = &g_slots[slot];
        if (!s->ready) continue;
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

void world_draw(int pass)
{
    int i;
    for (i = 0; i < SLOT_N * SLOT_N; i++) {
        Chunk* s = &g_slots[i];
        if (!s->ready || !s->vbo) continue;
        if (pass == 0) bind_and_draw(s, 0, s->n_terrain);
        else if (pass == 1) bind_and_draw(s, s->n_terrain, s->n_water);
        else bind_and_draw(s, s->n_terrain + s->n_water, s->n_props);
    }
}

int world_nearest_tree(float x, float z, float max_dist, float* out_x, float* out_z)
{
    int i, t;
    float best = max_dist;
    int hit = 0;
    for (i = 0; i < SLOT_N * SLOT_N; i++) {
        Chunk* s = &g_slots[i];
        if (!s->ready) continue;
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

int world_touch_cabin(float x, float z, float max_dist, float* out_x, float* out_z)
{
    int i;
    float best = max_dist;
    int hit = 0;
    for (i = 0; i < SLOT_N * SLOT_N; i++) {
        Chunk* s = &g_slots[i];
        float dx, dz, d;
        if (!s->ready || !s->has_cabin) continue;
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

int world_cabin_count(void)
{
    return g_cabin_count;
}

void world_cabin_at(int index, float* x, float* z)
{
    if (index < 0 || index >= g_cabin_count) {
        *x = 0;
        *z = 0;
        return;
    }
    *x = g_cabins[index].x;
    *z = g_cabins[index].z;
}

void world_set_cabins(const float* xs, const float* zs, int count)
{
    int i;
    if (count > MAX_CABINS) count = MAX_CABINS;
    if (count < 0) count = 0;
    g_cabin_count = count;
    for (i = 0; i < count; i++) {
        g_cabins[i].x = xs[i];
        g_cabins[i].z = zs[i];
    }
}

void world_remember_cabin(float x, float z)
{
    int i;
    if (g_cabin_count >= MAX_CABINS) return;
    for (i = 0; i < g_cabin_count; i++) {
        if (fabsf(g_cabins[i].x - x) < 2.0f && fabsf(g_cabins[i].z - z) < 2.0f) return;
    }
    g_cabins[g_cabin_count].x = x;
    g_cabins[g_cabin_count].z = z;
    g_cabin_count++;
}

int world_chunk_state(int cx, int cz)
{
    Chunk* s;
    if (!g_has_player || !in_window(cx, cz, g_pcx, g_pcz)) return 0;
    s = slot_for(cx, cz);
    if (s->ready && s->cx == cx && s->cz == cz) return 2;
    if (job_has(cx, cz)) return 1;
    return 0;
}

int world_ready_count(void)
{
    int i, n = 0;
    for (i = 0; i < SLOT_N * SLOT_N; i++) if (g_slots[i].ready) n++;
    return n;
}

int world_pending(void)
{
    return g_job_count;
}

int world_radius(void)
{
    return g_radius;
}

u32 world_freed(void)
{
    return g_freed;
}

u32 world_seed(void)
{
    return g_seed;
}
