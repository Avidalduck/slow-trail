#include "terrain.h"
#include "landmarks.h"
#include "habitat.h"
#include "fractures.h"
#include <math.h>
#include <string.h>

/* Each longitudinal section is shared by all samples at one exact Z.
 * The single-threaded mesh builder visits the same rows for neighbouring
 * tiles, wheel ruts, roadside objects and the dashboard map. */
typedef struct {
    TrailPoint road, high, spur;
    float spur_cross, spur_across, rise, blend, face_scale, shoulder_scale;
    float high_across, high_cross, separation;
    float center, grade, across, river, half_width, left_bank;
    float ford, apron, fan, crest, summit;
    float rim, shelf, pinch, notch, pool, rampart, shore;
} Section;

#define SPUR_HEIGHT 116.f

static uint32_t world_key = 71;
/* The unselected atlas retains the original mixed-climate sampler.
 * A playable world always has an explicit profile, even with a legacy seed. */
static int climate = -1;
void biome_set(int index) {
    climate = (unsigned)index <= BIOME_FROST ? index : -1;
}
int biome_world(void) {
    return climate;
}
enum { ROW_BITS = 6, ROWS = 1 << ROW_BITS };
static Section rows[ROWS];
static float row_z[ROWS];
static unsigned char valid[ROWS];
static int last;

/* One loop off the road, across the trestle, past the falls and home by
 * the next shallow ford. Both the approach cut and the model use the
 * same coordinates, even when the river moves between worlds. */
typedef struct {
    int region;
    bool ready;
    Site sites[SITE_COUNT];
    TrailPoint junction;
    float mine_y, camp_y, rescue_x;
} District;
static District districts[4];
static struct {
    int region, profile;
    bool valid;
    Crosscut cut;
} cuts[4][CROSSCUT_COUNT];
#define BRIDGE_UPSTREAM 132.f

/* Pocket coordinates stay in the same save/map frame as the crates. The
 * downstream end of the climb is a bedding plane split by a single joint. */
#define POCKET_Z0 528.f
#define POCKET_STEP 2400.f
typedef struct {
    int index;
    bool ready;
    float x[11], slot, shoulder, scale, strike;
} Mesa;
static Mesa mesas[4];

/* Inputs are finite. Avoid a libm call in the ARM vertex loop. */
static inline float smaller(float x, float y) {
    return x < y ? x : y;
}
static inline float larger(float x, float y) {
    return x > y ? x : y;
}

void terrain_seed(uint32_t seed) {
    world_key = seed;
    memset(valid, 0, sizeof valid);
    memset(districts, 0, sizeof districts);
    memset(mesas, 0, sizeof mesas);
    memset(cuts, 0, sizeof cuts);
}

static inline float mix(float a, float b, float t) {
    return a + (b - a) * t;
}
/* Keep both operations inside fade even in a size-optimised build. */
static inline __attribute__((always_inline)) float unit(float t) {
    return t < 0 ? 0 : (t > 1 ? 1 : t);
}
static inline __attribute__((always_inline)) float ease(float t) {
    return t * t * (3 - 2 * t);
}
/* Keep one copy of this curve on ARM. Expanding it at every call site
 * costs several KiB even after compression. */
#ifdef __3DS__
__attribute__((noinline))
#endif
static float fade(float t) {
    return ease(unit(t));
}
static inline float rate(float t) {
    return 6 * t * (1 - t);
}

static inline int cell(float x) {
    int i = (int)x;
    return i - (x < (float)i);
}

/* Unsigned coordinate arithmetic keeps the same wrapping convention for
 * both sides of the origin. Use high bits to fit exactly into a float. */
static inline float random_value(uint32_t k) {
    k = (k ^ (k >> 16)) * 0x7feb352du;
    k = (k ^ (k >> 15)) * 0x846ca68bu;
    k ^= k >> 16;
    return (float)(k >> 8) * (1.0f / 8388608.0f) - 1.0f;
}

#define STRIDE_X 0x9e3779b9u
#define STRIDE_Z 0x52dce729u
static inline float knot(int i, uint32_t salt) {
    return random_value((uint32_t)i * STRIDE_Z + (world_key ^ salt));
}

static inline float wave(float z, uint32_t salt) {
    int i = cell(z);
    return mix(knot(i, salt), knot(i + 1, salt), ease(z - (float)i));
}

/* Nearby samples repeatedly use the same four noise corners. The full
 * key already includes the seed, location and octave. Interpolate at
 * the original sample position on each call, even on a hit. */
typedef struct {
    uint32_t key;
    float a, b, c, d;
} Corners;
enum { CORNER_BITS = 6 };
static Corners corners[1 << CORNER_BITS];
static float noise(float x, float z, uint32_t salt) {
    int i = cell(x), j = cell(z);
    uint32_t key = (uint32_t)i * STRIDE_X + (uint32_t)j * STRIDE_Z + (world_key ^ salt);
    float u = ease(x - (float)i), v = ease(z - (float)j);
    Corners *k = &corners[key >> (32 - CORNER_BITS)];
    /* Key zero is both a valid coordinate and the empty-slot marker. */
    if (k->key != key || !key) {
        k->a = random_value(key);
        k->b = random_value(key + STRIDE_X);
        k->c = random_value(key + STRIDE_Z);
        k->d = random_value(key + STRIDE_Z + STRIDE_X);
        k->key = key;
    }
    float a = mix(k->a, k->b, u);
    float b = mix(k->c, k->d, u);
    return mix(a, b, v);
}

static float bend(int i) {
    if (i == 0) return 0;
    float v = knot(i, 0x8d308675u);
    if (i == 1) return 47 + 7 * v;
    /* Several corners lead into long traverses rather than immediately
     * turning back. Keeping the extrema bounded sets a minimum turn radius. */
    float side = ((uint32_t)i & 1u) ? 1.0f : -1.0f;
    return side * (v < -0.60f ? -13.0f : 28.0f + 30.0f * v);
}

static float pass(int i) {
    if (i == 0) return 17;
    float v = knot(i, 0x736f22abu);
    return ((uint32_t)i & 1u) ? 124 + 22 * v : 29 + 15 * v;
}

/* Crossings use the low points of the pass profile. Compare the two
 * neighbouring crossings after shifting them, including at negative z. */
static float crossing(int i) {
    if (i == 0) return 160;
    return 160 + 1280 * (float)i + 58 * knot(i, 0xc30b4197u);
}

float world_ford_z(float z) {
    int i = cell((z - 160) * (1.0f / 1280));
    float a = crossing(i), b = crossing(i + 1);
    return fabsf(z - a) <= fabsf(z - b) ? a : b;
}

static float return_ford(int region) {
    return world_ford_z(region * 3600.f + 1300);
}

static float fan_notch(int district, float sign) {
    return 1000 + 96 * knot(district, sign > 0 ? 0xeb2646adu : 0x24b256efu);
}

float world_fan_z(int district) {
    return district * 3600.f + 96 + fan_notch(district, 1);
}

/* One climbing road on a much broader meandering valley. Easing both the
 * lateral offset and the progress up the pass gives a gentler landing at
 * a turn. Derivatives describe the local tangent plane of the roadbed. */
