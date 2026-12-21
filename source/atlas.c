#include "atlas.h"
#include "survey.h"
#include "surface.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

int cabin_rows(CabinRow *rows, int limit, float x, float z) {
    int n = 0;
    for (int i = 0; i < world_cabin_count(); ++i) {
        CabinRow row = {.index = i};
        world_cabin_at(i, &row.x, &row.z);
        row.dist = hypotf(row.x - x, row.z - z);
        int k = 0;
        while (k < n && rows[k].dist < row.dist) ++k;
        if (k >= limit) continue;
        if (n < limit) ++n;
        for (int j = n - 1; j > k; --j) rows[j] = rows[j - 1];
        rows[k] = row;
    }
    return n;
}

void cabin_name(char name[12], float z) {
    int id = (int)roundf((z - 24) / 300);
    if (!id) strcpy(name, "Home");
    else snprintf(name, 12, "%c%02d", id < 0 ? 'S' : 'N', id < 0 ? -id : id);
}

void cabin_map_open(CabinMap *map, AtlasView view) {
    map->count = cabin_rows(map->rows, MAX_CABINS, view.x, view.z);
    map->selected = 0;
    map->view = view;
    cabin_select(map, 0, 0, 0);
}

void cabin_select(CabinMap *map, int step, int page, int tapped) {
    if (!map->count) return;
    int i = map->selected, group = i / CABINS_PER_PAGE;
    int pages = (map->count + CABINS_PER_PAGE - 1) / CABINS_PER_PAGE;
    if (tapped >= 0) {
        i = group * CABINS_PER_PAGE + tapped;
        if (tapped >= CABINS_PER_PAGE || i >= map->count) return;
    } else if (page) {
        i = ((group + page + pages) % pages) * CABINS_PER_PAGE;
    } else {
        i = (i + step + map->count) % map->count;
    }
    map->selected = i;
    map->view.x = map->rows[i].x;
    map->view.z = map->rows[i].z;
}

/* Fog is continuous. Road and river classes are sampled independently.
 * A few hundred terrain queries populate a new view. Moving one tile
 * costs at most one row and one column. No sampling under solid fog. */
typedef struct {
    int x, z;
    float light, h, red, mire, ice;
    bool valid;
} Node;
typedef struct {
    int x, z;
    bool valid;
} Tile;
static Node points[32][32];
static Tile tiles[32][32];
static int spacing, last_cx, last_cz;
static bool settled;
static uint32_t seed;

