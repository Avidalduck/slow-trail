/* Included by world.c. Each apron owns four independent climbing blocks.
 * Their contact shells stay in world coordinates as the PICA origin moves.
 * Neighbouring tiles share the same cell addresses, including at negative Z. */
#include "massif.h"

typedef struct {
    Shape stone[4];
    int count;
} Apron;
static Apron aprons[PER_LEVEL];
static Chunk *slot(int l, int x, int z);
static bool ready(int l, int x, int z);

static float frac8(unsigned key) {
    return (key & 255) * (1.f / 255.f);
}

/* Neighbouring blocks share a fracture direction and shear. Break one
 * corner deep into each slab. The shoulder, lip and cleft contract on
 * the same rays so every face has a unique vertical projection. */
static void make_bed(Shape *s, float x, float z, GroundPlane plane, float w, float d, float h,
                     unsigned key, bool hard, unsigned joint) {
    unsigned state = key * 2654435761u;
    bool rift = (state & 3) == 1;
    bool shelf = (state & 7) == 2 && (hard || h > 1.05f);
    float a = 1.02f * (frac8(joint >> 8) - .5f) + .29f * (frac8(state >> 8) - .5f);
    float ca = 1 - .50f * a * a, sa = a * (1 - .1667f * a * a);
    float shear = .54f * (frac8(joint >> 24) - .5f);
    float dip = ((joint & 0x10000) ? 1.f : -1.f) * (.25f + .26f * frac8(state >> 16));
    float tilt = (frac8(key >> 5) - .5f) * .49f;
    float follow = hard ? .30f : .92f;
    int broken = (state >> 4) & 3;
    int turn = ((key >> 26) & 3) * 2;
    dip *= hard ? .66f : .54f;
    tilt *= hard ? .72f : .55f;
    float split = rift ? .43f : 0;
    s->m = (Massif){x, z, plane.y, 0, 0, h, key, 0};
    s->terrace = shelf;
    MassPoint *p = s->p;
    p[28] = (MassPoint){x, plane.y + h * (1 - split), z};
    for (int i = 0; i < 8; ++i) {
        int j = (i + turn) & 7;
        state = state * 1664525u + 1013904223u;
        float nick = frac8(state >> 24);
        float cut = ((j + 1) & 7) / 2 == broken ? -.20f + .61f * nick : .59f + .36f * nick;
        float u = (j == 0 || j > 4 ? -1 : 1) * (j & 2 ? 1 : cut);
        float v = (j < 3 || j == 7 ? -1 : 1) * (j & 2 ? cut : 1);
        float du = w * (u + shear * v), dv = d * v;
        float dx = du * ca + dv * sa, dz = dv * ca - du * sa;
        float extent = fmaxf(fabsf(dx), fabsf(dz));
        if (extent > 7.25f) {
            dx *= 7.25f / extent;
            dz *= 7.25f / extent;
        }
        s->m.rx = fmaxf(s->m.rx, fabsf(dx));
        s->m.rz = fmaxf(s->m.rz, fabsf(dz));
        float rise = dx * plane.dx + dz * plane.dz;
        float lean = follow * rise + h * (u * dip + v * tilt);
        float lee = .5f + .5f * (dip < 0 ? -u : u);
        p[i] = (MassPoint){x + dx, plane.y + rise - (hard ? 4.3f : 1.60f), z + dz};
        if (shelf) {
            float b = .83f + .12f * frac8(state >> 8);
            float bed = lean * .66f + rise * .34f;
            p[8 + i] = (MassPoint){x + b * dx, plane.y + b * bed + .32f * h, z + b * dz};
            if (i == 1 || i == 5) continue;
            int k = i - (i > 1) - (i > 5);
            b = .29f + .44f * lee + .08f * frac8(state);
            float c = b - (.06f + .14f * frac8(state >> 8));
            float top = .86f + .20f * frac8(state >> 16);
            p[16 + k] = (MassPoint){x + b * dx, plane.y + b * bed + .41f * h, z + b * dz};
            p[22 + k] = (MassPoint){x + c * dx, plane.y + c * lean + top * h, z + c * dz};
        } else {
            float b = hard ? .83f + .13f * lee : .80f + .14f * lee;
            float c = b * (.43f + .23f * lee + .12f * frac8(state >> 8));
            float shoulder = hard ? .48f + .31f * lee : .03f + .22f * lee;
            float top = .84f + .20f * frac8(state);
            p[8 + i] = (MassPoint){x + b * dx, plane.y + b * lean + shoulder * h, z + b * dz};
            p[18 + i] = (MassPoint){x + c * dx, plane.y + c * lean + top * h, z + c * dz};
        }
    }
    if (shelf) return;
    for (int k = 0; k < 2; ++k) {
        int i = 4 * k;
        float q = .22f + .56f * frac8(key >> (k * 8));
        MassPoint a = p[8 + i], b = p[9 + i];
        float dx = a.x + q * (b.x - a.x) - x, dz = a.z + q * (b.z - a.z) - z;
        for (int ring = 0; ring < 2; ++ring) {
            MassPoint u = p[8 + ring * 10 + i], v = p[9 + ring * 10 + i];
            float reach = ring ? .61f : .88f;
            float y = u.y + q * (v.y - u.y) - h * (split + .08f);
            p[16 + ring * 10 + k] = (MassPoint){x + reach * dx, y, z + reach * dz};
        }
    }
}

