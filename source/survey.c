#include "survey.h"
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Sparse 320 m tiles, 16 x 16 four-bit light samples at 20 m intervals.
 * Keep full coordinate keys. A hash collision must never uncover a site. */
enum { LIMIT = 2048, HASH_BITS = 12, MAGIC = 0x31564d53 };
enum { GUEST = -1, UNAVAILABLE = -2 };
typedef struct {
    uint32_t key, touched;
    uint8_t ink[128];
} Tile;
typedef struct {
    uint32_t checksum, magic, seed, tick, count;
} Header;
static struct {
    Header h;
    Tile tile[LIMIT];
} atlas;
_Static_assert(sizeof(Header) == 20 && sizeof(Tile) == 136, "Survey file layout");
static uint16_t head[1 << HASH_BITS], next[LIMIT];
static int last_x = INT32_MAX, last_z, target = GUEST;
static bool dirty;
static char path[2][192];
struct SurveyWrite {
    size_t size;
    char name[sizeof path[0]];
    uint8_t data[];
};
static SurveyWrite *pending;

static uint16_t *link_for(uint32_t key) {
    uint16_t *link = &head[(key * 2654435761u) >> (32 - HASH_BITS)];
    while (*link && atlas.tile[*link - 1].key != key)
        link = &next[*link - 1];
    return link;
}

static Tile *tile_at(int x, int z, bool create) {
    /* Bias signed grid indices into [0, 2^20) before splitting into a
     * tile address and local coordinates. No truncation across zero. */
    uint32_t key = ((x + 524288) >> 4) | ((uint32_t)((z + 524288) >> 4) << 16);
    uint16_t *link = link_for(key);
    if (*link) return &atlas.tile[*link - 1];
    if (!create) return NULL;
    unsigned i = atlas.h.count;
    if (i == LIMIT) {
        /* Retire the least recently visited tile. Looking at the map
         * never changes which parts of the journey are kept. */
        i = 0;
        for (unsigned j = 1; j < LIMIT; ++j)
            if (atlas.h.tick - atlas.tile[j].touched > atlas.h.tick - atlas.tile[i].touched) i = j;
        *link_for(atlas.tile[i].key) = next[i];
        link = link_for(key);
    } else
        ++atlas.h.count;
    *link = i + 1;
    next[i] = 0;
    atlas.tile[i] = (Tile){.key = key};
    return &atlas.tile[i];
}

bool survey_visit(float x, float z) {
    if (!(fabsf(x) <= 1e7f && fabsf(z) <= 1e7f)) return false;
    /* The brush moves on a finer 5 m lattice. Stamp each position in
     * isolation so rescues, loads and peers leave the gap in fog. */
    int cx = (int)floorf(x * .2f + .5f), cz = (int)floorf(z * .2f + .5f);
    if (cx == last_x && cz == last_z) return false;
    last_x = cx;
    last_z = cz;
    ++atlas.h.tick;
    bool changed = false;
    for (int j = cz / 4 - 7; j <= cz / 4 + 7; ++j) {
        int dz = j * 4 - cz;
        for (int i = cx / 4 - 7; i <= cx / 4 + 7; ++i) {
            int dx = i * 4 - cx;
            /* 80 m clear, then fade to fog at 130 m. In 5 m units
             * (26^2 - 16^2) / 14 = 30 per level. Reserve 15 for a
             * close pass so neighbouring sites can still be mysteries. */
            int d2 = dx * dx + dz * dz;
            int v = (26 * 26 - d2 + 15) / 30;
            if (v <= 0) continue;
            if (v >= 14) v = d2 <= 4 * 4 ? 15 : 14;
            Tile *tile = tile_at(i, j, true);
            tile->touched = atlas.h.tick;
            uint8_t *p = &tile->ink[(j & 15) * 8 + (i & 15) / 2];
            int shift = (i & 1) * 4;
            int old = (*p >> shift) & 15;
            if (v > old) {
                *p += (v - old) << shift;
                changed = true;
            }
        }
    }
    dirty |= changed;
    return changed;
}

static int level(int x, int z) {
    Tile *t = tile_at(x, z, false);
    if (!t) return 0;
    return (t->ink[(z & 15) * 8 + (x & 15) / 2] >> ((x & 1) * 4)) & 15;
}

bool survey_seen(float x, float z) {
    if (!(fabsf(x) <= 1e7f && fabsf(z) <= 1e7f)) return false;
    return level((int)floorf(x * .05f + .5f), (int)floorf(z * .05f + .5f)) == 15;
}

static int sample(int x, int z) {
    int v = level(x, z);
    return v == 15 ? 14 : v;
}

float survey_light(float x, float z) {
    if (!(fabsf(x) <= 10000200 && fabsf(z) <= 10000200)) return 0;
    x *= .05f;
    z *= .05f;
    int i = (int)floorf(x), j = (int)floorf(z);
    x -= i;
    z -= j;
    int a = sample(i, j), b = sample(i + 1, j);
    int c = sample(i, j + 1), d = sample(i + 1, j + 1);
    float top = a + x * (b - a), bottom = c + x * (d - c);
    float t = (top + z * (bottom - top)) * (1.f / 14);
    return t * t * (3 - 2 * t);
}