static const Section *section(float z) {
    if (valid[last] && z == row_z[last]) return &rows[last];
    /* The half-metre bucket only selects a slot. Never quantize terrain
     * coordinates or return data from a colliding row. */
    uint32_t hash = (uint32_t)(int)(z * 2) * STRIDE_X;
    last = hash >> (32 - ROW_BITS);
    Section *cached = &rows[last];
    if (valid[last] && row_z[last] == z) return cached;
    float u = z * (1.0f / 576);
    int i = cell(u);
    float t = u - (float)i;
    float a = i == 0 ? 0 : 98 * knot(i, 0xb14362c5u);
    float b = i == -1 ? 0 : 98 * knot(i + 1, 0xb14362c5u);
    float center = mix(a, b, ease(t));
    float drift = (b - a) * rate(t) * (1.0f / 576);

    u = z * (1.0f / 96);
    i = cell(u);
    t = u - (float)i;
    a = bend(i);
    b = bend(i + 1);
    float x = center + mix(a, b, ease(t));
    float tangent = drift + (b - a) * rate(t) * (1.0f / 96);
    float p = z + 46 * (ease(t) - t);
    float dp = 1 + (46.0f / 96) * (rate(t) - 1);

    u = (p - 160) * (1.0f / 640);
    i = cell(u);
    t = u - (float)i;
    a = pass(i);
    b = pass(i + 1);
    float h = mix(a, b, ease(t));
    float dh = (b - a) * rate(t) * (1.0f / 640);
    u = p * (1.0f / 160);
    i = cell(u);
    t = u - (float)i;
    a = knot(i, 0x76ecf94bu);
    b = knot(i + 1, 0x76ecf94bu);
    h += 3.6f * mix(a, b, ease(t));
    dh += 3.6f * (b - a) * rate(t) * (1.0f / 160);

    float half_width = 19 + 6 * wave(z * (1.0f / 152), 0x1b19cb61u);
    float river = center + 87 + half_width + 1.12f * h + 13 * wave(z * (1.0f / 118), 0x327fa8d1u) +
                  3 * wave(z * (1.0f / 46), 0xea5e31c1u);
    float ford = world_ford_z(z), distance = fabsf(z - ford);
    cached->ford = 1 - fade((distance - 10) * (1.0f / 18));
    cached->apron = 1 - fade((distance - 12) * (1.0f / 88));
    /* Leave enough horizontal room for a truck to drive down to the ford. */
    float clearance = x + half_width + 37 + 2.45f * h - river;
    if (clearance > 0) {
        float weight = cached->apron;
        if (z < ford && distance < BRIDGE_UPSTREAM + 84 && distance > BRIDGE_UPSTREAM - 84 &&
            ford == return_ford(cell(z / 3600))) {
            float dz = fabsf(distance - BRIDGE_UPSTREAM);
            weight = larger(weight, 1 - fade((dz - 8) / 76));
        }
        river += clearance * weight;
    }
    /* Lake basins sit between crossings. Leave the actual ford, the
     * trestle and the haul road untouched. At a bend, widen away from
     * the approach first so an inlet can never eat the climbing line. */
    float phase_z = z - RIM_START;
    int basin = cell(phase_z / RIM_REPEAT);
    float v = phase_z - RIM_REPEAT * basin;
    float edge = smaller(v, RIM_SPAN - v);
    float lake = fade((edge - 93) / 157);
    float swell = lake > 0 ? lake * (38 + 15 * wave(z * .009f, 0xe6319b7fu)) : 0;
    /* Erode only the western shore, preserving the crate inlet, the
     * wash and the far-bank trail across seed and survey changes. */
    cached->shore = half_width + smaller(1.48f * swell, larger(0, river - half_width - x - 66));
    float eye = 400 + 43 * knot(basin, 0x75b6ff2du);
    cached->pool = fade((135 - fabsf(v - eye)) / 55);
    cached->rim = x;
    cached->shelf = h;
    cached->pinch = cached->notch = cached->rampart = 0;
    if (edge > 0) {
        /* Define the whole line once per row. The long climb is broken
         * into climbs and landings, then a pair of opposing notches
         * progressively strips away the buttresses on either side. */
        float split = fade(edge / 164);
        float trace = wave(z * .016f, 0xb4d88c9bu);
        float headland = center + 95 + 17 * wave(z * .006f, 0x79ebc73du) + 9 * trace;
        headland = smaller(river - cached->shore - 24, larger(x + 26, headland));
        cached->rim = mix(x, headland, split);
        float reach = fade((cached->rim - x - 8) / 14);
        float rise = (66 + 10 * knot(basin, 0x98b74df1u)) * fade((edge - 110) / 270);
        float cut = fade((edge - 20) / 90);
        float crown = 2.3f * fade((v - 297) / 14) + 2.8f * fade((v - 343) / 14) +
                      2 * fade((v - 424) / 12) - 7.1f * fade((v - 470) / 58);
        cached->shelf = h + reach * (rise + crown);
        cached->notch = reach * cut;
        cached->pinch = (1 - fade((fabsf(v - 390) - 46) / 92)) * reach;
        cached->rampart = trace;
    }
    float left = river - cached->shore - x - 12;
    cached->road = (TrailPoint){x, h, tangent};
    cached->center = center;
    cached->grade = dp * dh;
    /* A second bench forks away over a kilometre of turns and follows a
     * snowy saddle before coming back down. The first few metres of each
     * fork share the lower road's crossfall to avoid a step at the split. */
    float cycle = z - 96 - 3600.f * cell((z - 96) * (1.f / 3600));
    float leg = smaller(cycle, 2824 - cycle);
    float sign = cycle < 1412 ? 1 : -1;
    float t1 = unit(leg / 1200);
    float offset = 440 * ease(t1);
    float slope = tangent - sign * (440.f / 1200) * rate(t1);
    float t2 = unit((leg - 116) / 1240);
    float summit = 351 + 15 * knot(cell((z - 96) / 3600), 0x28591a3fu);
    cached->crest = cycle - 1412;
    cached->summit = summit;
    float lower = unit((leg - 136) / 400);
    float base = mix(h, 83, ease(lower));
    float base_grade = (1 - ease(lower)) * cached->grade + sign * (83 - h) * rate(lower) / 400;
    float upper = mix(base, summit, ease(t2));
    float upper_grade = (1 - ease(t2)) * base_grade + sign * (summit - base) * rate(t2) / 1240;
    cached->high = (TrailPoint){x - offset, upper, slope};
    cached->high_across = 1 / sqrtf(1 + slope * slope);
    cached->high_cross = upper_grade * slope / (1 + slope * slope);
    cached->separation = offset;
    /* Lift the outer shoulder above the marked pass. Carve a narrow
     * bench that follows its flank through the ribs and reconnects
     * with the high road on the far side of the crest. */
    float phase = unit((leg - 370) / 965);
    float rise = ease(phase), delta = sign * rate(phase) / 965;
    cached->spur = cached->high;
    if (phase > 0) {
        float pos = z * (1.f / 124);
        int ledge = cell(pos);
        float start = knot(ledge, 0x1c754ec3u), end = knot(ledge + 1, 0x1c754ec3u);
        float reach = 238 + 28 * mix(start, end, ease(pos - ledge));
        float ledge_slope =
            slope - delta * reach - rise * (28.f / 124) * (end - start) * rate(pos - ledge);
        float ledge_grade = upper_grade + SPUR_HEIGHT * delta;
        cached->spur = (TrailPoint){x - offset - reach * rise, upper + SPUR_HEIGHT * rise, ledge_slope};
        cached->spur_across = 1 / sqrtf(1 + ledge_slope * ledge_slope);
        cached->spur_cross = ledge_grade * ledge_slope / (1 + ledge_slope * ledge_slope);
    }
    /* One sloping fan of broken rock on either approach. The centre
     * shifts from pass to pass, independently of the track bends. */
    cached->fan = 0;
    if (leg > 820 && leg < 1180) {
        float notch = fan_notch(cell((z - 96) / 3600), sign);
        cached->fan = 1 - fade(fabsf(leg - notch) / 84);
    }
    cached->rise = rise;
    cached->blend = fade((offset - 30) / 180);
    cached->face_scale = 1 / larger(65, offset - 116);
    cached->shoulder_scale = 1 / (70 + 125 * rise);
    cached->across = 1 / sqrtf(1 + tangent * tangent);
    cached->river = river;
    cached->half_width = half_width;
    cached->left_bank = 1 / (left > 160 ? 160 : left);
    row_z[last] = z;
    valid[last] = 1;
    return cached;
}

TrailPoint world_trail(float z) {
    return section(z)->road;
}
TrailPoint world_pass(float z) {
    return section(z)->high;
}
TrailPoint world_spur(float z) {
    return section(z)->spur;
}
static float bank_distance(const Section *s, float x) {
    return x < s->river ? s->river - x - s->shore : x - s->river - s->half_width;
}
bool world_spring_bank(float x, float z) {
    const Section *s = section(z);
    return s->pool > .63f && fabsf(bank_distance(s, x) + 5 + 8 * s->rampart) < 14;
}
float world_rim_x(float z) {
    return section(z)->rim;
}
const char *world_rim_name(void) {
    return climate == BIOME_REDROCK ? "Needleback" : climate == BIOME_FROST ? "Cornice" : "Osprey Rim";
}
TrailPoint nearest_trail(float x, float z) {
    const Section *s = section(z);
    if (x >= s->road.x - .5f * s->separation) return s->road;
    return x < .5f * (s->high.x + s->spur.x) ? s->spur : s->high;
}
float world_river_x(float z) {
    return section(z)->river;
}

/* Populate before taking a pointer into the section cache. Computing
 * these anchors visits several rows that might share a cache index. */
static const District *district(int region) {
    District *d = &districts[(unsigned)region & 3];
    if (d->ready && d->region == region) return d;
    float base = 3600.f * region;
    d->region = region;
    d->ready = true;
    d->rescue_x = world_trail(base + 82).x + 6;
    float z = base + 132;
    float ford = world_ford_z(z);
    if (fabsf(ford - z) < 28) z = ford + (ford < z ? 28 : -28);
    TrailPoint road = world_trail(z);
    /* Keep the portal on the uphill side in narrow parts of the valley. */
    float east = larger(world_trail(z - 12).x, world_trail(z + 12).x) + 16;
    float west = smaller(world_pass(z - 12).x, world_pass(z + 12).x) - 16;
    float x =
        world_river_x(z) - road.x > 78 ? larger(road.x + 30, east) : smaller(world_pass(z).x - 30, west);
    d->sites[SITE_MINE] = (Site){x, z};
    d->mine_y = road.height;

    /* The 96 m bends are offset by half a period in alternate regions. */
    float bend = base + ((region & 1) ? 48 : 0);
    z = bend + 1248;
    d->sites[SITE_TOWER] = (Site){world_spur(z).x - 13, z};
    z = bend + 2208;
    if (fabsf(world_ford_z(z) - z) < 32) z += 96;
    d->sites[SITE_CAVE] = (Site){world_trail(z).x, z};
    z = base + 2976;
    road = world_trail(z);
    d->sites[SITE_CAMP] = (Site){road.x - 24, z};
    d->camp_y = road.height;
    ford = return_ford(region);
    z = ford - BRIDGE_UPSTREAM;
    d->junction = world_trail(z);
    d->sites[SITE_BRIDGE] = (Site){world_river_x(z), z};
    z = ford - 68;
    d->sites[SITE_FALLS] = (Site){world_river_x(z) + 48, z};
    return d;
}

Site site_at(int kind, int region) {
    if ((unsigned)kind >= SITE_COUNT) return (Site){0};
    return district(region)->sites[kind];
}

/* Hold the track clear of the railing at the turn and straight through
 * the falls pullout, even when the river doubles back on those rows. */
