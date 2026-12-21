#include "formation.h"
#include "massif.h"
#include "fractures.h"
#include "naos.h"
#include <stdlib.h>
#include <string.h>
#ifdef __3DS__
#include <3ds.h>
#else
#define linearAlloc malloc
#define linearFree free
#endif

/* Large outcrops can straddle several 15 m tiles. Keep one bed and one
 * physical shell each, independent of terrain LOD and order of discovery. */
enum { BLOCKS = 184, CAP = 24000 };
static Shape blocks[BLOCKS];
static uint8_t close_ids[BLOCKS], detail[BLOCKS];
static int count, nearby, n;
static uint32_t seed;
static float last_x, last_z, ox, oz;
static Vtx *mesh;
static int first_face, end_face;
int formation_faces(const Vtx **vertices) {
    *vertices = mesh ? mesh + first_face : NULL;
    return mesh ? end_face - first_face : 0;
}

void formations_init(uint32_t key) {
    seed = key;
    memset(blocks, 0, sizeof blocks);
    mesh = linearAlloc(CAP * sizeof *mesh);
    first_face = end_face = 0;
    last_x = 1e18f;
    n = nearby = count = 0;
}
void formations_free(void) {
    if (mesh) linearFree(mesh);
    mesh = NULL;
    nearby = n = count = 0;
}
int formations_mesh(const Vtx **vertices) {
    *vertices = mesh;
    return n;
}
static float range2(float x, float z) {
    float dx = x - last_x, dz = z - last_z;
    return dx * dx + dz * dz;
}
static uint32_t step(uint32_t *state) {
    *state = *state * 1664525u + 1013904223u;
    return *state;
}
static void seated_stone(float x, float z, float rx, float rz, float h, uint32_t key, int style,
                         float bed_x) {
    float d = range2(x, z);
    if (world_cut_clear(x, z, fmaxf(rx, rz) + 1)) return;
    if (d > 270 * 270 || (d > 120 * 120 && h < 1.7f) || count >= BLOCKS) return;
    /* Preserve the expensive bedding samples on a streaming refresh.
     * Swap reused entries to the front, discard old entries at the end. */
    int i = count++;
    for (int j = i; j < BLOCKS; ++j) {
        const Massif *m = &blocks[j].m;
        if (m->key == key && m->x == x && m->z == z && m->h == h && m->style == style && m->rx == rx &&
            m->rz == rz) {
            if (i != j) {
                Shape tmp = blocks[i];
                blocks[i] = blocks[j];
                blocks[j] = tmp;
            }
            goto ready;
        }
    }
    massif_form(blocks + i, (Massif){x, z, world_height(bed_x, z), rx, rz, h, key, style});
    if (x != bed_x) {
        /* On a falling shoulder the 1.5 m terrain triangles cut below
         * the analytical crest. Extend only the buried foot, scaling the
         * allowance with the local drop. The riding lip stays in place. */
        Shape *s = blocks + i;
        float fall = 0;
        for (int j = 0; j < 8; ++j)
            fall = fmaxf(fall, s->m.base - s->p[j].y);
        float burial = fminf(2.4f, .50f * fall);
        for (int j = 0; j < 8; ++j)
            s->p[j].y -= burial;
    }
ready:
    if (d < 80 * 80) close_ids[nearby++] = i;
    detail[i] = d < 52 * 52 ? 0 : d < 112 * 112 ? 1 : 2;
}
static void stone(float x, float z, float rx, float rz, float h, uint32_t key, int style) {
    seated_stone(x, z, rx, rz, h, key, style, x);
}

