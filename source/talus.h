/* Included by world.c. One longitudinal coordinate per field keeps the
 * stones, route marks and foliage clearings aligned across tile seams. */
typedef struct {
    int kind, district;
    float axis, start, end;
} Garden;

static Garden garden(int kind, int district) {
    if (kind == CRAWL_GRANITE) {
        float z = world_fan_z(district);
        return (Garden){kind, district, z, 12 - world_pass(z).x, -12 - world_spur(z).x};
    }
    if (kind == CRAWL_MESA) {
        float z = 528 + district * 2400.f;
        return (Garden){kind, district, z, z + 40, z + 150};
    }
    return (Garden){CRAWL_PRIMER, 0, 0, 44, 108};
}

/* For granite u = -x and v = z. On both valley runs u = z and v = x. */
static float garden_mid(Garden g, float u) {
    if (g.kind == CRAWL_GRANITE) return g.axis;
    if (g.kind == CRAWL_MESA) return world_mesa_x(g.district, u - g.axis);
    float k = sat((56 - u) / 12);
    return world_trail(u).x - 44 + 4 * k * k;
}

const char *world_crawl_name(int line) {
    static const char *const name[] = {"Boulder Wash", "Split Ridge", "Red Steps", "Marble Pass"};
    static const char *const pine[] = {"Fern Hollow", "Split Ridge", "Granite Steps", "Mill Crossing"};
    static const char *const frost[] = {"Frost Bowl", "Ice Spine", "Blue Chute", "Station Pass"};
    static const char *const red[] = {"Dry Wash", "Mesa Knife", "Red Steps", "Marble Pass"};
    if ((unsigned)line >= TRAIL_COUNT) return "";
    return biome_world() == BIOME_PINE      ? pine[line]
           : biome_world() == BIOME_REDROCK ? red[line]
           : biome_world() == BIOME_FROST   ? frost[line]
                                            : name[line];
}

void world_crawl_line(int line, int district, float t, float *x, float *z) {
    Garden g = garden(line, district);
    float u = g.start + (g.end - g.start) * t;
    if (line == CRAWL_PRIMER && t < 0) {
        float entry = garden_mid(g, g.start);
        *x = entry + (world_trail(34).x - entry) * t * t;
        *z = 34 + 10 * (t + 1) * (t + 1);
    } else if (line == CRAWL_GRANITE) {
        *x = t < 0 ? -g.start - 12 * t : -u;
        *z = g.axis;
    } else {
        *x = garden_mid(g, u);
        *z = u;
    }
}

static bool near_garden(float z, float margin, Garden *g) {
    if (fabsf(z - 76) <= 32 + margin) {
        *g = garden(CRAWL_PRIMER, 0);
        return true;
    }
    int district = (int)floorf(z / 3600);
    if (fabsf(z - (district * 3600.f + 1096)) < 128 + margin) {
        *g = garden(CRAWL_GRANITE, district);
        return fabsf(z - g->axis) <= 32 + margin;
    }
    int pocket = (int)floorf((z - 528) / 2400);
    if (fabsf(z - (pocket * 2400.f + 623)) > 55 + margin) return false;
    *g = garden(CRAWL_MESA, pocket);
    return true;
}

bool world_crawl_clear(float x, float z) {
    if (z >= 29 && z <= 49 && x > world_trail(44).x - 46 && x < world_trail(34).x + 4) return true;
    Garden g;
    if (!near_garden(z, 4, &g)) return false;
    if (g.kind == CRAWL_GRANITE) return -x >= g.start - 12 && -x <= g.end + 12 && fabsf(z - g.axis) < 24;
    return fabsf(x - garden_mid(g, z)) < 14;
}

/* Each near tile owns at most 32 stones. One mask covers a five-metre
 * square plus a tyre's reach. The coarse rings need no contact data. */
typedef struct {
    float x, z, peak, gx, gz;
    float w, depth, shear, cut, bevel, cap, crown, flank;
    float reach;
} Block;
typedef struct {
    Block stone[32];
    uint32_t cells[9];
} Talus;
static Talus talus[PER_LEVEL];