static float bank_track(const Site *p, float river, float z) {
    float turn = fade((fabsf(z - p[SITE_BRIDGE].z) - 6) / 18);
    float bend = fade((fabsf(z - p[SITE_FALLS].z) - 13) / 16);
    float x = mix(p[SITE_BRIDGE].x, river, turn) + 36;
    return mix(p[SITE_FALLS].x - 12, x, bend);
}

int world_pocket_near(float z) {
    return cell((z - POCKET_Z0) / POCKET_STEP);
}

static float pocket_z(int p) {
    return POCKET_Z0 + p * POCKET_STEP;
}

/* Compute the control points once, independently of the sampled terrain.
 * A cold lookup can evict a row from the Section cache.
 * A later wash may meet a ford or the trestle. Leave those approaches on
 * the river side of the sandstone, even as the river bends underneath. */
static const Mesa *mesa(int p) {
    Mesa *m = &mesas[(unsigned)p & 3];
    if (m->ready && m->index == p) return m;
    m->index = p;
    m->ready = true;
    float cz = pocket_z(p);
    float ford = world_ford_z(cz) - cz;
    bool crossing = ford > -260 && ford < 370;
    float rim = -1000;
    for (int i = -10; i <= 5; i++) {
        float t = 36.f * i;
        const Section *s = section(cz + t);
        float bank = s->river + s->half_width;
        if (i < 0) {
            float run = fade((t + 332) / 102);
            m->x[-i] = bank + 26 + run * ((crossing ? 90 : 15) + 14 * knot(p * 16 + i, 0x699ee0ecu));
        } else if (!i)
            m->x[0] = bank + 38;
        if (i >= -1 && i <= 1) rim = larger(rim, bank + (crossing ? 108 : 24));
        if (i >= 2) rim = larger(rim, bank + (crossing ? 74 : -1));
    }
    /* Project the wash upstream from the arch, bounding the change in
     * transverse position in both directions. A bend can then be driven
     * at full lock even on banks pushed sideways by the ford apron. */
    for (int i = 9; i > 0; i--)
        m->x[i] = larger(m->x[i], m->x[i + 1] - 31);
    m->x[0] = larger(larger(m->x[0], rim), m->x[2] - 31);
    m->x[1] = m->x[0];
    for (int i = 2; i <= 10; i++)
        m->x[i] = larger(m->x[i], m->x[i - 1] - 31);
    m->slot = 1.5f * cell((m->x[0] + 32 + 5 * knot(p, 0x85fea137u)) / 1.5f + .5f);
    m->shoulder = smaller(34, 23 + 16 * knot(p, 0x358cfa15u));
    m->scale = 1 + .17f * knot(p, 0xc3997bd7u);
    m->strike = p ? .58f * knot(p, 0x3f98b174u) : .31f;
    return m;
}

static const Mesa *near_mesa(float z, float *t) {
    int p = world_pocket_near(z + 370);
    *t = z - pocket_z(p);
    return *t > -370 && *t < 265 ? mesa(p) : NULL;
}

void world_pocket(int pocket, float *x, float *z) {
    if (x) *x = mesa(pocket)->x[0];
    if (z) *z = pocket_z(pocket);
}

static float axis_x(const Mesa *m, float t) {
    if (t < -36) {
        float pos = smaller(-t / 36, 10);
        int i = (int)pos;
        if (i == 10) return m->x[10];
        return mix(m->x[i], m->x[i + 1], ease(pos - i));
    }
    if (t < 60) return mix(m->x[0], m->slot, fade((t - 15) / 45));
    return m->slot + m->shoulder * fade((t - 90) / 40) - 13 * fade((t - 130) / 39);
}

float world_mesa_x(int pocket, float offset) {
    return axis_x(mesa(pocket), offset);
}

TrailPoint world_mesa_line(int pocket, float offset) {
    const Mesa *m = mesa(pocket);
    float x = axis_x(m, offset);
    float dx = axis_x(m, offset + .5f) - axis_x(m, offset - .5f);
    return (TrailPoint){x, world_height(x, pocket_z(pocket) + offset), dx};
}

/* Keep the existing foreshore and the bridge loop completely untouched.
 * At the first ford a low gravel spit leads inland before the walls rise. */
static float sandstone_weight(float dx, float t, float bank, float apron, float run) {
    float buffer = 62 * fade((run + 62) / 42) * fade((BRIDGE_UPSTREAM + 18 - run) / 22);
    float shore = fade((bank - 5 - larger(buffer, 48 * apron)) / 15);
    float side = 1 - fade((fabsf(dx) - (dx > 0 ? 95 : 60)) / 61);
    return shore * side * fade((t + 234) / 85) * fade((265 - t) / 90);
}

float world_redrock(float x, float z) {
    float t;
    const Mesa *m = near_mesa(z, &t);
    if (!m || t < -234) return 0;
    float run = z - district(cell(z / 3600))->sites[SITE_BRIDGE].z;
    const Section *s = section(z);
    float bank = x - s->river - s->half_width;
    if (bank < 5) return 0;
    return sandstone_weight(x - axis_x(m, t), t, bank, s->apron, run);
}

static bool mesa_reserved(float x, float z) {
    float t;
    const Mesa *m = near_mesa(z, &t);
    if (!m || t > 38 || (m->index && t < -175)) return false;
    float dx = x - axis_x(m, t);
    float u = x - m->x[0];
    if (u > 0 && u < 93 && fabsf(t + 31 - .4f * u) < 4) return true;
    return fabsf(dx) < (fabsf(t) < 26 ? 6.f : 3.8f);
}

/* Keep every cut away from the saddle lake, cleft towers and named
 * climbs. Vary the location of the crossing within each watershed. */
static const float cuts_z[CROSSCUT_COUNT] = {584, 918, 1176, 1848, 2094, 2370};

Crosscut world_cut(int district, int index) {
    unsigned slot = (unsigned)district & 3;
    if ((unsigned)index >= CROSSCUT_COUNT || climate < 0) return (Crosscut){0};
    if (cuts[slot][index].valid && cuts[slot][index].region == district &&
        cuts[slot][index].profile == climate)
        return cuts[slot][index].cut;
    uint32_t k = 0x1538dbeu + index * 811u + climate * 179u;
    float z = 3600.f * district + cuts_z[index] + 12 * knot(district, k);
    TrailPoint high = world_pass(z), road = world_trail(z);
    float west = high.x + 5, east = road.x - 5;
    float x = mix(west, east, .5f + .115f * knot(district, k + 37));
    /* Each approach has two 8 m vertically rounded ends. Integrate
     * grade over the remaining run, rather than lerping elevations
     * across a short, potentially vertical join. */
    float grade = (high.height - road.height) / (east - west - 2 * (CUT_HALF + 8));
    float y = high.height - grade * (x - CUT_HALF - west - 8);
    Crosscut c = {x, z, y, west, east, grade};
    cuts[slot][index].region = district;
    cuts[slot][index].profile = climate;
    cuts[slot][index].cut = c;
    cuts[slot][index].valid = true;
    return c;
}

static bool cut_near(float z, float margin, Crosscut *out) {
    if (climate < 0) return false;
    int district = cell(z / 3600);
    float station = z - district * 3600.f;
    if (station < cuts_z[0] - margin - 12 || station > cuts_z[CROSSCUT_COUNT - 1] + margin + 12) return false;
    for (int i = 0; i < CROSSCUT_COUNT; i++) {
        if (fabsf(station - cuts_z[i]) > margin + 12) continue;
        *out = world_cut(district, i);
        return fabsf(z - out->z) <= margin;
    }
    return false;
}

bool world_cut_clear(float x, float z, float margin) {
    Crosscut c;
    if (!cut_near(z, 37 + margin, &c)) return false;
    float dx = fabsf(x - c.x);
    return x > c.west - 6 - margin && x < c.east + 6 + margin &&
           (fabsf(z - c.z) < 6 + margin || dx < 24 + margin);
}

bool world_cut_rail(float x, float z) {
    Crosscut c;
    return cut_near(z, CUT_WIDTH + .9f, &c) && fabsf(z - c.z) > CUT_WIDTH - 1.25f &&
           fabsf(x - c.x) < CUT_HALF + .8f;
}

bool world_cut_below(float x, float y, float z) {
    Crosscut c;
    return cut_near(z, CUT_WIDTH + 3, &c) && fabsf(x - c.x) < CUT_HALF + 1 && y < c.y - 2.6f;
}

static float rounded_run(float u, float length) {
    if (u <= 0) return 0;
    if (u >= length) return length - 8;
    if (u < 8) return u * u / 16;
    if (u > length - 8) return length - 8 - (length - u) * (length - u) / 16;
    return u - 4;
}

static float crosscut(float x, float z, float h, WorldSample *a, bool deck) {
    Crosscut c;
    if (!cut_near(z, 66, &c) || x < c.west - 4 || x > c.east + 4) return h;
    const Section *s = section(z);
    float dx = fabsf(x - c.x), dz = fabsf(z - c.z);
    float shoulder = fade((32 - dx) / 12);
    float width = 5 + 30 * shoulder;
    float weight = 1 - fade((dz - width) / 31);
    if (!weight) return h;
    float join = smaller(x - s->high.x, s->road.x - x);
    /* A bend can carry the road past the end of a cut on either side.
     * Feather that edge too so the outer verge never ends in a step. */
    weight *= fade((join - 2) / 6) * fade((smaller(x - c.west, c.east - x) + 4) / 4);
    if (!weight) return h;
    float run = (x < c.x ? c.x - c.west : c.east - c.x) - CUT_HALF;
    float y = c.y + (x < c.x ? c.grade : -c.grade) * rounded_run(dx - CUT_HALF, run);
    /* Two open mouths lead from the channel to turning shelves. The
     * 8 m drop is recovered in 22 m, for a maximum 55 percent grade.
     * Keep the bed continuous even when sampling the separate deck. */
    bool top = deck && dx <= CUT_HALF && dz <= CUT_WIDTH;
    float trench = top ? 0 : fade((CUT_HALF - dx) / 8) * (1 - fade((dz - 6) / 22));
    y -= 8 * trench;
    if (a) {
        float path = 1 - fade((dz - 2.1f) / 2);
        if (dx < CUT_HALF && !top) path = 1 - fade((dx - 2.4f) / 3);
        a->trail = mix(a->trail, path, weight);
        a->rock = mix(a->rock, .76f * (1 - path), weight);
        a->moisture = mix(a->moisture, .25f, weight);
    }
    return mix(h, y, weight);
}