/* Between the spines, stagger lower breaks every 120 m. Vary the
 * bearing once per 31 m so the gaps are visible for a few car lengths. */
static float rock_bend(float x, int j) {
    float t = x / 31.f;
    int i = (int)floorf(t);
    t -= i;
    float a = mix_hash(i, j, 18) & 255, b = mix_hash(i + 1, j, 18) & 255;
    float shift = (mix_hash(123, j, 484) & 255) - 127.f;
    return j * 120.f + shift * .14f + .048f * (a - 127.f + (b - a) * t * t * (3 - 2 * t));
}

/* Use the terrain vertices already built for this tile. Sample the
 * continuous field only when a slab crosses its owner's boundary. */
static float bed_height(const MassPoint *p) {
    if (p->x >= grid[0][0].x && p->z >= grid[0][0].z &&
        p->x <= grid[0][CHUNK_N].x && p->z <= grid[CHUNK_N][0].z)
        return terrain_plane(p->x, p->z, 0).y;
    return world_height(p->x, p->z);
}

/* Fracture zones. Give neighbouring blocks one direction and some
 * common uplift. Larger rock trains split into fins, broken shoulders
 * and low lead-in stones. The same world keys work across tile seams. */
static int blockfield(Chunk *chunk, int n, int level) {
    int climate = biome_world();
    Apron *near = !level ? &aprons[chunk - g_slots] : NULL;
    if (near) near->count = 0;
    if (level > 2 || climate < 0) return n;
    int span = 2 << level;
    float xc = (chunk->cx + .5f) * (CHUNK_WORLD * (1 << level));
    float margin = 11 + span * 3.75f;
    for (int j = chunk->cz * span; j < (chunk->cz + 1) * span; ++j) {
        float row = (j + .5f) * 7.5f;
        if (xc < world_spur(row).x - 96 - margin || xc > world_rim_x(row) + 6 + margin) continue;
        if (xc > world_pass(row).x + 35 + margin && xc < world_rim_x(row) - 6 - margin) continue;
        for (int i = chunk->cx * span; i < (chunk->cx + 1) * span; ++i) {
            unsigned key = mix_hash(i, j, 307 + 23 * climate);
            unsigned k = mix_hash(i, j, 1451);
            unsigned band = mix_hash((int)floorf((i + j * .47f) * .25f), (int)floorf(j * .19f), 1703);
            float x = (i + .5f) * 7.5f + (frac8(key) - .5f) * 5.f;
            float z = row + (frac8(key >> 8) - .5f) * 5.4f;
            if (world_cut_clear(x, z, 8)) continue;
            float main = world_trail(z).x, crest = fracture_crest(z);
            float clear, density, height;
            bool rim = x > main, core = false;
            if (rim) {
                float r = world_rim_x(z);
                if (r - main < 26 || fabsf(r - x) > 4.5f) continue;
                float phase = fabsf(remainderf(z - RIM_START - 400, RIM_REPEAT));
                if (phase > 258 || (phase > 75 && phase < 114)) continue;
                clear = 0;
                density = .72f;
                height = .61f;
            } else {
                TrailPoint pass = world_pass(z), spur = world_spur(z);
                float gap = pass.x - spur.x, u = pass.x - x;
                if (main - pass.x < 19 || x > main - 13 || u < -35 || u > gap + 95) continue;
                if (climate == BIOME_FROST && fabsf(crest) < 246) {
                    /* Shoreline, and the short pullout at the fresh Frost start. */
                    if (u < 0 || (u < 11 && z > 1368 && z < 1405)) continue;
                }
                int district = (int)floorf((z - 96) / 3600);
                if (fabsf(z - world_fan_z(district)) < 18 && u >= -6 && u < gap + 6) continue;
                if ((u > gap || u < 1) && (formations_clear(x, z) || world_reserved(x, z))) continue;
                float fork = fracture_fork(crest);
                float grade = fabsf(pass.dx_dz) + (fork > 0 ? .46f : .08f);
                float nearpass = fabsf(fabsf(u) - fork) / sqrtf(1 + grade * grade);
                float nearspur = fabsf(gap - u) / sqrtf(1 + spur.dx_dz * spur.dx_dz);
                clear = fork && gap < 5 ? nearpass : fminf(nearpass, nearspur);
                core = fork > 9 && clear > 6.0f && fabsf(u) < 4.8f;
                if (gap > 17 && fabsf(crest) > 280 && u > -6 && u < gap + 6) {
                    int seam = (int)floorf(z / 120.f + .5f);
                    /* Join neighbouring breaks halfway up the slope. A
                     * bad line between tall fins now has a sideways exit.
                     * Keep low slabs for articulation along the traverse. */
                    float route = .94f * fabsf(z - rock_bend(x, seam));
                    if (gap > 50) route = fminf(route, .78f * fabsf(u - gap * .5f));
                    clear = fminf(clear, route);
                }
                if (fabsf(crest) < 245 && gap > 140 && u > -8 && u < gap + 8) {
                    float t = u / gap;
                    float a = fracture_cross(t, -1), b = fracture_cross(t, 1);
                    float seam = fminf(fabsf(crest - a), fabsf(crest - b));
                    float cut = fracture_cross(t, crest < 0 ? -2 : 2);
                    clear = fminf(clear, fminf(seam, .72f * fabsf(crest - cut)));
                    core = b - a > 27 && fabsf(crest) < 5;
                }
                density = u < -19 || u > gap + 38 ? .37f : .85f + .18f * frac8(band);
                height = .93f;
            }
            if (!core && frac8(k) > density) continue;
            float lift = sat((clear - 6.7f) * .36f);
            bool hard = core || (clear > 9 && frac8(k >> 8) < .20f + .43f * frac8(band));
            float w = 3.70f + 2.7f * frac8(key >> 16), d = 3.56f + 2.6f * frac8(key >> 24);
            float h = height * (.41f + .58f * frac8(k >> 16)) + lift * (.50f + 1.25f * frac8(k >> 24));
            if (hard) {
                h = (core ? 6.2f : 2.6f) + (4.5f + 7 * frac8(band >> 16)) * frac8(k >> 16);
                float fit = fminf(clear * .094f, 1);
                w *= fit;
                d *= fit;
                if (k & 2) w *= .70f;
                else d *= .81f;
            }
            if (level == 2 && !hard) continue;
            GroundPlane bed = terrain_plane(x, z, level);
            float slope = bed.dx * bed.dx + bed.dz * bed.dz;
            if (bed.y < 2 || slope > (hard ? 9 : 1.27f)) continue;
            int lod = level == 1 && !hard ? 2 : level;
            if (n + (lod == 2 ? 45 : lod ? 72 : 144) >= GARDEN_LIMIT) continue;
            Shape tmp, *s = near ? &near->stone[near->count++] : &tmp;
            make_bed(s, x, z, bed, w, d, h, key, hard, band);
            /* Carry the outer shell down into the bank even where the
             * ledge falls away much faster than the slope at its centre. */
            for (int edge = 0; edge < 8; ++edge) {
                MassPoint *p = s->p + edge;
                float root = p->y - (level ? 16 : 0);
                if (!level) {
                    MassPoint *rim = p + 8;
                    float ground = bed_height(p);
                    if (!hard && !s->terrace) {
                        MassPoint *cap = p + 18;
                        float a = bed_height(rim);
                        float b = bed_height(cap);
                        rim->y = fminf(rim->y, a + .14f + lift * .56f);
                        cap->y = fminf(cap->y, b + 1.04f * h);
                    }
                    root = fminf(root, ground - 5.f);
                }
                p->y = root;
            }
            if (!level) {
                /* A long straight edge can bridge a chute even when both
                 * corners are buried. Sink both ends by the same extra
                 * amount to close the underside against the hillside. */
                for (int k = 0; k < 8; ++k) {
                    MassPoint *a = s->p + k, *b = s->p + ((k + 1) & 7);
                    float dx = a->x - b->x, dz = a->z - b->z;
                    if (dx * dx + dz * dz < 13) continue;
                    MassPoint mid = {(a->x + b->x) * .5f, (a->y + b->y) * .5f, (a->z + b->z) * .5f};
                    float gap = mid.y - bed_height(&mid) + 4;
                    if (gap > 0) {
                        a->y -= gap;
                        b->y -= gap;
                    }
                }
                /* Allow for a narrow gully between midpoint samples on
                 * the steepest shelves and the edges of the big tors. */
                if (hard || lift > 0 || slope > .78f || rim)
                    for (int i = 0; i < 8; ++i) s->p[i].y -= 4;
            }
            if (!level && !hard && !s->terrace) {
                /* The fracture lip belongs to both edges of the split.
                 * Keep its height inside their newly cut bevel. */
                for (int f = 0; f < 2; ++f) {
                    MassPoint *p = s->p + 8 + 4 * f;
                    s->p[16 + f].y = fminf(s->p[16 + f].y, .5f * (p[0].y + p[1].y));
                    s->p[26 + f].y = fminf(s->p[26 + f].y, .5f * (p[10].y + p[11].y));
                }
            }
            n = massif_mesh(s, scratch, n, GARDEN_LIMIT, lod);
        }
    }
    return n;
}

