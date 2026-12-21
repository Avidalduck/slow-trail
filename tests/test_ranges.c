/* Exercise the same per-tile prop path, including the canyon bonus, as
 * world_warm. Replay actual homes through streaming, drawing and the lens. */
#include "../source/world.c"
#include "fieldbook.h"
#include <assert.h>
#include <stdio.h>

enum { SAMPLES = 5 };
typedef struct {
    uint32_t seed;
    Animal animal;
} Home;
static Home example[3][ANIMAL_KINDS][SAMPLES];
static bool listed[3][ANIMAL_KINDS];
static unsigned appearances[3][ANIMAL_KINDS], areas[3][17], checked, placed;

static void catalog(void) {
    int overlap[3][3] = {0};
    for (int w = 0; w < 3; w++) {
        FieldBook b;
        field_open(&b, w, -1);
        assert(b.count == 46 && field_pages(&b) == 4 && b.ids[45] == BIGFOOT);
        for (int i = 0; i < b.count; i++) {
            assert(b.cursor == i && field_first(&b) == (i / 12) * 12);
            int k = b.ids[i];
            assert(k >= 0 && k < ANIMAL_KINDS && !listed[w][k]);
            listed[w][k] = true;
            assert(!!*world_habitat_hint(k, w, 0) == (k != BIGFOOT));
            assert(!*world_habitat_hint(k, w, 3));
            field_move(&b, 1);
        }
        assert(b.cursor == 0);
        field_move(&b, -1);
        assert(b.cursor == 45);
        field_move(&b, 1);
        field_page(&b, -1);
        assert(b.cursor == 36);
        field_page(&b, 1);
        assert(b.cursor == 0);
        for (int i = 0; i < b.count; i++) {
            field_open(&b, w, b.ids[i]);
            assert(b.cursor == i);
            for (int j = 0; j < 5; j++) {
                field_page(&b, 1);
                assert(b.cursor >= 0 && b.cursor < b.count);
            }
        }
    }
    for (int k = 0; k < ANIMAL_KINDS; k++) {
        assert(listed[0][k] || listed[1][k] || listed[2][k]);
        for (int j = 0; j < k; j++)
            assert(strcmp(world_animal_note(k), world_animal_note(j)));
        if (k == BIGFOOT) continue;
        for (int u = 0; u < 3; u++)
            for (int v = u + 1; v < 3; v++)
                overlap[u][v] += listed[u][k] && listed[v][k];
    }
    assert(overlap[0][1] == 2 && overlap[0][2] == 6 && overlap[1][2] == 0);
    printf(
        "Field guide: 45 species + one secret per world, 127 distinct species. Shared pairs %d/%d/%d.\n",
        overlap[0][1], overlap[0][2], overlap[1][2]);
    for (unsigned h = 1; h <= LAKE; h <<= 1) {
        int seen[ANIMAL_KINDS] = {0};
        for (unsigned t = 0; t < 10000; t++) {
            int k = resident(h, t, t);
            assert(k >= 0 && k < ANIMAL_KINDS);
            seen[k]++;
        }
        assert(seen[BIGFOOT] == 1);
        for (int k = 0; k < ANIMAL_KINDS; k++) {
            assert(!!seen[k] == !!(species[k].habitats & h));
            if (!seen[k]) continue;
            for (int j = 0; j < ANIMAL_KINDS; j++)
                if (seen[j] && wariness(k) < wariness(j)) assert(seen[k] > seen[j]);
        }
    }
}
static void sample_tile(int w, int x, int z) {
    ++checked;
    /* A summit outcrop now depends on the actual triangle slope. Use the
     * full grid builder, skipping only tiles that failed their admission roll. */
    uint32_t key = mix_hash(x, z, 31);
    float px = x * CHUNK_WORLD + CHUNK_WORLD * (((key & 4095) + .5f) / 4096);
    float pz = z * CHUNK_WORLD + CHUNK_WORLD * ((((key >> 12) & 4095) + .5f) / 4096);
    if (!occupied_tile(key, px, pz)) return;
    Chunk *c = slot(0, x, z);
    herd_count = 0;
    build(c, x, z, 0);
    release(c);
    assert(herd_count <= 1);
    if (!herd_count) return;
    ++placed;
    Animal a = herd[0];
    int k = a.kind;
    assert(listed[w][k]);
    float u = a.home_x, v = a.home_z;
    WorldSample ground = world_sample(u, v);
    assert(ground.height >= 0 && !ground.trail && !world_reserved(u, v));
    unsigned h = habitat_at(u, v, ground);
    assert(h && !(h & (h - 1)) && (species[k].habitats & h));
    assert(!strcmp(habitat_name(h), biome_name(u, v)));
    if (h == LAKE) assert(surface_ice(ground) && ground.height > 300);
    if (w == BIOME_FROST && surface_ice(ground) && ground.height > 0 && ground.height < 300)
        assert(h == BLUE);
    areas[w][__builtin_ctz(h)]++;
    /* Independent location checks for specialists on real geometry. */
    switch (k) {
    case ALPINE_GOAT:
        assert(w == 2 && ground.height > 275 && !surface_ice(ground));
        break;
    case POLAR_BEAR:
        assert(w == 2 && surface_ice(ground));
        break;
    case REINDEER:
    case SNOWSHOE_HARE:
        assert(w == 2 && ground.height <= 275 && !surface_ice(ground));
        break;
    case TRAIL_BEAR:
    case BULL_ELK:
    case MEADOW_RABBIT:
    case MOUNTAIN_COTTONTAIL:
        assert(w == 0);
        break;
    case BEAVER:
        assert(w == 0 && fabsf(world_river_x(v) - u) <= 28 && ground.height < 12);
        break;
    case BARK_SCORPION:
        assert(w == 1 && (world_redrock(u, v) > .5f || h == OASIS));
        break;
    case HAIRY_SCORPION:
        assert(w == 1 && (ground.height < .7f || ground.moisture < .38f));
        break;
    case SPADEFOOT:
    case VERMILION:
    case DESERT_TOAD: {
        Precinct p = world_precinct((int)floorf(v / 1200.f));
        bool basin = !(p.band % 3) && fabsf(u - p.x - 80) <= 36 && fabsf(v - p.z) <= 54;
        assert(w == 1 && (basin || world_spring_bank(u, v)) && ground.height < 8);
        break;
    }
    case TRUMPETER_SWAN:
        assert(w == 2 && surface_ice(ground) && ground.height > 275);
        break;
    default:
        break;
    }
    unsigned n = appearances[w][k]++;
    if (n < SAMPLES) example[w][k][n] = (Home){g_seed, a};
}
static void census(void) {
    for (int w = 0; w < 3; w++) {
        biome_set(w);
        for (unsigned i = 0; i < 8; i++) {
            world_init(71u + i * 784031u, (i & 1) != 0);
            for (int z = -160; z < 240; z++)
                for (int x = -62; x < 43; x++)
                    sample_tile(w, x, z);
            /* Follow additional districts to sample the small shores. */
            if (w == 1)
                for (int d = -24; d < 24; d++) {
                    Precinct p = world_precinct(3 * d);
                    int cx = (int)floorf((p.x + 80) / 15), cz = (int)floorf(p.z / 15);
                    for (int z = cz - 4; z <= cz + 4; z++)
                        for (int x = cx - 3; x <= cx + 3; x++)
                            sample_tile(w, x, z);
                }
            world_free();
        }
        int distinct = 0, missing = 0;
        for (int k = 0; k < ANIMAL_KINDS; k++) {
            if (!listed[w][k]) assert(!appearances[w][k]);
            if (k != BIGFOOT && listed[w][k] && !appearances[w][k]) {
                printf("Missing: %s\n", species[k].title);
                missing++;
            }
            distinct += !!appearances[w][k];
        }
        printf("World %d: %d entries seen, %u legends. ", w + 1, distinct, appearances[w][BIGFOOT]);
        for (int j = 0; j < 17; j++)
            if ((1u << j) & habitat_mask(w)) {
                printf("%s %u  ", habitat_name(1u << j), areas[w][j]);
                assert(areas[w][j] > 0);
            }
        puts("");
        assert(!missing);
    }
    printf("%u placements in %u tile visits.\n", placed, checked);
}
static void submit_model(const Vtx *v, int n) {
    assert(v && n > 0 && n % 3 == 0);
}
static bool photograph(Home site) {
    Animal a = site.animal;
    world_init(site.seed, true);
    world_warm(a.x, a.z);
    int hits = 0;
    for (int j = 0; j < herd_count; j++) {
        if (herd[j].home_x == a.x && herd[j].home_z == a.z) {
            assert(a.kind == herd[j].kind && a.phase == herd[j].phase);
            hits++;
        }
    }
    assert(hits == 1);
    float x, y, z;
    const float time = 1.35f;
    animal_world(&a, time, &x, &y, &z);
    y += species[a.kind].center;
    bool ok = false;
    for (int j = 0; j < 8 && !ok; j++) {
        float fx = sinf(j * .78539816f), fz = cosf(j * .78539816f), px = x - 12 * fx, pz = z - 12 * fz;
        float py = world_height(px, pz) + 1.8f;
        float fy = (y - py) / 12.f;
        if (fy < -1.1f || fy > 3.f || world_obstacle(px, pz)) continue;
        world_warm(px, pz);
        world_draw(px, pz, fx, fz, 1000, time, submit_model);
        PhotoFrame frame = world_photo_frame(px, py, pz, fx, fy, fz, time, 2);
        ok = frame.number[a.kind] && frame.range[a.kind] > 0;
    }
    world_free();
    return ok;
}
int main(void) {
    catalog();
    census();
    int photos = 0;
    for (int w = 0; w < 3; w++) {
        biome_set(w);
        for (int k = 0; k < ANIMAL_KINDS; k++) {
            if (!appearances[w][k]) continue;
            bool shot = false;
            for (unsigned j = 0; j < SAMPLES && j < appearances[w][k] && !shot; j++)
                shot = photograph(example[w][k][j]);
            if (!shot) printf("Unphotographable: %d %s\n", w, world_animal_note(k));
            assert(shot);
            photos++;
        }
    }
    printf("Replayed and photographed %d world/species pairs from generated homes.\n", photos);
}