static size_t bytes(void) {
    return sizeof(Header) + atlas.h.count * sizeof(Tile);
}
static uint32_t checksum(const uint8_t *data, size_t n) {
    uint32_t h = 2166136261u;
    for (size_t i = sizeof atlas.h.checksum; i < n; ++i)
        h = (h ^ data[i]) * 16777619u;
    return h;
}

static bool restore(FILE *file, Header h) {
    atlas.h = h;
    if (fread(atlas.tile, sizeof(Tile), h.count, file) != h.count || fgetc(file) != EOF ||
        ferror(file) || checksum((const uint8_t *)&atlas, bytes()) != h.checksum)
        return false;
    for (unsigned i = 0; i < h.count; ++i) {
        uint16_t *link = link_for(atlas.tile[i].key);
        if (*link) {
            memset(head, 0, sizeof head);
            return false;
        }
        *link = i + 1;
        next[i] = 0;
    }
    return true;
}

/* Two alternating snapshots, each independently readable. Never truncate
 * the last good snapshot, even if the other file was torn during a save. */
bool survey_open(const char *base, uint32_t seed) {
    if (pending) return false;
    memset(head, 0, sizeof head);
    last_x = INT32_MAX;
    dirty = false;
    target = base ? UNAVAILABLE : GUEST;
    atlas.h = (Header){.magic = MAGIC, .seed = seed};
    if (!base) return true;
    if (!*base || strlen(base) > 178) return false;
    FILE *file[2];
    Header h[2];
    bool fresh = true, readable = true;
    int spare = 0;
    for (int i = 0; i < 2; ++i) {
        snprintf(path[i], sizeof path[i], "%s.%08lx%s", base, (unsigned long)seed, i ? ".bak" : "");
        file[i] = fopen(path[i], "rb");
        if (!file[i]) {
            if (errno != ENOENT) readable = false;
            continue;
        }
        fresh = false;
        if (!fread(&h[i], sizeof(Header), 1, file[i]) || h[i].magic != MAGIC || h[i].seed != seed ||
            !h[i].count || h[i].count > LIMIT) {
            if (ferror(file[i])) readable = false;
            if (fclose(file[i])) readable = false;
            file[i] = NULL;
        }
    }
    int first = file[1] && (!file[0] || h[1].tick - h[0].tick < 0x80000000u);
    bool loaded = false;
    for (int k = 0; k < 2; ++k) {
        int i = first ^ k;
        FILE *f = file[i];
        if (!f) continue;
        if (!loaded && restore(f, h[i])) {
            loaded = true;
            spare = 1 - i;
        }
        if (ferror(f)) readable = false;
        if (fclose(f)) readable = false;
    }
    if (!loaded) atlas.h = (Header){.magic = MAGIC, .seed = seed};
    /* A read error could hide newer progress. Keep the recovered map in
     * memory but never choose a write target until a successful open. */
    if (!readable || (!fresh && !loaded)) return false;
    target = spare;
    return true;
}

static bool write_verified(const char *name, uint8_t *data, size_t n) {
    uint32_t sum = checksum(data, n);
    memcpy(data, &sum, sizeof sum);
    FILE *f = fopen(name, "wb");
    if (!f) return false;
    bool ok = fwrite(data, 1, n, f) == n;
    if (fclose(f) || !ok) return false;
    f = fopen(name, "rb");
    if (!f) return false;
    uint8_t part[1024];
    for (size_t i = 0; ok && i < n; i += sizeof part) {
        size_t len = n - i < sizeof part ? n - i : sizeof part;
        ok = fread(part, 1, len, f) == len && !memcmp(part, data + i, len);
    }
    ok = ok && fgetc(f) == EOF && !ferror(f);
    return !fclose(f) && ok;
}

bool survey_save(void) {
    if (pending || target == UNAVAILABLE) return false;
    if (!dirty || target == GUEST) return true;
    if (!write_verified(path[target], (uint8_t *)&atlas, bytes())) return false;
    dirty = false;
    target ^= 1;
    return true;
}

bool survey_stage(SurveyWrite **out) {
    *out = NULL;
    if (pending || target == UNAVAILABLE) return false;
    if (!dirty || target == GUEST) return true;
    pending = malloc(sizeof *pending + bytes());
    if (!pending) return false;
    pending->size = bytes();
    strcpy(pending->name, path[target]);
    memcpy(pending->data, &atlas, pending->size);
    *out = pending;
    /* New discoveries now belong to the next snapshot, even if this
     * one takes a long time to verify. */
    dirty = false;
    return true;
}

bool survey_write(SurveyWrite *copy) {
    return !copy || write_verified(copy->name, copy->data, copy->size);
}

void survey_complete(SurveyWrite *copy, bool ok) {
    if (!copy || copy != pending) return;
    if (ok)
        target ^= 1;
    else
        dirty = true;
    free(pending);
    pending = NULL;
}