/* A footprint can cross a cell edge. Reject by the real bounding box
 * before doing a tread sweep. No all-mountain scan on the ARM CPU. */
static float bed_lift(float x, float z, float ground, float fx, float fz, float radius,
                      const TyrePlane *plane) {
    float top = -1e8f;
    float reach = radius ? .51f : 0;
    int x0 = (int)floorf((x - 9) / CHUNK_WORLD), x1 = (int)floorf((x + 9) / CHUNK_WORLD);
    int z0 = (int)floorf((z - 9) / CHUNK_WORLD), z1 = (int)floorf((z + 9) / CHUNK_WORLD);
    for (int j = z0; j <= z1; ++j) {
        for (int i = x0; i <= x1; ++i) {
            if (!ready(0, i, j)) continue;
            const Apron *a = &aprons[slot(0, i, j) - g_slots];
            for (int k = 0; k < a->count; ++k) {
                const Shape *s = &a->stone[k];
                if (fabsf(s->m.x - x) > s->m.rx + reach || fabsf(s->m.z - z) > s->m.rz + reach) continue;
                top = fmaxf(top, massif_hub(s, x, z, fx, fz, radius, plane));
            }
        }
    }
    if (top < -1e7f) return 0;
    if (!radius) ground = world_height(x, z);
    return fmaxf(0, top - ground - (plane ? plane->support : radius));
}

bool world_block_wall(float x, float z, float y, Bumper bumper) {
    int x0 = (int)floorf((x - 11) / CHUNK_WORLD), x1 = (int)floorf((x + 11) / CHUNK_WORLD);
    int z0 = (int)floorf((z - 11) / CHUNK_WORLD), z1 = (int)floorf((z + 11) / CHUNK_WORLD);
    for (int j = z0; j <= z1; ++j) {
        for (int i = x0; i <= x1; ++i) {
            if (!ready(0, i, j)) continue;
            const Apron *a = &aprons[slot(0, i, j) - g_slots];
            for (int k = 0; k < a->count; ++k) {
                const Shape *s = &a->stone[k];
                if (s->m.h < 2.5f || fabsf(s->m.x - x) > s->m.rx + 2 ||
                    fabsf(s->m.z - z) > s->m.rz + 2)
                    continue;
                if (massif_blocks(s, x, z, y, bumper)) return true;
            }
        }
    }
    return false;
}