static void marble(Precinct p) {
    uint32_t k = p.key;
    float s = (p.key & 1) ? 1 : -1;
    if (p.band % 3 == 0) {
        /* Joint-bounded fins. Each wall steps back at a different rate.
         * The middle spine divides the ledge from the steep outer chute. */
        for (int i = 0; i < 12; i++) {
            float v = 13 + i * 10.f;
            float x = world_gate_line(p, v);
            float split = fminf(1, fmaxf(0, fminf((v - 26) / 18, (112 - v) / 20)));
            for (int side = -1; side <= 1; side += 2) {
                unsigned q = step(&k) >> 16;
                float dir = side * s;
                float r = 5 + (q & 7) * .72f;
                float curb = side < 0 ? split * 17 : 0;
                // Retreat at the outside of a bend, including the leading
                // corner of a block on the downhill side.
                float run = fmaxf(0, dir * (world_gate_line(p, v - 4) - x));
                float base = x + dir * (5.55f + curb + run);
                if (i == 0 && dir > 0) continue;
                stone(base + dir * r, p.z + v, r, 6 + (q >> 4 & 3), 6 + (q >> 6 & 7), k, 1);
                if ((i + side) % 3 != 0)
                    stone(base + dir * (r + 10), p.z + v - 4, 11, 10 + (q >> 12 & 3), 14 + (q >> 9 & 15),
                          step(&k), 1);
                // Broken toe of the wall, separated from the main joint.
                stone(base + dir * .6f, p.z + v - 2, 2.4f + (q >> 8 & 3) * .26f, 3.9f,
                      1.6f + (q >> 3 & 7) * .56f, step(&k), 1);
            }
            if (i >= 4 && i <= 7) {
                /* The two lines curve together. Trim both ends of the
                 * divider to leave room for the outer front wheel on
                 * either line, even at the broadest buried corner. */
                float run = fmaxf(fabsf(world_gate_line(p, v - 6) - x),
                                  fabsf(world_gate_line(p, v + 6) - x));
                stone(x - s * 8.5f, p.z + v, fminf(4.25f, 4.9f - run), 6, 6 + (k >> 29), k, 1);
            }
            float edge = (i % 2 ? -1 : 1);
            // Off-camber traversable sheets, one shoulder under the axle.
            step(&k);
            stone(x + edge * (i % 3 ? 2.1f : 1), p.z + v + 2, 3.5f, 3.8f, .43f + .07f * (k >> 29), k, 1);
        }
        for (int i = 0; i < 6; i++) {
            float u = 11 + (i % 3) * 12;
            if (i < 3) stone(p.x + u, p.z - 12, 7, 7, 5 + (k >> 29), k, 1);
            step(&k);
            stone(p.x + u, p.z + ((i < 3) ? -1 : 1) * 8, 5, 3.3f, 1.8f + (k >> 30), k, 2);
            stone(p.x + 126 + (i % 3) * 10, p.z + ((i < 3) ? -1 : 1) * 12, 6.5f, 7, 4 + (k >> 29), k, 2);
        }
        stone(p.x + 28, p.z + 1, 4, 3, .64f, k, 2);
        stone(p.x + 16, p.z - 1, 4, 3, .72f, step(&k), 2);
    }
    // A broken rim silhouettes the opening. Leave the centre and side
    // exits open, including the short east approach on isolated courts.
    for (int i = 0; i < 10; i++) {
        float side = i & 1 ? 1 : -1;
        float v = (i / 2 - 2) * 13;
        if (fabsf(v) < 6) continue;
        unsigned q = step(&k) >> 16;
        stone(p.x + side * (29 + (q & 3)), precinct_z(p) + v, 8, 7, 5 + (q >> 4 & 7), k,
              p.band % 3 ? 0 : 1);
    }
}