bool world_reserved(float x, float z) {
    if (world_cut_clear(x, z, 1.5f)) return true;
    const Section *r = section(z);
    if (climate >= 0 && r->rim > r->road.x && fabsf(x - r->rim) < 6) return true;
    if (climate == BIOME_FROST) {
        const Section *s = section(z);
        if (fabsf(s->crest + 68) < 10 && x > s->high.x && x < s->high.x + 74) return true;
    }
    if (mesa_reserved(x, z)) return true;
    const District *d = district(cell(z / 3600));
    const Site *p = d->sites;
    if (fabsf(z - (d->region * 3600.f + 82)) < 4 && fabsf(x - d->rescue_x) < 4) return true;
    if (z > p[SITE_MINE].z - 21 && z < p[SITE_MINE].z + 14 && fabsf(x - p[SITE_MINE].x) < 14)
        return true;
    if (fabsf(z - p[SITE_TOWER].z) < 9 && fabsf(x - p[SITE_TOWER].x) < 12) return true;
    if (fabsf(z - p[SITE_CAVE].z) < 14 && fabsf(x - p[SITE_CAVE].x) < 22) return true;
    float camp = x - p[SITE_CAMP].x;
    if (fabsf(z - p[SITE_CAMP].z) < 7 && camp > -7 && camp < 24) return true;
    if (fabsf(z - p[SITE_FALLS].z) < 16 && fabsf(x - p[SITE_FALLS].x) < 20) return true;
    float run = z - p[SITE_BRIDGE].z;
    if (fabsf(run) < 7 && x > d->junction.x - 3 && x < p[SITE_BRIDGE].x + 49) return true;
    return run > -5 && run < BRIDGE_UPSTREAM && fabsf(x - bank_track(p, world_river_x(z), z)) < 7;
}

/* Liquid water alone has a depth. Ice is terrain, including on the high pass. */
float world_water(float x, float z) {
    (void)x;
    (void)z;
    return 0;
}

/* The range and its exposed joints use the same field. Ridgelines
 * bifurcate between passes, with a glacial trough, exfoliating granite
 * or stair-stepped caprock depending on the save's geology. */
static float highlands(float x, float z, float spur, float rib, float shelf, float jut) {
    if (climate < 0) {
        /* The mixed, unselected survey uses gentler, longer folds. */
        float ridge = fade(1 - .70f * fabsf(noise((x - 115) * .00108f + z * .00061f,
                                                 z * .00121f - (x - 115) * .00071f, 0x133717a7u)) -
                           .52f * fabsf(noise((x - 115) * .00091f - z * .00115f,
                                             z * .00076f + (x - 115) * .00106f, 0xb5a4953fu)));
        return 70 + 435 * ridge + 22 * spur + 9 * rib + 4 * shelf + 46 * ridge * ridge * ridge * jut;
    }
    float a = noise(.0027f * x + .0012f * z, .0021f * z - .0014f * x, 0x133717a7u);
    float b = noise(.0013f * x - .0017f * z, .0011f * z + .0016f * x, 0xb5a4953fu);
    float fold = fabsf(a + .22f * b + .08f * spur);
    float spine = unit(1 - fold * 1.45f);
    float divide = unit(1 - 1.2f * fabsf(b - .18f * spur + .05f * rib));
    if (climate == BIOME_REDROCK) {
        float level = 5.6f * ease(divide) * (.5f + .5f * spine) + .52f * spur + .18f * rib;
        int i = cell(level);
        return 86 + 50 * (i + fade((level - i - .38f) * 3.9f)) +
               106 * fade((jut - .63f) * 3) * spine + 5 * shelf;
    }
    if (climate == BIOME_FROST)
        return 67 + (166 + 402 * divide) * spine * spine + 176 * divide * divide +
               34 * jut + 14 * rib + 4 * shelf;
    float dome = fade((spine + .75f * divide - .62f) * 1.22f);
    return 42 + 168 * divide + dome * (185 + 84 * spine) + (17 + 58 * dome) * jut +
           10 * rib + 3 * shelf;
}

/* Cross the exposed fin on a natural crown. Distances are measured
 * across the route. Keep a tread plus one mesh interval either side
 * of centre intact. At the two ends the crown becomes a broad apron. */
static float rim_cut(const Section *s, float x, float h, float rib, float shelf, float grit,
                     float *track, float *exposure) {
    float dx = x - s->rim, d = fabsf(dx);
    float split = s->rim - s->road.x;
    float throat = s->pinch;
    float width = 6.8f + 1.2f * s->rampart - throat * (3.2f + .7f * s->rampart);
    width += (.72f * rib + .63f * shelf) * (1 - .65f * throat);
    float edge = d - width + .42f * shelf;
    float fall = dx < 0 ? smaller(43, split - 7) : smaller(48, s->river - s->shore - s->rim);
    if (d > fall + 5) return h;
    float marking = (1 - fade((d - 1.45f) / 2)) * fade(split / 7);
    *track = .67f * marking;
    float joint = (1 - fade((d - 3) / 5)) * s->notch;
    *exposure = larger(*exposure, joint);
    float apron = fade((x - s->road.x - 7) * .25f) * fade(split / 9);
    float blend = (1 - fade(edge / larger(5, fall - width))) * apron;
    if (blend <= 0) return h;
    float blocks = fade((s->rampart + .82f * rib + .17f * shelf + .18f) * 1.7f);
    float crest = s->shelf + (.12f + .15f * throat) * grit + .22f * shelf * s->notch;
    /* A diagonal seam across the crown loads one wheel at a time.
     * Different strike directions give each save a cleaner and a
     * rougher side of the same obstacle. */
    if (throat > 0) {
        float dip = climate == BIOME_REDROCK ? .80f : climate == BIOME_PINE ? -.69f : .53f;
        float seam = 2.7f * s->rampart + .11f * dx * dip + .27f * shelf;
        float joint = fade((.31f - fabsf(seam - cell(seam + .5f))) * 5);
        /* Leave the steep entry step clean for a standing restart. */
        crest += fade((throat - .65f) * 3) * joint * (.29f + .08f * dip * dx) * (1 - fade((d - 2) / 3));
        *track *= 1 - .75f * joint * throat;
    }
    float wall = dx < 0 ? (10 + 30 * blocks) * (1 - throat) : 0;
    float skirt = (dx > 0 ? 26 : 14) * (1 - .28f * rib) * (.4f + .6f * throat);
    float shelf_edge = edge + .77f * shelf + .24f * grit;
    float lip = fade(shelf_edge / 4) * .47f + fade((shelf_edge - 4 - rib) / 3) * .53f;
    float relief = (wall - skirt) * lip - 9 * fade((edge - 10 + 2 * shelf) / 5);
    return mix(h, crest + s->notch * relief, blend);
}

/* Grade a haul road down to the bridge and a narrow turning shelf above
 * the far bank. The top of the trestle is a separate driving surface so
 * the water and the two sets of pilings remain visible underneath. */
static float river_loop(const District *d, const Section *s, float x, float z, float h,
                        WorldSample *material, bool deck) {
    Site p = d->sites[SITE_BRIDGE];
    float run = z - p.z, side = fabsf(run), span = fabsf(x - p.x);
    float margin = BRIDGE_LENGTH * .5f;
    if (deck && side <= BRIDGE_WIDTH * .5f && span <= margin) {
        if (material) *material = (WorldSample){BRIDGE_HEIGHT, 1, 0, .35f};
        return BRIDGE_HEIGHT;
    }
    float track = 0;
    if (side < 20 && x < p.x + 64 && x > s->road.x + 7) {
        float weight = (1 - fade((side - 5) / 15)) * fade((x - s->road.x - 7) / 9);
        float entry = d->junction.x + 9;
        float t = unit((x - entry) / (p.x - margin - entry));
        float y = mix(d->junction.height, BRIDGE_HEIGHT, mix(t, ease(t), .60f));
        if (x > p.x) weight *= 1 - fade((span - 43) / 21);
        if (span < margin) y = mix(BRIDGE_HEIGHT, -3.2f, fade((margin - span) / 14));
        h = mix(h, y, weight);
        if (span >= margin) track = 1 - fade((side - 1.8f) / 1.8f);
    }
    if (run > -6 && run < BRIDGE_UPSTREAM - 10 && x > s->river) {
        float lane = fabsf(x - bank_track(d->sites, s->river, z));
        float k = fade((run + 6) / 12) * fade((BRIDGE_UPSTREAM - 10 - run) / 22);
        h = mix(h, BRIDGE_HEIGHT, k * (1 - fade((lane - 5) / 8)));
        track = larger(track, k * .7f * (1 - fade((lane - 1.5f) / 2)));
        Site falls = d->sites[SITE_FALLS];
        float pad = larger(fabsf(x - falls.x), fabsf(z - falls.z));
        h = mix(h, BRIDGE_HEIGHT, 1 - fade((pad - 10) / 10));
    }
    if (material && track > 0) material->trail = larger(material->trail, track);
    return h;
}