static int talus_cell(float x) {
    return x < 5 ? 0 : x < 10 ? 1 : 2;
}
static void index_block(Chunk *s, Block b) {
    Talus *a = &talus[s - g_slots];
    if (!s->blocks) memset(a->cells, 0, sizeof a->cells);
    float x = b.x - s->cx * CHUNK_WORLD, z = b.z - s->cz * CHUNK_WORLD;
    float r = b.reach + .5f;
    for (int j = talus_cell(z - r); j <= talus_cell(z + r); ++j)
        for (int i = talus_cell(x - r); i <= talus_cell(x + r); ++i)
            a->cells[3 * j + i] |= 1u << s->blocks;
    a->stone[s->blocks++] = b;
}

/* Slab edges in sheared coordinates are |u|, |v| <= 1, |u + v| <= 1+cut
 * and |u - v| <= 1+bevel. A bevel of one leaves the second pair of
 * corners intact on small, sharply broken fragments. */
static float block_drop(const Block *b, float d) {
    return d * b->crown + (d > b->cap ? (d - b->cap) * b->flank : 0);
}
typedef struct {
    float x, y, z;
} Corner;
static int rock_facet(int n, Corner a, Corner b, Corner c, Color tint, int feet) {
    float u = b.x - a.x, v = b.y - a.y, w = b.z - a.z;
    float i = c.x - a.x, j = c.y - a.y, k = c.z - a.z;
    float x = w * j - v * k, y = u * k - w * i, z = v * i - u * j;
    float l = .57f * x + .78f * y - .28f * z;
    if (y < 0) l = -l;
    float sun = l > 0 ? l / sqrtf(x * x + y * y + z * z) : 0;
    Color f = shade(tint, .52f + .55f * sun);
    f.b += .078f * (1 - sun);
    int first = n;
    n = mesh_tri(scratch, n, SCRATCH_MAX, a.x, a.y, a.z, b.x, b.y, b.z, c.x, c.y, c.z, f.r, f.g, f.b, 1);
    /* The crease at the foot is in shadow even on a sunlit face. */
    for (int p = first; p < first + feet; ++p) {
        scratch[p].r *= .50f;
        scratch[p].g *= .53f;
        scratch[p].b *= .62f;
    }
    return n;
}

enum RockSize { TREAD, BOULDER, SLAB, CHIP };
/* Reserve 300 vertices for vegetation and space for four ford markers. */
#define GARDEN_LIMIT (SCRATCH_MAX - 300 - 288)