static void garden_walls(int line, int district) {
    uint32_t k = seed + 3491u * line + 310409u * district;
    int pieces = line == CRAWL_PRIMER ? 6 : 10;
    for (int i = 0; i < pieces; i++) {
        float x, z;
        world_crawl_line(line, district, (i + .5f) / pieces, &x, &z);
        for (int side = -1; side <= 1; side += 2) {
            unsigned q = step(&k) >> 16;
            float r = 5.5f + .69f * (q & 7);
            bool across = line == CRAWL_GRANITE;
            float dx = across ? 0 : side, dz = across ? side : 0;
            float gap = 8.7f;
            if (across && side < 0) r = fminf(r, 5.5f);
            if (line == CRAWL_MESA) {
                for (int j = -6; j <= 6; j += 3)
                    gap = fmaxf(
                        gap,
                        8.7f + side * (world_mesa_x(district, z + j - 528 - 2400.f * district) - x));
            }
            if ((q & 16) && side > 0) continue;
            if (line == CRAWL_PRIMER && (z > 83 || (i < 2 && side > 0))) continue;
            float a = x + (r + gap) * dx, b = z + (r + gap) * dz;
            int style = line == CRAWL_MESA ? 1 : 0;
            if (world_reserved(a, b)) continue;
            if (across) {
                bool clear = true;
                for (int j = -12; j <= 12; j += 3)
                    if (fabsf(nearest_trail(a, b + j).x - a) < 14) clear = false;
                if (!clear) continue;
            }
            stone(a, b, across ? 6 : r, across ? r : 6, 7 + (q >> 6 & 15), k, style);
            stone(x + dx * (gap + 1) + 3 * dz, z + dz * (gap + 1) + 3 * dx, across ? 5 : 3.7f,
                  across ? 3.7f : 5, 1.7f + (q >> 12 & 3), step(&k), style);
        }
    }
}

/* A broken tongue of bedrock on the inside of a bend. Fit the whole
 * group between the two roads before placing either end. The outlying
 * slab overlaps the tower so its lower rim is visible from the lane. */
static void roadside(int cell) {
    uint32_t k = seed ^ (uint32_t)cell * 0xdcb34b29u;
    float z = cell * 390.f + 95 + step(&k) % 149;
    if (fabsf(z - last_z) > 285 || fabsf(z - world_ford_z(z)) < 38) return;
    float east = world_trail(z).x, west = world_pass(z).x;
    if (east - west < 100) return;
    for (int i = -21; i <= 21; i += 3) {
        west = fmaxf(west, world_pass(z + i).x);
        east = fminf(east, world_trail(z + i).x);
    }
    if (east - west < 95) return;
    for (int dir = -1; dir <= 1; dir += 2) {
        uint32_t key = step(&k);
        unsigned q = key >> 8;
        float x = (dir > 0 ? west : east) + dir * (13.f + (q & 3));
        if (fabsf(last_x - x) > 305 || world_reserved(x + 12 * dir, z)) continue;
        /* Leave the hanging ice lake free for crossing and drifting. */
        if (dir > 0 && biome_world() == BIOME_FROST && fabsf(remainderf(z - 1508, 3600)) < 288)
            continue;
        float sign = q & 8 ? -1 : 1;
        stone(x + dir * 15, z, 11, 12, 14 + (q >> 4 & 15), key, 1);
        stone(x + dir * 7, z + sign * 10, 7, 9, 7 + (q >> 8 & 7), step(&key), 0);
        stone(x + dir * 19, z - sign * 12, 12, 9, 10 + (q >> 11 & 15), step(&key), 1);
        stone(x + dir * 4, z - sign * 5, 5, 8, 2 + (q >> 15 & 3), step(&key), 0);
    }
}

/* Fractures along the two upper traverses. Build outwards from the
 * drivable edge using the worst bend over the whole block footprint.
 * The inner face can tower over the lane, the downhill one drops into
 * smaller scattered steps, with clear sight lines between clusters. */