void atlas_reset(void) {
    memset(points, 0, sizeof points);
    memset(tiles, 0, sizeof tiles);
    spacing = 0;
    settled = false;
}
void atlas_reveal(float x, float z) {
    if (!spacing) return;
    /* Five metres of new ground normally changes only a thin crescent.
     * Keep the relief underneath, dirty just the four adjoining tiles.
     * At the closest zoom the reveal disk spans the full cached area. */
    int cx = (int)floorf(x / spacing), cz = (int)floorf(z / spacing);
    int r = 1 + 152 / spacing;
    if (r >= 15) {
        atlas_reset();
        return;
    }
    for (int j = cz - r; j <= cz + r; ++j)
        for (int i = cx - r; i <= cx + r; ++i) {
            Node *n = &points[j & 31][i & 31];
            if (!n->valid || n->x != i || n->z != j || n->light == 1) continue;
            float next = survey_light(i * (float)spacing, j * (float)spacing);
            if (next <= .005f || next == n->light) continue;
            if (n->light == 0)
                n->valid = false;
            else
                n->light = next;
            for (int z0 = j - 1; z0 <= j; ++z0)
                for (int x0 = i - 1; x0 <= i; ++x0)
                    tiles[z0 & 31][x0 & 31].valid = false;
            settled = false;
        }
}
static Node node(int i, int j) {
    Node *n = &points[j & 31][i & 31];
    if (n->valid && n->x == i && n->z == j) return *n;
    float x = i * (float)spacing, z = j * (float)spacing;
    *n = (Node){.x = i, .z = j, .valid = true, .light = survey_light(x, z)};
    if (n->light > .005f) {
        WorldSample s = world_ground_sample(x, z);
        n->h = s.height;
        n->red = world_redrock(x, z);
        n->ice = surface_ground(s) == SURF_ICE;
        n->mire = fmaxf(world_bog(x, z), s.moisture > .76f && s.rock < .55f && s.trail < .5f ? .62f : 0);
    } else
        n->light = 0;
    return *n;
}
static float blend(float a, float b, float f) {
    return a + f * (b - a);
}
static uint32_t component(float v) {
    return v < 0 ? 0 : v > 255 ? 255 : (unsigned)v;
}
static uint32_t ink(Node a, Node b, Node c, Node d, float x, float z) {
#define FIELD(f) blend(blend(a.f, b.f, x), blend(c.f, d.f, x), z)
    float lit = FIELD(light);
    if (lit < .01f) return 0x1b302fff;
    float h = FIELD(h), red = FIELD(red), mud = FIELD(mire), ice = FIELD(ice);
    /* Use neutral relief at the fog edge rather than an artificial cliff
     * from the last measured point to an elevation of zero. */
    bool edge = !(a.light && b.light && c.light && d.light);
    if (edge) {
        a.h *= a.light;
        b.h *= b.light;
        c.h *= c.light;
        d.h *= d.light;
        h = FIELD(h) / lit;
    }
#undef FIELD
    float light = edge ? 0 : (.36f * (a.h + c.h - b.h - d.h) + .24f * (c.h + d.h - a.h - b.h)) / spacing;
    float bands = h / (spacing > 32 ? 50.f : 20.f);
    float contour = bands - floorf(bands);
    float shade = fminf(43, fmaxf(-56, light * 58));
    if (contour < .14f && h > 4) shade -= 22;
    float snow = fminf(1, fmaxf(0, (h - 200) * .009f));
    float r = 183 + snow * 37 + 53 * red - 21 * mud;
    float g = 204 + snow * 24 - 53 * red - 66 * mud;
    float b1 = 159 + snow * 73 - 53 * red - 52 * mud;
    switch (biome_world()) {
    case BIOME_PINE:
        r = 173 + snow * 9 - 29 * mud;
        g = 204 - snow * 20 - 65 * mud;
        b1 = 148 + snow * 46 - 47 * mud;
        break;
    case BIOME_REDROCK:
        r = 236 - 43 * red - 30 * snow;
        g = 184 - 76 * red - 48 * snow;
        b1 = 119 - 39 * red - 18 * snow;
        if (h < .7f) {
            r = 255;
            g = 222;
            b1 = 166;
        }
        break;
    case BIOME_FROST:
        r = 191 + 40 * snow - 83 * ice;
        g = 216 + 22 * snow - 27 * ice;
        b1 = 230 + 18 * snow - 6 * ice;
        break;
    }
    if (h < 0) {
        r = 70;
        g = 150;
        b1 = 176;
        shade = h > -1 ? 31 : 0;
    }
    return component(blend(27, r + shade, lit)) << 24 | component(blend(48, g + shade, lit)) << 16 |
           component(blend(47, b1 + shade, lit)) << 8 | 255;
}
bool atlas_update(uint32_t *pixels, AtlasView view) {
    if (4 * view.stride != spacing || seed != world_seed()) {
        atlas_reset();
        seed = world_seed();
        spacing = 4 * view.stride;
    }
    /* World +X is screen left and +Z is up. GPU memory is Morton-ordered
     * inside each 8x8 block. A four-texel tile is contiguous even at a wrap. */
    static const int morton[] = {0, 1, 4, 5};
    int cx = (int)floorf(view.x / spacing), cz = (int)floorf(view.z / spacing);
    if (settled && cx == last_cx && cz == last_cz) return false;
    last_cx = cx;
    last_cz = cz;
    settled = true;
    bool changed = false;
    for (int j = cz - 12; j <= cz + 12; j++)
        for (int i = cx - 15; i <= cx + 15; i++) {
            Tile *t = &tiles[j & 31][i & 31];
            if (t->valid && t->x == i && t->z == j) continue;
            *t = (Tile){i, j, true};
            Node a = node(i, j), b = node(i + 1, j), c = node(i, j + 1), d = node(i + 1, j + 1);
            int u = (-1 - i) & 31, v = (-1 - j) & 31;
            int start = (v >> 1) * 1024 + (u >> 1) * 64 + (v & 1) * 32 + (u & 1) * 16;
            for (int z = 0; z < 4; ++z)
                for (int x = 0; x < 4; ++x)
                    pixels[start + morton[3 - x] + 2 * morton[3 - z]] =
                        ink(a, b, c, d, (x + .5f) * .25f, (z + .5f) * .25f);
            changed = true;
        }
    return changed;
}
Trailhead trailhead_near(int line, float z) {
    int region = 0;
    if (line == MARBLE_PASS) region = (int)roundf((z - 190) / 3600);
    if (line == CRAWL_GRANITE) region = (int)roundf((z - 1096) / 3600);
    if (line == CRAWL_MESA) region = world_pocket_near(z + 1200.f);
    return (Trailhead){line, region};
}
/* The wash is crossed on its northern shoulder. Taper back to the
 * deck centre well before the abutments. On later districts the
 * connecting road runs straight from the junction. */