/* An alluvial wash cuts three beds of increasing hardness. The hard lips
 * stay level across both walls as the floor climbs out through them. An
 * oblique set of joints splits the high bench into rows of sandstone fins.
 * Reuse the hill noise for erosion and keep extra noise out of wheel queries. */
static float sandstone(const Mesa *m, float x, float t, float dx, float weight, float grit, float shelf,
                       float rib, WorldSample *a) {
    float d = fabsf(dx);
    float floor = 8 + 6 * fade((t + 340) / 65) + 8 * fade((t + 247) / 56);
    float rough = fade((fabsf(t) - 22) / 21);
    float tilt = unit(dx * .08f + .5f) * 2 - 1;
    floor += (.16f + .72f * rough) * shelf + (.065f + .16f * rough) * grit;
    floor += rough * (1.25f * rib + tilt * (.58f + 1.52f * shelf));
    if (t > 27) {
        floor += 12 * fade((t - 27) / 30) + 6 * fade((t - 57) / 32);
        floor += 16 * fade((t - 90) / 37) + 5 * fade((t - 130) / 15);
        /* The joint sits exactly on a 1.5 m vertex column. The two front
         * tyres straddle the notch and can climb either shoulder. */
        float slot = fade((t - 60) / 5) * fade((90 - t) / 5);
        float pinch = 1 - fabsf(t - 75) / 15;
        floor += slot * ((.64f + .36f * pinch) * smaller(1, d / 1.5f) - .52f);
    }
    float lip = fade((t + 185) / 51);
    float width = 8 + 3 * shelf + 2.5f * rib + .64f * grit;
    width = mix(8.4f, width, rough);
    float edge = d - width;
    float exposed = fade((t - 19) / 16);
    float wall = 0;
    if (edge > 0) {
        float ledge = 10 * fade(edge / 4.8f);
        ledge += 13 * fade((edge - 9 + 3 * shelf) / 5);
        ledge += 16 * fade((edge - 20 + 4 * rib) / 6);
        /* Subparallel fins interrupted by transverse fractures. */
        float joint = (x - m->x[0] + m->strike * t + 4 * shelf + 1.7f * rib) / 30;
        float vein = fabsf(joint - cell(joint + .5f));
        float fin = fade((.34f - vein) / .21f) * fade((edge - 17) / 13);
        float stack = fade((.8f + shelf + .55f * rib) * .91f);
        ledge += (11 + 23 * stack) * fin + 9 * stack * fade((edge - 35) / 14);
        /* The lower rim breaks away on the river side of the last pitch. */
        float drop = dx < 0 ? fade((t - 86) / 52) : 0;
        float face = larger(0, 22 + ledge * m->scale - floor) * fade(edge / 2);
        wall = lip * mix(face, -21 * fade(edge / 13), drop);
        wall += lip * fade(edge / 7) * (1.3f * shelf + .19f * grit);
        exposed = larger(exposed, fade(edge * .6f));
    }
    /* A tilted slab breaches all three ledges. Turn just before the
     * arch and cross the exposed bedding to reach the lookout rim. */
    float u = x - m->x[0];
    if (t > -42 && t < 26 && u > 0 && u < 105) {
        float lane = t + 31 - .4f * u;
        float fill = fade((10 - fabsf(lane)) / 6) * fade((105 - u) / 13) * fade(u / 6);
        float progress = unit((u - 5) / 78);
        float grade = 39 * m->scale * mix(progress, ease(progress), .40f);
        float slab = 22 + grade + lane * (.06f + .13f * rib) + .7f * shelf + .17f * grit;
        wall = mix(wall, slab - floor, fill);
        exposed = larger(exposed, fill);
    }
    /* Leave opposing breaches in the outer fins. Grade from the wash
     * floor to each lip so the deep river-side slot also has a way up. */
    if (climate == BIOME_REDROCK && edge > 0) {
        float notch = smaller(fabsf(t + 96), fabsf(t - 115));
        float k = (1 - fade((notch - 5) / 14)) * (1 - fade((edge - 48) / 21));
        float slope = dx < 0 && t > 0 ? -.42f : .72f;
        wall = mix(wall, slope * smaller(edge, 46), k);
    }
    if (a) {
        float rock = unit(.20f + .66f * exposed + .15f * grit + .11f * shelf);
        a->rock = mix(a->rock, rock, weight);
        a->moisture = mix(a->moisture, .10f + .05f * shelf, weight);
    }
    return floor + wall;
}

/* Each 1.2 km band has one ruin. Every third band also has an approach
 * cut through the terraces and a lakeside viaduct. Work in metres from
 * the west end of the crossing, with +Z leading to the gate. */
static Precinct courts[8];
static uint32_t court_seeds[8];
static unsigned court_valid;

Precinct world_precinct(int band) {
    unsigned index = (unsigned)band & 7;
    Precinct *p = courts + index;
    if ((court_valid & (1u << index)) && p->band == band && court_seeds[index] == world_key) return *p;
    court_valid |= 1u << index;
    court_seeds[index] = world_key;
    uint32_t key = world_key ^ ((uint32_t)band * 0x624b7bddu);
    key ^= (key >> 11) * 0xc2b2ae35u;
    *p = (Precinct){.band = band, .key = key};
    float z = 1200.f * band;
    if (band % 3) {
        z += (band % 3 == 1 || band % 3 == -2 ? 265.f : 146.f) + 81 * knot(band, 0xd52a10afu);
        TrailPoint spur = world_spur(z);
        p->x = spur.x - 76 - (key % 21);
        for (int off = -32; off <= 32; off += 4)
            p->x = smaller(p->x, world_spur(z + off).x - 52);
        p->z = z;
        p->y = spur.height + 7;
        p->road = spur.x;
        return *p;
    }
    p->z = z + (band ? 84 + (int)(key % 21) : 96);
    TrailPoint entry = world_trail(p->z);
    p->road = entry.x;
    p->descent = entry.height - GATE_DECK;
    p->x = p->road - 202 - (band ? key % 23 : 0);
    // High districts need extra run to descend from the mountain road
    // to the same water datum. Reserve level ground at both ends.
    if (p->descent > 17) p->x = smaller(p->x, p->road - 150 - 2.85f * p->descent);
    // The viaduct and terrace must stay clear of even the tightest pass.
    for (int off = -52; off <= 216; off += 12)
        p->x = smaller(p->x, world_spur(p->z + off).x - (off < 58 ? 136 : 97));
    p->y = GATE_DECK + 24;
    return *p;
}

float world_gate_line(Precinct p, float v) {
    float mirror = p.key & 1 ? 1 : -1;
    return p.x + mirror * (-6 * fade((v - 9) / 26) + 13 * fade((v - 36) / 34) -
                           11 * fade((v - 73) / 31) + 4 * fade((v - 105) / 22));
}

static float ruins(Precinct p, float x, float z, float h, float grit, float shelf, float rib,
                   WorldSample *a, bool deck) {
    float u = x - p.x, v = z - p.z, w = fabsf(u), t = fabsf(v);
    float blend, cut, road = 0;
    if (p.band % 3) {
        // A short spur to an isolated portico at the edge of the ridge.
        float distance = larger(w - 21, t - 26);
        blend = 1 - fade(distance / 24);
        if (u > 14 && u < p.road - p.x && t < 12) {
            float ramp = fade((p.road - x - 8) / larger(32, p.road - p.x - 32));
            blend = larger(blend, ramp * (1 - fade((t - 4) / 8)));
        }
        if (blend <= 0) return h;
        cut = p.y;
    } else {
        if (u < -87 || v < -80 || v > 248 || x > p.road - 10) return h;
        float mid = world_gate_line(p, v) - p.x;
        float dx = u - mid;
        // Protect the lower shore, then carve two passages through the
        // same jointed bed. The outer one has three sharper lips.
        float split = fade((v - 26) / 22) * fade((112 - v) / 23);
        float outer = dx * (p.key & 1 ? 1 : -1) + 17 * split;
        float side = smaller(fabsf(dx), fabsf(outer));
        float edge = side - 6 + 1.1f * shelf;
        float wall = 8 * fade(edge / 5) + 10 * fade((edge - 10 + 2 * shelf) / 6) +
                     11 * fade((edge - 20 + 4 * rib) / 6);
        float shelfline = 6 * fade((v - 12) / 26) + 9 * fade((v - 44) / 32) + 6 * fade((v - 86) / 25) +
                          3 * fade((v - 111) / 18);
        float lee = split * fade((fabsf(dx) - 4) / 8);
        float pitch = 4 * fade((v - 45) / 9) + 4.5f * fade((v - 64) / 10) + 3 * fade((v - 80) / 7);
        shelfline = mix(shelfline, 6 + pitch, lee);
        float rough = fade((v - 10) / 15) * fade((132 - v) / 15);
        float crest = fade((v - 8) / 14) * fade((150 - v) / 29);
        float canyon = GATE_DECK + shelfline + wall * crest +
                       rough * (.13f * grit + .48f * shelf + 1.1f * rib + lee * .54f * grit);
        float axis = fabsf(u - 80);
        float shore = axis + fade((t - 6) / 24) * (5 * shelf + 6 * rib);
        float basin = (1 - fade((shore - 20) / 14)) * (1 - fade((t - 23 - 8 * shelf) / 23));
        float lake = mix(GATE_DECK + fade((t - 6) / 14) * (3.7f * rib + 1.6f * shelf), -3.6f, basin);
        // Low broken shoreline below the arches. The southern apron
        // descends to a launch beach, with shallows on the opposite bank.
        float strand = fade((t - 9) / 22) * fade((57 - t) / 9) * (1 - fade((axis - 29) / 12));
        float cove = fade((t - 26) / 18);
        float beach = mix(-3.6f, 1.6f + 1.4f * shelf, cove) + fade((axis - 21) / 16) * 8;
        lake = mix(lake, beach, strand);
        if (deck && axis <= 36 && t <= GATE_HALF) lake = GATE_DECK;
        cut = mix(canyon, lake, fade((u - 24) / 16) * fade((128 - v) / 64));
        // Levelling for the colonnade includes one ring of terrain
        // vertices beyond the paving, keeping seams away from the feet.
        float pad = larger(w - 23, fabsf(v - GATE_NORTH) - 28);
        cut = mix(p.y, cut, fade(pad / 18));
        float land = fade((u + 82) / 36) * fade((v + 78) / 32) * fade((245 - v) / 34);
        float west = land * fade((80 - u) / 32);
        float lakebed = fade((u - 10) / 25) * fade((v + 76) / 29) * fade((80 - v) / 35);
        float entry = fade((u - 16) / 20) * (1 - fade((t - 6) / 14));
        blend =
            larger(west, larger(lakebed * fade((145 - u) / 25), entry * fade((p.road - x - 54) / 46)));
        if (u > 117 && p.descent > 17) {
            float approach = fade((u - 120) / (p.road - p.x - 150));
            cut += p.descent * approach;
            blend = larger(blend, entry * fade((p.road - x - 16) / 14));
        }
        if (blend <= 0) return h;
        if (u > 117) cut += fade((u - 117) / 20) * (.18f * grit + .6f * shelf + 1.2f * rib);
        road = u >= 20 ? 1 - fade((t - 1.6f) / 2) : 1 - fade((side - 1.4f) / 2);
        road *= 1 - fade((v - 116) / 15);
    }
    if (a) {
        a->trail = mix(a->trail, .46f * road, blend);
        a->moisture = mix(a->moisture, .23f, blend);
        a->rock = mix(a->rock, .72f + .17f * shelf, blend);
    }
    return mix(h, cut, blend);
}