static void buttress(int cell, bool outer) {
    uint32_t key = seed ^ (uint32_t)cell * 0x2c1b3c6du ^ (outer ? 0x3e21ffu : 0x8dd633u);
    unsigned q = step(&key) >> 6;
    float z = cell * 60.f + 14 + (q & 31);
    float phase = fabsf(remainderf(z - 1508, 3600));
    if (biome_world() >= 0 && (phase < 310 ||
                               fabsf(phase - 745) < 94)) return;
    if (phase > (outer ? 625 : 965) || (phase > 190 && phase < 602)) return;
    float x = outer ? world_spur(z).x : world_pass(z).x;
    if (range2(x, z) > 240 * 240) return;
    float side = ((q >> 6) & 3) == 0 ? 1 : -1;
    if (!outer && phase < 300 && biome_world() == BIOME_FROST) side = -1;
    if (biome_world() >= 0 && ((outer && side > 0) || (!outer && side < 0))) return;
    float offset = 0;
    for (int j = -11; j <= 11; j += 2) {
        float u = (outer ? world_spur(z + j) : world_pass(z + j)).x;
        offset = fmaxf(offset, side * (u - x));
    }
    float flank = x + side * offset;
    float reach = flank + side * 10.6f;
    if (world_reserved(reach, z) || fabsf(world_trail(z).x - reach) < 32 ||
        fabsf((outer ? world_pass(z) : world_spur(z)).x - reach) < 34) return;
    float h = side < 0 ? 8 + (q >> 9 & 15) : 1.4f + .23f * (q >> 13 & 7);
    seated_stone(reach, z, 6.2f, 8.7f, h, key, 1, x);
    seated_stone(flank + side * 5.6f, z - 6, 3.3f, 4.5f, .65f + .22f * (q >> 17 & 7),
                 step(&key), 0, (outer ? world_spur(z - 6) : world_pass(z - 6)).x);
    if (side < 0)
        stone(reach - 8, z + 6, 9, 9, h * .82f, step(&key), (q >> 18) & 1);
}

/* Leave a clear tyre line over the rim. Each joint starts with a low
 * inclined sheet, then breaks into larger blocks away from the line.
 * On the knife edge the outer wall has dropped away into the basin. */
static void rim_fingers(int basin) {
    float base = RIM_START + RIM_REPEAT * basin;
    uint32_t k = seed ^ (uint32_t)basin * 0x37b3a037u;
    for (int i = 0; i < 12; ++i) {
        uint32_t key = step(&k);
        unsigned q = key >> 8;
        float v = 174 + 42 * i + (q & 15), z = base + v;
        if (fabsf(z - last_z) > 278 || fabsf(z - world_ford_z(z)) < 28) continue;
        float side = (i ^ (q >> 4)) & 1 ? 1 : -1;
        float x = world_rim_x(z);
        if (fabsf(x - last_x) > 300 || x - world_trail(z).x < 23) continue;
        /* Bed the top against the ridge itself. The foot still probes
         * the actual slope, which may fall 20 m under the far corner. */
        float front = 0, back = 0;
        for (int j = -8; j <= 8; j += 2) {
            float bend = side * (world_rim_x(z + j) - x);
            if (j <= 2) front = fmaxf(front, bend);
            if (j >= -2) back = fmaxf(back, bend);
        }
        seated_stone(x + side * (3.9f + front), z - 3, 2.3f, 4.6f, .46f + (q >> 5 & 7) * .065f,
                     key, 0, world_rim_x(z - 3));
        seated_stone(x + side * (5.7f + back), z + 2, 2.8f, 4, 1.25f + (q >> 8 & 7) * .27f,
                     step(&key), 1, world_rim_x(z + 2));
        if (fabsf(v - 390) < 76) continue;
        float a = x + side * (10 + fmaxf(front, back));
        if (world_reserved(a, z) || a - world_trail(z).x < 17) continue;
        stone(a, z, 5.5f, 8, 7 + (q >> 12 & 7), step(&key), 1);
    }
}

static void block(float x, float y, float z, float a, float b, float c, float f) {
    n = mesh_box(mesh, n, CAP, x, y, z, a, b, c, f, .85f * f, .64f * f, 1);
}

/* A 72 m causeway. The arch intrados is shared by both faces. At
 * distance omit the cornices and merge the coping into the deck. */