static int garden_block(Chunk *s, int n, int level, bool red, enum RockSize size, uint32_t key, float x,
                        float z, float w, float d, float h) {
    bool cap = !level ? (size != CHIP && h > .24f) : level == 1 && h > 1.5f;
    bool worn = cap && (size == SLAB || size == BOULDER);
    int sides = worn ? 8 : 6;
    if (n + sides * (cap ? 9 : 3) >= GARDEN_LIMIT || s->blocks >= 32) return n;
    TrailPoint path = nearest_trail(x, z);
    float dx = x - path.x;
    if (dx * dx < 55 * (1 + path.dx_dz * path.dx_dz) || world_reserved(x, z)) return n;
    if (fabsf(z - world_ford_z(z)) < 13 && x > world_trail(z).x - 6 && x < world_river_x(z) + 69)
        return n;
    float base = world_height(x, z);
    if (base < 1) return n;
    float shear = ((int)(key & 15) - 7) * .045f;
    float reach = fmaxf(w + d * fabsf(shear), d);
    if (reach > 3.25f) {
        shear *= (3.25f - w) / (reach - w);
        reach = 3.25f;
    }
    float cut = .03f + .045f * ((key >> 4) & 15);
    float bevel = worn ? .27f + .037f * ((key >> 18) & 15) : 1;
    float shelf = .33f + .036f * ((key >> 8) & 7);
    if (size == SLAB) {
        cut = .36f + .03f * ((key >> 4) & 15);
        shelf += .18f;
    }
    if (key & 2048) w = -w;
    float u[] = {-1, -cut, bevel, 1, 1, cut, -bevel, -1};
    float v[] = {-cut, -1, -1, -bevel, cut, 1, 1, bevel};
    Corner rim[8], ledge[8];
    /* Fit the inclination to the substrate, then sink the outside edge.
     * Only the crown protrudes on the uphill side of a tilted block. */
    float gx = (world_height(x + w, z) - world_height(x - w, z)) * .5f / w;
    float gz = (world_height(x, z + d) - world_height(x, z - d)) * .5f / d;
    float tilt = size == TREAD ? .024f : .068f;
    gx += ((int)((key >> 12) & 7) - 3) * tilt;
    gz += ((int)((key >> 15) & 7) - 3) * tilt;
    /* Loose blocks settle below cliffs. Discard steep or deeply buried
     * candidates whose flanks would stretch down an entire wall. */
    if (gx * gx + gz * gz > 1.44f) return n;
    float sink = level ? .25f * level : .08f;
    for (int i = 0; i < sides; ++i) {
        int j = i + (!worn && i > 2);
        float b = d * v[j], a = w * u[j] + shear * b;
        rim[i] = (Corner){a, gx * a + gz * b, b};
        if (!level) sink = fmaxf(sink, base + rim[i].y - world_height(x + a, z + b) + .06f);
    }
    if (sink > 1.55f) return n;
    float crown = cap ? h * .22f : h + sink;
    Block stone = {x, z, base + h, gx, gz, w, d, shear, cut, bevel, shelf, crown,
                   (h + sink - crown) / (1 - shelf), reach};
    if (!level) index_block(s, stone);
    if (biome_world() >= 0) red = biome_world() == BIOME_REDROCK;
    float grain = (key >> 24) / 255.f;
    Color tint = red ? mix((Color){.54f, .18f, .14f}, (Color){.89f, .43f, .23f}, grain)
                     : mix((Color){.32f, .36f, .45f}, (Color){.68f, .60f, .49f}, grain);
    Color top = mix(tint, red ? (Color){.96f, .65f, .41f} : (Color){.81f, .81f, .79f}, .49f);
    if (biome_world() == BIOME_FROST) {
        tint = mix((Color){.19f, .39f, .62f}, (Color){.53f, .72f, .85f}, grain);
        top = (Color){.85f, .89f, .93f};
    }
    Corner summit = {x, base + h, z};
    for (int i = 0; i < sides; ++i) {
        Corner a = rim[i];
        rim[i] = (Corner){x + a.x, base + a.y - sink, z + a.z};
        if (cap) ledge[i] = (Corner){x + a.x * shelf, summit.y + (a.y - crown) * shelf, z + a.z * shelf};
    }
    for (int i = 0; i < sides; ++i) {
        int j = i + 1 == sides ? 0 : i + 1;
        if (cap) {
            n = rock_facet(n, rim[i], rim[j], ledge[i], tint, 2);
            n = rock_facet(n, rim[j], ledge[j], ledge[i], tint, 1);
            n = rock_facet(n, ledge[i], ledge[j], summit, top, 0);
        } else
            n = rock_facet(n, rim[i], rim[j], summit, tint, 2);
    }
    return n;
}

/* Loose splinters at the base of each boulder. Only this 4–9 cm grit
 * is decorative. Everything larger has a rolling contact profile. */