static float landscape(float x, float z, WorldSample *material, bool deck) {
    const District *sites = district(cell(z / 3600));
    const Section *s = section(z);
    float run = z - sites->sites[SITE_BRIDGE].z;
    bool loop = run > -20 && run < BRIDGE_UPSTREAM - 10;
    float dx = x - s->road.x;
    float d = fabsf(dx);
    float across = d * s->across;
    float bank = bank_distance(s, x);
    if (bank <= 0) {
        if (material) {
            material->trail = material->rock = 0;
            material->moisture = climate == BIOME_REDROCK ? .66f : 1;
        }
        float h = mix(-3.2f, -.30f, s->ford) * fade(-bank * .105f);
        if (climate == BIOME_REDROCK) {
            /* Small perennial springs survive where the streambed cuts
             * below the water table. Both approach fords remain dry. */
            float shore = -bank - 10 - 8 * s->rampart - 28 * (1 - s->pool);
            h = -3.1f * fade((s->pool - .43f) * 3) * fade(shore / 11);
        }
        return loop ? river_loop(sites, s, x, z, h, material, deck) : h;
    }

    /* Project the grade along the tangent to avoid side slope on traverses.
     * Within the bench all larger terrain contributions vanish. Most wheel
     * and suspension queries therefore need only the fine gravel noise. */
    float grit = noise(x * 0.13f + z * 0.077f, z * 0.13f - x * 0.077f, 0xb25342afu);
    float cross = s->grade * s->road.dx_dz * s->across * s->across;
    float bed = dx * cross * (1 - fade((d - 7) * (1.0f / 20)));
    bed += grit * (0.10f * fade(across * 0.45f) + 0.43f * fade((d - 7) * 0.080f));
    if (!material && d <= 7) return s->road.height + bed;

    /* A rolling hillside with successively shorter outcrops, hummocks and
     * wheel-scale bumps. Each scale dies away before reaching the bench. */
    float rib = noise(x * 0.0103f + z * 0.0089f, z * 0.0103f - x * 0.0089f, 0xea0d2973u);
    float shelf = noise(x * 0.029f - z * 0.019f, z * 0.029f + x * 0.019f, 0x548cbac1u);
    const Mesa *m = NULL;
    float t_mesa, mesa_dx = 0, red = 0;
    if (x > s->river && bank > 5) {
        m = near_mesa(z, &t_mesa);
        if (m) {
            /* A cold pocket lookup may have replaced this row. */
            s = section(z);
            mesa_dx = x - axis_x(m, t_mesa);
            red = sandstone_weight(mesa_dx, t_mesa, bank, s->apron, run);
            if (red == 1) {
                /* The canyon completely replaces the underlying hills. */
                if (material) *material = (WorldSample){0};
                return sandstone(m, x, t_mesa, mesa_dx, 1, grit, shelf, rib, material);
            }
        }
    }
    float spur = noise(x * 0.0063f - z * 0.0036f, z * 0.0063f + x * 0.0036f, 0x97f267d5u);
    /* Ribs follow a common strike over hundreds of metres. A separate
     * fracture bends with the bedding so a gently rolling approach can
     * become a distinct wall, then divide into a pair of shorter fins. */
    float jut = fade(1 - 1.18f * fabsf(spur - .20f * rib + .05f * shelf));
    float ramp = fade((d - 9) / 102);
    float verge = fade((d - 7) / 30);
    float cover = .51f - .48f * spur + .13f * rib + .046f * shelf;
    float west = s->center - x;
    float outside = x > s->river ? bank : fabsf(west);
    float relief, exposure = 0;
    float crack = fabsf(spur + .52f * rib + .085f * shelf);
    float apron = fade((d - 12) / 43);
    float foot = fade((outside - 18) / 52);
    float scarp = fade((.46f - crack) * 3.6f) * foot;
    if (climate == BIOME_REDROCK) {
        /* Dunes merge into gently dipping sandstone beds. An inclined
         * leeward face follows a long, rounded windward slope. */
        float wind = x * .012f + z * .019f + .36f * rib + .12f * shelf;
        float phase = wind - cell(wind);
        float dune = smaller(1.43f * phase, 3.33f * (1 - phase));
        float sand = fade((cover - .45f) * 4);
        float fin = scarp * (1 - sand);
        float cap = fade((spur + .23f * rib - .05f) * 5);
        float hoodoo = fade((rib + .28f * shelf - .25f) * 4) * fin;
        relief = (8 * ease(dune) * sand + 1.3f * shelf) * verge +
                 (34 * cap + 8 * rib) * ramp + (36 * fin + 51 * hoodoo) * apron;
        exposure = apron * unit(.9f * cap + 1.38f * fin);
        cover = .84f - .78f * fade((cover - .42f) * 3);
    } else if (climate == BIOME_PINE) {
        /* Streamside meadow, lobes of yellow grass and a broken chain
         * of glacial domes projecting into the valley floor. */
        float u = (dx - 28) / 65, v = (s->crest + 1292) / 86;
        float field = 1 - fade((u * u + v * v - .32f) * 1.65f);
        cover = mix(cover + .24f * (1 - fade(bank / 48)) + .10f * shelf, .23f + .06f * rib, field);
        float dome = scarp * fade((.54f - rib + .12f * shelf) * 2);
        float lip = fade((.37f - crack) * 7);
        exposure = apron * dome * (1 - field);
        relief = (14 * spur + 9 * rib) * ramp + 2.4f * shelf * verge +
                 exposure * (16 + 24 * lip + 5 * shelf);
    } else if (climate == BIOME_FROST) {
        /* Corrugated snow on the trough floor, gathering in the lee of
         * a harder, undercut rib. Only the horizontal caps hold snow. */
        float w = x * .055f - z * .025f + .43f * shelf;
        float drift = fade(1 - 2 * fabsf(w - cell(w + .5f)));
        float ribbed = scarp * (1 - fade((rib - .08f) * 2.3f));
        exposure = apron * ribbed;
        relief = (9 * spur + 6 * rib) * ramp + (1.65f * drift * cover + 2.1f * shelf) * verge +
                 exposure * (24 + 33 * fade((.26f - crack) * 6) + 8 * shelf);
    } else {
        relief = (23 * spur + 15 * rib) * ramp + 3.8f * shelf * verge;
    }
    float h = s->road.height + relief;
    float alpine = fade((fabsf(west) - 79) / 525);
    if (x > s->river) alpine = smaller(alpine, fade((bank - 30) / 520));
    if (climate >= 0) {
        /* Cut a U-shaped longitudinal valley. The two banks move
         * independently. A bowl at the mouth of a hanging valley opens
         * a view through the nearer ridge to the divide behind it. */
        float lip = (climate == BIOME_FROST ? 125 : 152) + 42 * spur + 14 * rib;
        float dike = fade((outside - lip) / (climate == BIOME_REDROCK ? 64 : 101));
        alpine = fade((outside - 61) / 360) * .62f + .38f * dike;
        alpine *= fade((d - 15) / 74);
    }
    if (alpine > 0) h = mix(h, highlands(x, z, spur, rib, shelf, jut), alpine);

    if (west > 68 && s->blend > 0) {
        /* The pass traces the edge of the divide. Set broad slopes
         * relative to the watershed, not to each little steering bend. */
        float lateral = west - s->separation;
        float face = fade((west - 68) * s->face_scale);
        float far = 1 - fade((lateral - 300) / 450);
        float rise = fade((lateral + 8) * s->shoulder_scale);
        float mountain = s->high.height + SPUR_HEIGHT * s->rise * rise + 12 * spur +
                         5 * rib + 3 * shelf + 29 * jut;
        if (climate >= 0) {
            float tooth = fade((.49f - crack) * 3.1f);
            float spire = fade((.3f - crack) * 6) * fade((rib + .2f) * 2);
            float trough = fade((.24f - fabsf(rib + .28f * shelf)) * 5);
            float stride = climate == BIOME_FROST ? 1.4f : climate == BIOME_PINE ? .86f : 1;
            mountain += stride * (54 * tooth + 49 * spire - 39 * trough - 32);
            if (climate == BIOME_REDROCK) {
                float q = mountain * (1.f / 23);
                mountain += 18 * (fade((q - cell(q) - .36f) * 3.5f) - (q - cell(q)));
            }
        }
        h = mix(h, mountain, s->blend * face * far);
    }
    h += bed;
    /* A low gravel fan on both banks makes the ford accessible. */
    if (s->apron > 0 && dx > 7) {
        float weight = s->apron * fade((dx - 7) * (1.0f / 24));
        float meadow = s->road.height;
        if (x > s->river) {
            meadow = 15 + 5 * rib;
            weight *= 1 - fade((bank - 48) * (1.0f / 132));
        }
        h = mix(h, meadow + 1.3f * shelf + 0.30f * grit, weight);
    }
    if (bank < 160) {
        float f = x < s->river ? s->left_bank : 1.0f / 90;
        if (bank * f < 1) h = mix(0.135f * bank, h, ease(bank * f));
        if (climate == BIOME_REDROCK) {
            /* Widen the wash through low, gently sloping stretches only. */
            float flat = (1 - fade((bank - 15) / 36)) * (1 - fade((h - 4) / 12)) * (1 - s->apron) *
                         fade((d - 7) / 32);
            h = mix(h, .017f * bank, flat);
        }
    }
    float hx = x - s->high.x;
    float lateral = fabsf(hx) * s->high_across;
    float width = smaller(94, s->separation - 7);
    if (width > 4 && -dx > 7 && fabsf(hx) < width) {
        float plateau = 1 - fade((fabsf(hx) - 6) / larger(1, width - 6));
        float approach = fade((s->separation - 11) / 22) * fade((-dx - 7) / 4);
        float target = s->high.height + s->high_cross * hx * (1 - fade((fabsf(hx) - 6) / 24));
        target += grit * (.09f + .23f * fade((lateral - 3) / 25));
        h = mix(h, target, plateau * approach);
    }
    /* Carve an exposed traversable shelf back into the massif. The
     * climb has an uphill wall, two benches and a steep valley side.
     * Leave each fork, talus run and the ice-lake access open. */
    if (climate >= 0 && s->separation > 55 && fabsf(hx) < 87) {
        float cut = fade((s->separation - 55) / 96) * (1 - s->fan);
        if (climate == BIOME_FROST && hx > 0)
            cut *= fade((fabsf(s->crest) - 160) / 75);
        float edge = lateral - 5.1f + .87f * shelf;
        float lip = fade(edge / 9) * 13 + fade((edge - 13 + 2 * rib) / 8) * 19;
        float ribbed = fade((rib + .44f * shelf + .58f) * 1.2f);
        float step = hx < 0 ? lip * (.45f + .87f * ribbed) : -lip * (1 + .65f * ribbed);
        float d1 = fabsf(hx);
        float cutaway = (1 - fade((d1 - 27) / 60)) * cut * fade((-dx - 7) / 15);
        float grade = s->high_cross * hx * (1 - fade((d1 - 5) / 14));
        float terrace = s->high.height + grade + step + .17f * grit + .48f * shelf * fade(edge / 4);
        h = mix(h, terrace, cutaway);
        exposure = larger(exposure, cutaway * .88f);
    }
    /* The 4 m bench carries a light dirt tint and extra gravel. Begin
     * lifting its profile only once it clears the marked road's edge. */
    float hint = 0;
    if (s->rise > 0 && hx < 0) {
        float sx = x - s->spur.x;
        float gap = s->high.x - s->spur.x;
        float shoulder = smaller(94, gap - 3);
        if (material)
            hint = .42f * fade((gap - 2) / 6) * (1 - fade((fabsf(sx) * s->spur_across - 1.2f) / 1.4f));
        if (shoulder > 3 && fabsf(sx) < shoulder) {
            float ramp = fade((gap - 6) / 19);
            float u = unit((fabsf(sx) - 2) / (shoulder - 2));
            float cut = 1 - mix(ease(u), u, .45f);
            float target = mix(s->high.height, s->spur.height, fade((gap - 7) / 37));
            target += sx * s->spur_cross * (1 - fade((fabsf(sx) - 3) / 15));
            h = mix(h, target + grit * .19f, ramp * cut);
        }
    }
    if (climate >= 0 && s->rise > .16f) {
        float sx = x - s->spur.x, dist = fabsf(sx);
        if (dist < 72) {
            float gap = s->high.x - s->spur.x;
            float cut = fade((gap - 42) / 91) * (1 - s->fan) * (1 - fade((dist - 20) / 52));
            float knife = fade((s->rise - .68f) * 4) * fade((.52f + rib + .27f * shelf) * 2);
            float edge = dist * s->spur_across - 3.9f + .55f * shelf;
            float step = fade(edge / 7) * 11 + fade((edge - 9 + shelf) / 7) * 16;
            float crown = s->spur.height + sx * s->spur_cross * (1 - fade((dist - 4) / 14));
            crown += .21f * grit + step * (sx > 0 ? -1.45f : .75f - 2.1f * knife);
            h = mix(h, crown, cut);
            exposure = larger(exposure, cut);
        }
    }
    /* Cut the ribs down along the fan. A low-range shortcut opens up
     * between the two benches, without marking a road or removing stones.
     * Blend back into the banks before either roadbed. */
    if (s->fan > 0 && hx < -8 && x > s->spur.x + 6) {
        float run = s->high.x - s->spur.x - 14;
        float t = (-hx - 8) / run;
        float end = smaller(t, 1 - t);
        float f = s->fan * fade(end / .14f);
        float face = mix(s->high.height, s->spur.height, mix(t, ease(t), .53f));
        h = mix(h, face + .32f * grit + end * (6 * rib + 3 * shelf), f);
    }
    /* Build the hillside under the broken rock. The two traverses
     * tie into the bed at their actual heights. Shoulder width grows
     * and shrinks around the outcrops. Leave the lower valley intact. */
    if (climate >= 0 && s->separation > 18 && hx < 42 && x > s->spur.x - 32) {
        float gap = s->high.x - s->spur.x;
        float sx = x - s->spur.x;
        float fork = fracture_fork(s->crest);
        float blend = fade((s->separation - 18) / 12);
        float flank = s->high.height + s->high_cross * hx + .14f * grit;
        if (gap > 0 && hx < 0) {
            float join = fade((gap - 4) / 27);
            float inset = fade((gap - 30) / 50) * fork;
            float run = gap - inset;
            float depth = smaller(-hx - inset, sx);
            float broken = (3.8f * rib + 1.36f * shelf + .51f * grit) * fade(depth / 27);
            /* Integrate a linear change in grade at each lip. Simply
             * fading the height doubles the grade just before the top. */
            float end = smaller(6.f, run * .28f);
            float d0 = larger(0, depth);
            float u = d0 < end ? .5f * d0 * d0 / end : d0 - .5f * end;
            float t = u / (run - end);
            if (sx < -hx - inset) t = 1 - t;
            float face = mix(s->high.height, s->spur.height, t);
            float toe = -hx - inset < sx ? hx : sx;
            float grade = mix(s->high_cross, s->spur_cross, t);
            float cross = grade * toe * (1 - fade((depth - 1) / 12));
            flank = mix(flank, face + broken + cross + .12f * grit, join);
        }
        float toe = larger(hx, -sx);
        float cut = 1 - fade((toe - 8 - fork) / 11);
        cut *= fade((-dx - 9) / 12) * blend;
        float fan = s->fan * fade((smaller(-hx, sx) - 3) / 14);
        h = mix(h, flank, cut * (1 - fan));
        exposure = larger(exposure, cut * .83f);
    }
    /* A hanging lake sits just below each saddle. Keep the ice level
     * across the entire basin, then blend a snowy lip into the far ridge.
     * All road grades are left intact. The pass side is a shallow ramp. */
    if (climate == BIOME_FROST && hx > 6 && fabsf(s->crest) < 260) {
        float u = (x - s->center + 358) / 78, v = s->crest / 155;
        float edge = u * u + v * v - 1 + .13f * rib + .05f * shelf;
        if (edge <= 0 && hx >= 18) {
            if (material) *material = (WorldSample){0, 0, 0, 1};
            return s->summit - 2;
        }
        float k = fade((hx - 6) / 12) * (1 - fade(edge / 1.3f));
        h = mix(h, s->summit - 2 + 2.5f * fade(edge * 2), k);
        /* Overflow from the high tarn freezes in three pitches. Join
         * the level ice inside the lip and taper back into the trough
         * below the last cascade, clear of the saddle approach. */
        float run = x - s->center + 358;
        if (run > 38 && run < 245) {
            float stream = fabsf(s->crest - 22 + 14 * rib + 3 * shelf);
            float half = 10 + 3 * spur + 3 * shelf;
            float join = fade((run - 38) / 21) * fade((245 - run) / 54);
            float lane = join * (1 - fade((stream - half) / 13));
            float drop = 55 * fade((run - 80) / 18) + 29 * fade((run - 118) / 30) +
                         84 * fade((run - 156) / 32);
            float pool = s->summit - 2 - drop + 1.6f * shelf * fade((run - 80) / 21);
            h = mix(h, pool, lane);
            if (lane > .94f) {
                if (material) *material = (WorldSample){0, 0, 0, 1};
                return h;
            }
        }
    }
    float rim_track = 0;
    if (climate >= 0 && s->rim > s->road.x && dx > 0 && x < s->river - s->shore)
        h = rim_cut(s, x, h, rib, shelf, grit, &rim_track, &exposure);
    if (material) {
        if (climate < 0 || s->separation < 24) across = smaller(across, lateral);
        else hint *= .26f;
        material->trail = larger(larger(hint, rim_track), 1 - fade((across - 1.84f) * (1.0f / 1.30f)));
        material->rock = unit(0.13f + 0.73f * alpine + 0.24f * shelf + 0.11f * grit + 0.08f * rib);
        material->moisture = climate >= 0
                                 ? unit(cover)
                                 : unit(.51f - .38f * spur + .30f * rib + .18f * shelf +
                                        .13f * grit + .4f * (1 - fade(bank * .021f)));
        if (climate == BIOME_REDROCK) {
            float cap = fade((spur + .15f * rib - .06f) * 3) * verge;
            float sand = fade((.54f - cover) * 4.5f);
            material->rock = unit((material->rock + .56f * cap) * fade((h - .4f) / 5)) *
                             (1 - .72f * sand);
        }
        material->rock = larger(material->rock, exposure);
        if (climate == BIOME_FROST) material->moisture *= .98f;
    }
    if (m) {
        float inlet = 0;
        if (!m->index && t_mesa < -145)
            inlet = fade((t_mesa + 355) / 44) * fade((-t_mesa - 145) / 45) * fade((bank - 5) / 13) *
                    (1 - fade((fabsf(mesa_dx) - 5) / 20));
        if (red > 0 || inlet > 0) {
            float y = sandstone(m, x, t_mesa, mesa_dx, red, grit, shelf, rib, material);
            h = mix(h, y, larger(red, inlet));
        }
    }
    Site mine = sites->sites[SITE_MINE], camp = sites->sites[SITE_CAMP];
    if (fabsf(z - mine.z) < 18 && d > 7) {
        float pad = larger(fabsf(x - mine.x), fabsf(z - mine.z));
        float k = (1 - fade((pad - 11) / 7)) * fade((d - 7) / 7);
        h = mix(h, sites->mine_y, k);
    }
    if (fabsf(z - camp.z) < 14 && d > 7) {
        float pad = larger(fabsf(x - camp.x), fabsf(z - camp.z));
        h = mix(h, sites->camp_y, (1 - fade((pad - 6) / 8)) * fade((d - 7) / 6));
    }
    if (x < s->spur.x - 8 && x < s->road.x - 8) {
        int band = cell(z / 1200.f);
        float station = z - band * 1200.f;
        if (station < 400) {
            // world_precinct may displace the cached section.
            float clear = s->spur.x - x;
            Precinct p = world_precinct(band);
            float modified = ruins(p, x, z, h, grit, shelf, rib, material, deck);
            h = mix(h, modified, fade((clear - 8) / 10));
        }
        return h;
    }
    return loop ? river_loop(sites, s, x, z, h, material, deck) : h;
}