static void crossing(Precinct p, bool close) {
    float z = p.z, x = p.x + 44, w = GATE_HALF;
    int world = biome_world();
    if (world == BIOME_PINE || world == BIOME_FROST) {
        bool frost = world == BIOME_FROST;
        for (int i = 0; i < 5; i++) {
            float u = x + i * 18;
            for (int j = -1; j <= 1; j += 2) {
                float v = z + j * 2.86f;
                n = mesh_box(mesh, n, CAP, u, 4, v, 1.8f, 8.5f, .36f, frost ? .29f : .42f, .26f,
                             frost ? .31f : .17f, 1);
                if (i == 4) continue;
                n = mesh_box(mesh, n, CAP, u + 9, 13.35f, v, 9, .36f, .19f, frost ? .9f : .58f,
                             frost ? .38f : .34f, .16f, 1);
                if (close)
                    for (int a = -1; a <= 1; a += 2) {
                        float start = u + 9 + a * 7;
                        n = mesh_quad(mesh, n, CAP, start, 5, v, start, 6, v, u + 9, 12.6f, v, u + 9,
                                      11.6f, v, .44f, .31f, .25f, 1);
                    }
            }
            if (i != 4)
                n = mesh_box(mesh, n, CAP, u + 9, 12.48f, z, 9, .52f, w, frost ? .63f : .68f,
                             frost ? .76f : .44f, frost ? .86f : .25f, 1);
        }
        return;
    }
    for (int i = 0; i <= 4; i++) {
        float u = x + i * 18;
        block(u, -.45f, z, 2, 3.95f, w, .74f);
        block(u, 3, z, 2, .5f, w + .34f, .93f);
        block(u, 7.75f, z, 2, 4.25f, w, .86f);
        if (close) block(u, .14f, z, 2.36f, .88f, w + .5f, .62f);
        for (int s = -1; s <= 1; s += 2) {
            block(u, 13.54f, z + s * 2.91f, .47f, .58f, .36f, .9f);
            if (close) block(u, 14.13f, z + s * 2.91f, .56f, .13f, .43f, 1);
        }
        if (i == 4) break;
        float a = u + 2, b = 3.5f;
        int steps = close ? 10 : 6;
        for (int j = 1; j <= steps; j++) {
            float t = j * 3.14159265f / steps;
            float c = u + 9 - 7 * cosf(t), d = 3.5f + 7 * sinf(t);
            for (int s = -1; s <= 1; s += 2) {
                float v = z + s * w, f = (j & 1 ? .82f : .87f) * (s > 0 ? .86f : 1);
                n = mesh_quad(mesh, n, CAP, a, 12, v, a, b, v, c, d, v, c, 12, v, f, .85f * f, .64f * f,
                              1);
            }
            n = mesh_quad(mesh, n, CAP, a, b, z - w, c, d, z - w, c, d, z + w, a, b, z + w, .38f, .3f,
                          .25f, 1);
            a = c;
            b = d;
        }
        block(u + 9, 12.45f, z, 9, .55f, w + .18f, .94f);
        for (int s = -1; s <= 1; s += 2) {
            float v = z + s * 2.92f;
            block(u + 9, 13.17f, v, 9, .18f, .21f, .83f);
            if (close) {
                block(u + 9, 12.03f, v, .58f, 1.31f, .45f, .97f);
                for (int j = 0; j < 3; j++) {
                    float t = u + 3 + 6 * j;
                    if ((i + j + s + 3) % 4 != 0) block(t, 13.48f, v, 2.96f, .15f, .23f, .95f);
                }
            }
        }
    }
}

/* Alternating dark and sunlit sides, with a low ring buried in the
 * surface. A squat crown makes a clump of sage. Tall pairs are cypress. */
static void foliage(float x, float y, float z, float r, float h, uint32_t key) {
    static const float sine[] = {0, .866f, .866f, 0, -.866f, -.866f, 0, .866f};
    bool tall = h > 2;
    float red = tall ? .22f : key & 128 ? .60f : .97f;
    float green = tall ? .38f : key & 128 ? .67f : .59f;
    float blue = tall ? .24f : .16f;
    for (int i = 0; i < 6; i++) {
        float a = x + r * sine[i], b = z + r * (sine[i + 1] - .5f * sine[i]) * 1.1547f;
        float c = x + r * sine[i + 1], d = z + r * (sine[i + 2] - .5f * sine[i + 1]) * 1.1547f;
        float light = .82f + .29f * sine[i] + .06f * (i % 2);
        float mid = y + h * (tall ? .33f : .22f);
        n = mesh_tri(mesh, n, CAP, a, mid, b, c, mid, d, x + .16f * r, y + h, z, red * light,
                     green * light, blue * light, 1);
        n = mesh_tri(mesh, n, CAP, a, mid, b, c, mid, d, x, y - .85f, z, red * .4f, green * .4f,
                     blue * .46f, 1);
        if (n >= CAP) return;
        for (int j = 0; j < 2; j++) {
            Vtx *v = &mesh[n - 6 + j];
            v->r *= .52f;
            v->g *= .52f;
            v->b *= .65f;
        }
    }
}