static int scree(const Chunk *s, int n, Garden g) {
    const Talus *a = &talus[s - g_slots];
    bool hill = g.kind == CRAWL_GRANITE, red = g.kind == CRAWL_MESA;
    if (biome_world() >= 0) red = biome_world() == BIOME_REDROCK;
    for (int i = 0; i < s->blocks; ++i) {
        const Block *b = &a->stone[i];
        if (b->reach < 1.12f) continue;
        uint32_t key = mix_hash(s->cx, s->cz, i + 278);
        float side = key & 1 ? 1 : -1;
        float dx = b->w * ((int)((key >> 1) & 15) - 7) * .14f;
        float dz = 1.06f * b->depth * side;
        for (int j = 0; j < 3; ++j, key >>= 7) {
            if (n + 9 >= GARDEN_LIMIT) return n;
            float x = b->x + dx + (j - 1) * .56f;
            float z = b->z + dz + ((int)(key & 7) - 3) * .14f;
            if (fabsf((hill ? z : x) - garden_mid(g, hill ? -x : z)) < 2.6f) continue;
            float y = world_height(x, z);
            float w = .16f + ((key >> 3) & 7) * .03f;
            if (key & 64) w = -w;
            Color f = red ? (Color){.72f, .39f, .22f} : (Color){.51f, .51f, .49f};
            Corner p = {x + w, y + w * b->gx - .055f, z};
            Corner q = {x - w, y - w * (b->gx + b->gz) - .055f, z - w};
            Corner r = {x, y + w * b->gz - .055f, z + w};
            Corner t = {x, y + .25f * fabsf(w), z};
            n = rock_facet(n, p, q, t, f, 2);
            n = rock_facet(n, q, r, t, f, 2);
            n = rock_facet(n, r, p, t, f, 2);
        }
    }
    return n;
}

/* Split the apron into a winding line of wheel-sized obstacles and a
 * jittered field of heavier blocks. Both passes use fixed world cells,
 * so crossing a LOD boundary keeps the same large stones. */
static int garden_mesh(Chunk *s, int n, float ox, float oz, int level) {
    Garden g;
    int span = 1 << level;
    float size = CHUNK_WORLD * span;
    if (!near_garden(oz + .5f * size, .5f * size, &g)) return n;
    bool hill = g.kind == CRAWL_GRANITE, red = g.kind == CRAWL_MESA;
    float lo = hill ? -ox - size : oz, hi = lo + size;
    if (lo > g.end || hi < g.start) return n;
    float middle = garden_mid(g, lo + .5f * size);
    if (!hill && fabsf(ox + .5f * size - middle) > size * 1.35f + 20) return n;

    if (level < 2) {
        /* Alternate wheel lines with occasional pairs and clear gaps.
         * Leave the narrow sandstone V open for both tyre shoulders. */
        float spacing = hill ? 2.46f : 2.28f;
        int first = (int)floorf((lo - g.start) / spacing);
        int last = (int)ceilf((hi - g.start) / spacing);
        for (int i = first; i <= last; ++i) {
            uint32_t key = mix_hash(i, g.district, 200 + g.kind);
            if (key % 11 == 0) continue;
            float u = g.start + i * spacing + ((int)(key & 15) - 7) * .045f;
            if (u < g.start + 1.6f || u > g.end - 1.6f) continue;
            if (red && u - g.axis > 57 && u - g.axis < 93) continue;
            float side = (i ^ (key >> 18)) & 1 ? 1 : -1;
            for (int j = 0; j < 2; ++j) {
                if (j && key % 5 > 1) continue;
                uint32_t k = j ? mix_hash(i, g.district, 216) : key;
                float along = u + j * .43f;
                float lateral = .79f + ((k >> 8) & 7) * .072f;
                float v = garden_mid(g, along) + (j ? -side : side) * lateral;
                float x = hill ? -along : v, z = hill ? v : along;
                if (x < ox || z < oz || x >= ox + size || z >= oz + size) continue;
                float h = (.29f + ((k >> 20) & 7) * .063f) * (j ? .61f : 1);
                if (!hill && !red) h *= .85f;
                float w = .51f + h * .71f, d = .79f + h + ((k >> 12) & 3) * .1f;
                n = garden_block(s, n, level, red, TREAD, k, x, z, hill ? d : w, hill ? w : d, h);
            }
        }
    }
    /* A broken joint runs obliquely across each bank. Overlap the
     * slabs end-to-end and sometimes pinch both sides of the line. */
    int start = (int)floorf((lo - g.start - 18) / 21);
    for (int i = start < 0 ? 0 : start; g.start + 21 * i < hi; ++i) {
        uint32_t joint = mix_hash(i, g.district, 320 + g.kind);
        int count = joint % 5 < 2 ? 6 : 3;
        for (int j = 0; j < count; ++j) {
            uint32_t k = mix_hash(i, g.district, 340 + j);
            float side = (joint & 4 ? 1 : -1) * (j < 3 ? 1 : -1);
            float along = g.start + 21 * i + 4 + ((joint >> 3) & 7) * .67f + j * 3.15f;
            if (j >= 3) along -= 7;
            if (along > g.end - 3 || along < lo || along > hi) continue;
            float cross = 1.5f + ((k >> 22) & 7) * .085f;
            float gap = (hill ? 2.85f : red ? 3.5f : 3.1f) + .28f * ((joint >> 7) & 7);
            if (red && along - g.axis >= 56 && along - g.axis <= 94) gap += .65f;
            float v = garden_mid(g, along) + side * (cross + gap + (j % 3 - 1) * .78f);
            float x = hill ? -along : v, z = hill ? v : along;
            if (x < ox || z < oz || x >= ox + size || z >= oz + size) continue;
            float r = 2.42f + ((k >> 18) & 7) * .089f;
            float h = cross * (.68f + ((k >> 14) & 7) * .085f);
            n = garden_block(s, n, level, red, SLAB, k, x, z, hill ? r : cross, hill ? cross : r, h);
        }
    }
    /* The broad toe of a talus cone catches larger boulders than its
     * head. Vary width and grade along the fan and scatter the scree. */
    for (int pass = 0; pass < (level ? 1 : 2); ++pass)
        for (int j = 0; j < 4 * span; ++j)
            for (int i = 0; i < 4 * span; ++i) {
                uint32_t key = mix_hash(s->cx * 4 * span + i, s->cz * 4 * span + j, 241 + pass);
                if (level > 1 && key % 4 != 0) continue;
                float x = ox + 3.75f * i + .29f + (key & 127) * .025f;
                float z = oz + 3.75f * j + .29f + ((key >> 7) & 127) * .025f;
                float u = hill ? -x : z;
                if (u < g.start + 3 || u > g.end - 1) continue;
                float v = fabsf((hill ? z : x) - garden_mid(g, u));
                float toe = (g.end - u) / (g.end - g.start);
                float width = (hill ? 13 + toe * 6 : red ? 16 : 12) + ((int)(key >> 29) - 3) * .65f;
                if (v > width) continue;
                float r = .95f + ((key >> 14) & 15) * .082f;
                if (pass)
                    r *= .42f;
                else if (hill)
                    r *= .86f + toe * .26f;
                else if (red)
                    r *= 1.17f;
                float w = r * (.84f + ((key >> 18) & 7) * .044f);
                float d = r * (.77f + ((key >> 21) & 7) * .048f);
                float h = r * (.38f + ((key >> 24) & 7) * .089f);
                if (v < 1.55f + r * (hill ? 1.06f : 1.37f)) continue;
                if (red && u - g.axis >= 56 && u - g.axis <= 94 && v < 2.2f + w + d * .36f) continue;
                n = garden_block(s, n, level, red, pass ? CHIP : BOULDER, key, x, z, w, d, h);
            }
    s->stone_end = n;
    return !level && s->blocks ? scree(s, n, g) : n;
}