/* Apply at the final surface, including the separate bed under a bridge.
 * The ice is solid terrain shared by the rendered mesh and all four tyres.
 * In the desert only springs beneath the aqueducts hold standing water. */
static float surface(float x, float z, WorldSample *a, bool deck) {
    float h = landscape(x, z, a, deck);
    if (climate >= 0) h = crosscut(x, z, h, a, deck);
    if (h <= 0 && climate == BIOME_FROST) {
        if (a) *a = (WorldSample){0, 0, 0, 1};
        return 0;
    }
    if (h < 0 && climate == BIOME_REDROCK) {
        const Section *s = section(z);
        if (s->pool > .43f && bank_distance(s, x) < 0) return h;
        int district = cell(z / 3600);
        if (z - district * 3600.f > 180) return 0;
        Precinct p = world_precinct(3 * district);
        float d = larger(fabsf(x - p.x - 80), fabsf(z - p.z));
        return h * (1 - fade((d - 36) / 15));
    }
    return h;
}

float world_height(float x, float z) {
    return surface(x, z, NULL, true);
}

WorldSample world_sample(float x, float z) {
    WorldSample value;
    value.height = surface(x, z, &value, true);
    return value;
}

WorldSample world_ground_sample(float x, float z) {
    WorldSample value;
    value.height = surface(x, z, &value, false);
    return value;
}