static void grove(Precinct p) {
    float north = precinct_z(p);
    uint32_t k = p.key;
    if (range2(p.x, north) < 185 * 185) {
        for (int s = -1; s <= 1; s += 2)
            for (int i = -1; i <= 1; i += 2) {
                float x = p.x + s * 19, z = north + 19 * i;
                float h = 6 + (step(&k) >> 30);
                foliage(x, p.y, z, 1.21f, h, k);
                foliage(x + s * 2, p.y, z + 2, 1, h * .76f, k);
                foliage(x - s * 2, p.y, z, 1.25f, 1.3f, k);
            }
    }
    if (p.band % 3) return;
    k = p.key;
    for (int i = 0; i < 64; i++) {
        unsigned q = step(&k) >> 12;
        float side = i & 1 ? -1 : 1;
        float v = i * 2.62f + (q & 3) * .39f;
        float x = world_gate_line(p, v) + side * (3.7f + ((q >> 3) & 7) * .21f);
        float z = p.z + v;
        if (v > 131) {
            x = p.x + side * (8 + ((q >> 6) & 7));
            z = north - 24 + (q & 7) * .46f;
        }
        if (i < 6) {
            x = p.x + 45 + i * 14;
            z = p.z + side * 44;
        }
        if (range2(x, z) > 58 * 58 || n > CAP - 640) continue;
        float y = world_height(x, z);
        if (y < 0) continue;
        float r = .37f + .086f * ((q >> 9) & 7);
        foliage(x, y, z, r, r * 1.36f, k);
        foliage(x - side * .45f, y, z + .68f, .68f * r, r * .93f, k);
        foliage(x + side * .63f, y, z - .57f, .84f * r, r * 1.18f, k);
    }
}

/* One continuous wearing surface. Rails stop at the landings and the
 * diagonal struts stay outside the lower trail's 12 m opening. */
static void short_span(Crosscut c, bool close) {
    int profile = biome_world();
    bool frost = profile == BIOME_FROST, red = profile == BIOME_REDROCK;
    float r = frost ? .34f : red ? .81f : .50f;
    float g = frost ? .48f : red ? .56f : .30f;
    float b = frost ? .58f : red ? .38f : .17f;
    float y = c.y, x = c.x, z = c.z;
    n = mesh_box(mesh, n, CAP, x, y - .30f, z, CUT_HALF, .30f, CUT_WIDTH, r, g, b, 1);
    for (int sign = -1; sign <= 1; sign += 2) {
        float side = z + sign * (CUT_WIDTH - .20f);
        n = mesh_box(mesh, n, CAP, x, y + .42f, side, CUT_HALF, red ? .42f : .11f, .17f,
                     r + .12f, g + .13f, b + .10f, 1);
        if (!close) continue;
        n = mesh_box(mesh, n, CAP, x, y - .68f, side, CUT_HALF, .26f, .25f,
                     r * .64f, g * .64f, b * .64f, 1);
        for (int j = -3; j <= 3; ++j) {
            float post = x + j * 4.5f;
            n = mesh_box(mesh, n, CAP, post, y + .20f, side, .20f, .54f, .20f, r, g, b, 1);
            if (abs(j) == 3)
                n = mesh_box(mesh, n, CAP, post, y + .79f, side, .23f, .11f, .23f, 1, .67f, .12f, 1);
        }
        for (int j = -1; j <= 1; j += 2) {
            float foot = x + j * 11, end = x + j * 6;
            n = mesh_quad(mesh, n, CAP, foot, y - 4.3f, side, foot, y - 3.2f, side,
                          end, y - .57f, side, end, y - 1.25f, side, r, g, b, 1);
        }
    }
    if (close) {
        for (int i = -13; i <= 13; ++i) {
            float a = x + i;
            n = mesh_quad(mesh, n, CAP, a, y + .014f, z - 3.1f, a, y + .014f, z + 3.1f,
                          a + .06f, y + .014f, z + 3.1f, a + .06f, y + .014f, z - 3.1f,
                          r * .58f, g * .58f, b * .58f, 1);
        }
        /* Paired trail blazes identify both ways up from the channel. */
        for (int i = -1; i <= 1; i += 2)
            for (int j = -1; j <= 1; j += 2) {
                float a = x + 4 * i, v = z + 28 * j;
                n = mesh_box(mesh, n, CAP, a, y + .45f, v, .11f, .92f, .11f, .28f, .23f, .16f, 1);
                n = mesh_box(mesh, n, CAP, a, y + 1.2f, v, .15f, .17f, .15f, 1, .67f, .12f, 1);
            }
    }
}