static Site crossing(Precinct court, float x) {
    float offset = fminf(1, fminf((x - court.x - 118) / 10, (court.road - x - 10) / 14));
    return (Site){x, court.z + (court.band ? 0 : 4 * fmaxf(0, offset))};
}
Site trailhead_at(Trailhead trail, float t) {
    if (trail.line == MARBLE_PASS) {
        Precinct c = world_precinct(3 * trail.region);
        float v = GATE_NORTH * (1 - 2 * t);
        if (v < 0) return crossing(c, c.x + (c.road - c.x) * (2 * t - 1));
        return (Site){world_gate_line(c, v), c.z + v};
    }
    Site p;
    world_crawl_line(trail.line, trail.region, t, &p.x, &p.z);
    return p;
}
/* Select a useful approach pin. Crossing the river and finding the wash
 * are separate decisions. Keep the driver on the near side until the ford. */
Site trailhead_pin(Trailhead trail, float x, float z) {
    Site start = trailhead_at(trail, 0);
    if (trail.line == MARBLE_PASS) {
        Precinct c = world_precinct(3 * trail.region);
        float u = x - c.x, v = z - c.z;
        if (u > 16 || (u > 6 && fabsf(v) < 7) || v < -10 || v > 200) {
            if (fabsf(v) > 7 &&
                (fabsf(x - world_trail(z).x) < 21 || x > c.road - 10 || v < -10 || v > 200)) {
                float lead = z + fmaxf(-10, fminf(10, -v));
                return (Site){world_trail(lead).x, lead};
            }
            return crossing(c, fmaxf(c.x + 2, x - 7));
        }
        if (v < GATE_NORTH - 9) {
            float lead = fmaxf(5, v + 6);
            return (Site){world_gate_line(c, lead), c.z + lead};
        }
        return start;
    }
    if (trail.line == CRAWL_MESA) {
        float bowl = start.z - 40;
        float ford = world_ford_z(bowl);
        if (fabsf(z - ford) > 9 && x < world_river_x(z)) {
            float lead = z + fmaxf(-12, fminf(12, ford - z));
            return (Site){world_trail(lead).x, lead};
        }
        if (x < world_river_x(z) + 31 && (x < world_river_x(z) || fabsf(z - ford) < 24))
            return (Site){fminf(x + 8, world_river_x(ford) + 44), ford};
        if (z < bowl + 31) {
            float offset = fminf(40, fmaxf(-360, z - bowl + 6));
            return (Site){world_mesa_x(trail.region, offset), bowl + offset};
        }
    } else {
        Site entry = trailhead_at(trail, -1);
        if (fabsf(z - entry.z) > 8 && (z < entry.z || x > entry.x - 6)) {
            float lead = z + fmaxf(-9, fminf(9, entry.z - z));
            return (Site){trail.line == CRAWL_GRANITE ? world_pass(lead).x : world_trail(lead).x, lead};
        }
        if (trail.line == CRAWL_PRIMER && x > start.x + 8) {
            float next = sqrtf(fmaxf(0, (x - start.x - 9) / (entry.x - start.x)));
            return trailhead_at(trail, -fminf(1, next));
        }
    }
    return start;
}