/* Use the already sampled ground. Avoid another terrain query per tile.
 * A negative height is open water. The Frost river is solid at zero. */
unsigned habitat_at(float x, float z, WorldSample a) {
    if (a.height < 0) return 0;
    int climate = biome_world();
    if (climate == BIOME_REDROCK) {
        if (a.height < 8.f) {
            if (world_spring_bank(x, z)) return OASIS;
            int band = (int)floorf(z / 1200.f);
            if (!(band % 3) && z - band * 1200.f < 180.f) {
                Precinct p = world_precinct(band);
                if (fabsf(x - p.x - 80) <= 36 && fabsf(z - p.z) <= 54) return OASIS;
            }
        }
        if (a.height < .7f) return FLAT;
        if (world_redrock(x, z) > .5f) return SLOT;
        if (a.height > 180 || a.rock >= .55f) return MESA;
        return a.moisture < .38f ? DUNE : SCRUB;
    }
    if (climate == BIOME_FROST) {
        /* High Country also freezes the stepped stream below the lake.
         * Only the level basin is the habitat for lake specialists. */
        if (surface_ice(a)) return a.height == section(z)->summit - 2 ? LAKE : BLUE;
        if (a.height > 275) return RIME;
        return a.moisture > .48f ? FIR : SNOW;
    }
    if (a.height > 275) return GRANITE;
    if (a.height < 12 && fabsf(x - world_river_x(z)) <= 28) return BANK;
    if (a.moisture < .34f) return MEADOW;
    if (a.moisture < .52f) return PONDEROSA;
    return a.moisture < .74f ? LODGE : ASPEN;
}

const char *biome_name(float x, float z) {
    const Section *s = section(z);
    if (s->notch > .8f && fabsf(x - s->rim) < 6) return world_rim_name();
    unsigned h = habitat_at(x, z, world_sample(x, z));
    if (!h) return climate == BIOME_REDROCK ? "Oasis" : "River";
    return habitat_name(h);
}

static const float crate_x[3] = {-4.f, 4.f, 0.f};
static const float crate_z[3] = {8.f, -6.f, 18.f};
static const int crate_bit[3] = {PART_LIGHT, PART_PAINT, PART_SNORKEL};

void world_crate_spot(int pocket, int index, float *x, float *z, int *item) {
    float cx, cz;
    if ((unsigned)index > 2) index = 0;
    world_pocket(pocket, &cx, &cz);
    if (x) *x = cx + crate_x[index];
    if (z) *z = cz + crate_z[index];
    if (item) *item = crate_bit[index];
}

float world_canyon(float x, float z) {
    float t;
    const Mesa *m = near_mesa(z, &t);
    if (!m || fabsf(t) > 64) return 0;
    float dx = (x - m->x[0]) / 22.f;
    return larger(0, 1 - dx * dx - t * t / 4096.f);
}

float world_bog(float x, float z) {
    if (climate == BIOME_REDROCK || climate == BIOME_FROST) return 0;
    const Section *row = section(z);
    float road = row->road.x, high = row->high.x, spur = row->spur.x;
    float bank = bank_distance(row, x);
    if (bank < 7.f || bank > 26.f) return 0;
    if (fabsf(x - road) < 16.f || fabsf(x - high) < 12.f || fabsf(x - spur) < 10.f) return 0;
    if (fabsf(z - world_ford_z(z)) < 46.f) return 0;
    if (world_canyon(x, z) > .2f) return 0;
    if (world_reserved(x, z)) return 0;
    float n = noise(x * .0075f, z * .0075f, 0x51a0c0deu);
    return fade((n - .22f) * 1.7f);
}

bool world_nearest_crate(float x, float z, float max_dist, unsigned owned, float *ox, float *oz,
                         int *item) {
    int p0 = world_pocket_near(z);
    float best = max_dist * max_dist;
    bool found = false;
    for (int p = p0 - 1; p <= p0 + 1; p++)
        for (int i = 0; i < 3; i++) {
            if (owned & (unsigned)crate_bit[i]) continue;
            float px, pz;
            int bit = 0;
            world_crate_spot(p, i, &px, &pz, &bit);
            float dx = x - px, dz = z - pz, d2 = dx * dx + dz * dz;
            if (d2 >= best) continue;
            best = d2;
            found = true;
            if (ox) *ox = px;
            if (oz) *oz = pz;
            if (item) *item = bit;
        }
    return found;
}

bool world_canyon_blocked(float x, float z) {
    float t;
    const Mesa *m = near_mesa(z, &t);
    if (!m || fabsf(t) > 22) return false;
    float dx = x - m->x[0], a = fabsf(dx) - 7.0f, b = t + 18;
    if (a * a + b * b < 3.05f * 3.05f) return true;
    return fabsf(dx - 28) < 2.4f && fabsf(t + 6) < 2.4f;
}