void formations_update(float x, float z) {
    if (!mesh) return;
    float nx = world_origin_x(), nz = world_origin_z();
    if (nx == ox && nz == oz && range2(x, z) < 16 * 16) return;
    ox = nx;
    oz = nz;
    last_x = x;
    last_z = z;
    count = n = nearby = 0;
    if (biome_world() >= 0) {
        int district = (int)floorf(z / 3600);
        for (int i = 0; i < CROSSCUT_COUNT; i++) {
            Crosscut c = world_cut(district, i);
            float distance = range2(c.x, c.z);
            if (distance < 345 * 345) short_span(c, distance < 125 * 125);
        }
    }
    int band = (int)floorf((z + 400) / 1200);
    Precinct p = world_precinct(band);
    float d = range2(p.x, precinct_z(p));
    if (d < 430 * 430)
        n = naos_model(mesh, n, CAP, p.x, p.y, precinct_z(p), p.key,
                       d < 78 * 78     ? 0
                       : d < 182 * 182 ? 1
                                       : 2);
    if (!(band % 3)) {
        float bridge = range2(p.x + 80, p.z);
        if (bridge < 360 * 360) crossing(p, bridge < 124 * 124);
    }
    if (fabsf(z - p.z) < 480 && fabsf(x - p.x) < 450) marble(p);
    if (fabsf(z - 76) < 330) garden_walls(CRAWL_PRIMER, 0);
    int mesa = (int)roundf((z - 620) / 2400);
    if (fabsf(z - 620 - 2400 * mesa) < 350) garden_walls(CRAWL_MESA, mesa);
    int fan = (int)roundf((z - 1096) / 3600);
    if (fabsf(z - world_fan_z(fan)) < 275) garden_walls(CRAWL_GRANITE, fan);
    /* Isolated clusters beyond the high road. Their spacing, profile and
     * scree vary, and every peer gets the same keys in either direction. */
    int cell = (int)floorf(z / 300);
    for (int i = cell - 1; i <= cell + 1; i++) {
        uint32_t k = seed ^ (uint32_t)i * 0xad82a09bu;
        float b = i * 300.f + 85 + step(&k) % 127;
        if (fabsf(b - p.z) < (band % 3 ? 100 : 255)) continue;
        float a = world_spur(b).x - 64 - step(&k) % 26;
        for (int j = 0; j < 10; j++) {
            unsigned q = step(&k) >> 12;
            float r = 3 + (q & 7);
            float x0 = a + (int)(q >> 5 & 31) - 15, z0 = b + (j - 5) * 6;
            if (x0 < world_spur(z0).x - 33 && !world_reserved(x0, z0))
                stone(x0, z0, r, 4 + (q >> 11 & 3), 2 + (q >> 13 & 15), k, i % 3 ? 0 : 2);
        }
    }
    if (biome_world() >= 0) {
        int road = (int)floorf(z / 390);
        for (int i = road - 1; i <= road + 1; ++i)
            roadside(i);
        int basin = (int)roundf((z - RIM_START - 410) / RIM_REPEAT);
        rim_fingers(basin);
        int cut = (int)floorf(z / 60);
        for (int i = cut - 4; i <= cut + 4; ++i) {
            buttress(i, false);
            buttress(i, true);
        }
    }
    first_face = n;
    for (int lod = 0; lod < 3; lod++) {
        for (int i = 0; i < count; ++i)
            if (detail[i] == lod) n = massif_mesh(blocks + i, mesh, n, CAP, lod);
        if (!lod) end_face = n;
    }
    if (biome_world() == BIOME_FROST) {
        for (int a = -1; a <= 1; a += 2)
            for (int b = -1; b <= 1; b += 2)
                n = mesh_box(mesh, n, CAP, p.x + a * 20, p.y + 1, precinct_z(p) + 1 + b * 19, 1.2f,
                             1.45f, 1.2f, .53f, .78f, .88f, 1);
    } else
        grove(p);
    for (int i = 0; i < n; i++) {
        mesh[i].x -= ox;
        mesh[i].z -= oz;
    }
}