static float block_contact(const Block *b, float x, float z, float radius, float ground, float fx,
                           float fz, const TyrePlane *plane) {
    float dx = x - b->x, dz = z - b->z;
    float reach = b->reach + (radius > 0 ? .5f : 0);
    if (fabsf(dx) >= reach || fabsf(dz) >= reach) return 0;
    float iw = 1 / b->w, id = 1 / b->depth, ic = 1 / (1 + b->cut);
    float ib = 1 / (1 + b->bevel);
    float u = (dx - b->shear * dz) * iw, v = dz * id;
    float peak = b->peak + b->gx * dx + b->gz * dz;
    if (!radius) {
        float d = fmaxf(fabsf(u + v) * ic, fmaxf(fabsf(u), fabsf(v)));
        d = fmaxf(d, fabsf(u - v) * ib);
        if (d >= 1) return 0;
        return peak - world_height(x, z) - block_drop(b, d);
    }
    if (fx == 0 && fz == 0) return 0;
    peak -= ground;
    if (peak <= 0) return 0;
    /* Intersect the complete tread segment against all four pairs
     * of slab edges and the normal of the tread itself. */
    float p = fx * b->w, q = (fz + b->shear * fx) * b->depth;
    float span = fmaxf(fabsf(p - b->bevel * q), fabsf(b->bevel * p - q));
    span = fmaxf(span, fmaxf(fabsf(p + b->cut * q), fabsf(b->cut * p + q)));
    float along = fx * dx + fz * dz, inv = 1 / span;
    float a = (fz + b->shear * fx) * iw, c = -fx * id;
    /* Project each tread segment into the slab plane. Roll narrows
     * the tread in XZ and moves the contact away from the wheel axis.
     * Remove support already supplied by the underlying ground. */
    float sr = plane ? plane->sin_roll : 0, cr = plane ? plane->cos_roll : 1;
    float width = .165f * cr;
    float du = width * fabsf(a), dv = width * fabsf(c), dw = width * fabsf(a + c);
    float db = width * fabsf(a - c);
    float grade = 0, normal = 1;
    float loss = 0, edge_u = 0, edge_v = 0;
    if (plane) {
        grade = fx * b->gx + fz * b->gz;
        float bank = fz * b->gx - fx * b->gz;
        normal = cr + sr * bank;
        float slope = bank * cr - sr;
        float edge = .165f * fabsf(slope);
        peak += edge - plane->support;
        /* The shoulder favoured by the bank may be farther from the
         * summit. Bound how quickly the slab radius can change as
         * contact moves across the tread, once per wheel and slab. */
        float side = slope < 0 ? -width : width;
        edge_u = a * side;
        edge_v = c * side;
        float gradient = du > dv ? du : dv;
        if (dw * ic > gradient) gradient = dw * ic;
        if (db * ib > gradient) gradient = db * ib;
        loss = gradient > 0 ? edge / gradient : 0;
        if (loss > b->crown + b->flank) loss = b->crown + b->flank;
    }
    float fu = (fx - b->shear * fz) * iw, fv = fz * id;
    float best = 0;
    const float *rise = radius > .42f ? large : stock;
    int end = radius > .42f ? 6 : 5;
    for (int k = -end; k <= end; ++k) {
        float t = k < 0 ? -offset[-k] : offset[k];
        float arc = radius - rise[abs(k)], shift = sr * arc;
        float l = u + t * fu + a * shift, m = v + t * fv + c * shift;
        float d = fabsf(l) - du;
        float h = fabsf(m) - dv;
        if (h > d) d = h;
        h = (fabsf(l + m) - dw) * ic;
        if (h > d) d = h;
        h = (fabsf(l - m) - db) * ib;
        if (h > d) d = h;
        h = fabsf(along + t) * inv;
        if (h > d) d = h;
        if (d >= 1) continue;
        float y = peak - block_drop(b, d);
        y += plane ? arc * normal + t * grade : -rise[abs(k)];
        if (plane && y > best) {
            float e = fabsf(l + edge_u);
            h = fabsf(m + edge_v);
            if (h > e) e = h;
            h = fabsf(l + edge_u + m + edge_v) * ic;
            if (h > e) e = h;
            h = fabsf(l + edge_u - m - edge_v) * ib;
            if (h > e) e = h;
            /* From d to e we lose either bank height or rock height.
             * Charge the smaller slope, allowing for the shallow crown. */
            if (e > d) {
                y -= (e - d) * loss;
                if (d < b->cap && loss > b->crown) {
                    float inner = e < b->cap ? e : b->cap;
                    y += (inner - d) * (loss - b->crown);
                }
            }
        }
        if (y > best) best = y;
    }
    return best;
}
static float garden_contact(const Chunk *s, float x, float z, float radius, float ground, float fx,
                            float fz, const TyrePlane *plane) {
    const Talus *a = &talus[s - g_slots];
    int cell = 3 * talus_cell(z - s->cz * CHUNK_WORLD) + talus_cell(x - s->cx * CHUNK_WORLD);
    float best = 0;
    for (uint32_t mask = a->cells[cell]; mask; mask &= mask - 1) {
        float h = block_contact(a->stone + __builtin_ctz(mask), x, z, radius, ground, fx, fz, plane);
        if (h > best) best = h;
    }
    return best;
}