bool formations_clear(float x, float z) {
    int band = (int)floorf(z / 1200);
    if (z - 1200.f * band > 400) return false;
    Precinct p = world_precinct(band);
    float u = x - p.x, v = z - p.z;
    if (!(band % 3) && fabsf(u - 80) < 32 && fabsf(v) < 53) return true;
    if (fabsf(u) < 22 && fabsf(z - precinct_z(p)) < 28) return true;
    if (x < p.road && u > 0 && fabsf(v) < (band % 3 ? 5 : 6)) return true;
    return !(band % 3) && v > -10 && v < 145 && u > -32 && u < 21;
}
/* Two physical levels share this strip. At river level it is the
 * piers that block the truck. On the deck it is the raised kerbs. */
bool under_viaduct(float x, float y, float z) {
    if (world_cut_below(x, y, z)) return true;
    if (y > GATE_DECK - 5) return false;
    Precinct p = world_precinct((int)floorf(z / 1200));
    return p.band % 3 == 0 && fabsf(x - p.x - 80) < 35 && fabsf(z - p.z) < 23;
}
bool viaduct_pier(float x, float z) {
    Precinct p = world_precinct((int)floorf(z / 1200));
    return !(p.band % 3) && fabsf(x - p.x - 80) < 38 && fabsf(z - p.z) < 4.9f &&
           fabsf(remainderf(x - p.x - 80, 18)) < 3.55f;
}
bool formations_solid(float x, float z) {
    if (world_cut_rail(x, z)) return true;
    Precinct p = world_precinct((int)floorf(z / 1200));
    float u = x - p.x, v = z - p.z;
    if (!(p.band % 3) && fabsf(u - 80) < 36.8f && fabsf(v) > 1.92f && fabsf(v) < 4.6f) return true;
    float w = z - precinct_z(p);
    if (fabsf(fabsf(u) - 20) < 2.55f && fabsf(fabsf(w - 1) - 19) < 2.55f) return true;
    return naos_blocked(u, w, p.key);
}

float formations_lift(float x, float z, float ground, float fx, float fz, float radius,
                      const TyrePlane *plane) {
    float top = -1e8f;
    for (int i = 0; i < nearby; i++) {
        const Shape *s = &blocks[close_ids[i]];
        if (fabsf(s->m.x - x) > s->m.rx + .7f || fabsf(s->m.z - z) > s->m.rz + .7f) continue;
        top = fmaxf(top, massif_hub(s, x, z, fx, fz, radius, plane));
    }
    if (top < -1e7f) return 0;
    if (!radius) ground = world_height(x, z);
    return fmaxf(0, top - ground - (plane ? plane->support : radius));
}

bool formations_block(float x, float z, float y, Bumper bumper) {
    if (world_block_wall(x, z, y, bumper)) return true;
    for (int i = 0; i < nearby; i++) {
        const Shape *s = blocks + close_ids[i];
        if ((s->m.h < 1.6f && s->m.base <= y) || fabsf(x - s->m.x) > s->m.rx + 2.3f ||
            fabsf(z - s->m.z) > s->m.rz + 2.3f)
            continue;
        if (massif_blocks(s, x, z, y, bumper)) return true;
    }
    return false;
}
