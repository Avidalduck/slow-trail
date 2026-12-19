#include "terrain.h"
#include <math.h>

/* Heights are evaluated directly in world space. A row holds just the
 * longitudinal section of the valley, shared by all the samples at this z.
 * It is a one-row cache for the (single-threaded) mesh builder. */
typedef struct {
    TrailPoint road, high;
    float high_across, high_cross, separation;
    float center, grade, across, river, half_width, left_bank;
    float ford, apron;
} Section;

static uint32_t world_key = 71;
static Section cached;
static float cached_z;
static int ready;

void terrain_seed(uint32_t seed) {
    world_key = seed;
    ready = 0;
}

static inline float mix(float a, float b, float t) {
    return a + (b - a) * t;
}
static inline float unit(float t) {
    return t < 0 ? 0 : (t > 1 ? 1 : t);
}
static inline float ease(float t) {
    return t * t * (3 - 2 * t);
}
static inline float fade(float t) {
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

static float noise(float x, float z, uint32_t salt) {
    int i = cell(x), j = cell(z);
    uint32_t key = (uint32_t)i * STRIDE_X + (uint32_t)j * STRIDE_Z + (world_key ^ salt);
    float u = ease(x - (float)i), v = ease(z - (float)j);
    float a = mix(random_value(key), random_value(key + STRIDE_X), u);
    float b = mix(random_value(key + STRIDE_Z), random_value(key + STRIDE_Z + STRIDE_X), u);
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

/* One climbing road on a much broader meandering valley. Easing both the
 * lateral offset and the progress up the pass gives a gentler landing at
 * a turn. Derivatives describe the local tangent plane of the roadbed. */
static const Section *section(float z) {
    if (ready && z == cached_z) return &cached;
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
    float distance = fabsf(z - world_ford_z(z));
    cached.ford = 1 - fade((distance - 10) * (1.0f / 18));
    cached.apron = 1 - fade((distance - 12) * (1.0f / 88));
    /* Leave enough horizontal room for a truck to drive down to the ford. */
    float clearance = x + half_width + 37 + 2.45f * h - river;
    if (clearance > 0) river += clearance * cached.apron;
    float left = river - half_width - x - 12;
    cached.road = (TrailPoint){x, h, tangent};
    cached.center = center;
    cached.grade = dp * dh;
    /* A second bench forks away over a kilometre of turns and follows a
     * snowy saddle before coming back down. The first few metres of each
     * fork share the lower road's crossfall to avoid a step at the split. */
    float cycle = z - 96 - 3600 * floorf((z - 96) * (1.f / 3600));
    float leg = fminf(cycle, 2824 - cycle);
    float sign = cycle < 1412 ? 1 : -1;
    float t1 = unit(leg / 1200);
    float offset = 440 * ease(t1);
    float slope = tangent - sign * (440.f / 1200) * rate(t1);
    float t2 = unit((leg - 116) / 1240);
    float summit = 351 + 15 * knot(cell((z - 96) / 3600), 0x28591a3fu);
    float lower = unit((leg - 136) / 400);
    float base = mix(h, 83, ease(lower));
    float base_grade = (1 - ease(lower)) * cached.grade + sign * (83 - h) * rate(lower) / 400;
    float upper = mix(base, summit, ease(t2));
    float upper_grade = (1 - ease(t2)) * base_grade + sign * (summit - base) * rate(t2) / 1240;
    cached.high = (TrailPoint){x - offset, upper, slope};
    cached.high_across = 1 / sqrtf(1 + slope * slope);
    cached.high_cross = upper_grade * slope / (1 + slope * slope);
    cached.separation = offset;
    cached.across = 1 / sqrtf(1 + tangent * tangent);
    cached.river = river;
    cached.half_width = half_width;
    cached.left_bank = 1 / (left > 160 ? 160 : left);
    cached_z = z;
    ready = 1;
    return &cached;
}

TrailPoint world_trail(float z) {
    return section(z)->road;
}
TrailPoint world_pass(float z) {
    return section(z)->high;
}
TrailPoint nearest_trail(float x, float z) {
    const Section *s = section(z);
    return x < s->road.x - .5f * s->separation ? s->high : s->road;
}
float world_river_x(float z) {
    return section(z)->river;
}

/* The valley has a common water datum. Render the same plane through
 * depressions in the high country to reveal small outlying lakes. */
float world_water(float x, float z) {
    (void)x;
    (void)z;
    return 0;
}

/* The intersection of two oblique, folded fields gives a summit. Bending
 * the fold lines with smaller-scale noise breaks them into spurs and
 * gullies, with relief diminishing into the grassy valley. */
static float highlands(float x, float z, float spur, float rib, float shelf) {
    float a = noise(x * 0.00186f + z * 0.00107f, z * 0.00236f - x * 0.00136f, 0x133717a7u);
    float b = noise(x * 0.00171f - z * 0.00229f, z * 0.00150f + x * 0.0020f, 0xb5a4953fu);
    float ridge = unit(1 - 0.89f * fabsf(a + 0.14f * spur) - 0.63f * fabsf(b + 0.10f * rib));
    /* Ease the knife edges into small traversable snowfields. */
    float cap = unit((ridge - .76f) / .24f);
    ridge += .24f * cap * cap * (1 - cap);
    return 45 + 414 * ridge * ridge + 49 * spur + 19 * rib + 8 * shelf;
}

static inline float surface(float x, float z, WorldSample *material) {
    const Section *s = section(z);
    float dx = x - s->road.x;
    float d = fabsf(dx);
    float across = d * s->across;
    float bank = fabsf(x - s->river) - s->half_width;
    if (bank <= 0) {
        if (material) {
            material->trail = material->rock = 0;
            material->moisture = 1;
        }
        return mix(-3.2f, -0.30f, s->ford) * fade(-bank * 0.105f);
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
    float spur = noise(x * 0.0063f - z * 0.0036f, z * 0.0063f + x * 0.0036f, 0x97f267d5u);
    float rib = noise(x * 0.0103f + z * 0.0089f, z * 0.0103f - x * 0.0089f, 0xea0d2973u);
    float shelf = noise(x * 0.029f - z * 0.019f, z * 0.029f + x * 0.019f, 0x548cbac1u);
    float ramp = fade((d - 9) * (1.0f / 102));
    float h = s->road.height + (23 * spur + 15 * rib) * ramp;
    h += 3.8f * shelf * fade((d - 7) * (1.0f / 30));
    float alpine = fade((fabsf(x - s->center) - 79) * (1.0f / 348));
    if (alpine > 0) h = mix(h, highlands(x, z, spur, rib, shelf), alpine);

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
    }
    float hx = x - s->high.x;
    float lateral = fabsf(hx) * s->high_across;
    float width = fminf(198, s->separation - 7);
    if (width > 4 && -dx > 7 && fabsf(hx) < width) {
        float plateau = 1 - fade((fabsf(hx) - 6) / fmaxf(1, width - 6));
        float approach = fade((s->separation - 11) / 22) * fade((-dx - 7) / 4);
        float target = s->high.height + s->high_cross * hx * (1 - fade((fabsf(hx) - 6) / 24));
        target += grit * (.09f + .23f * fade((lateral - 3) / 25));
        h = mix(h, target, plateau * approach);
    }
    if (material) {
        across = fminf(across, lateral);
        material->trail = 1 - fade((across - 1.84f) * (1.0f / 1.30f));
        material->rock = unit(0.13f + 0.73f * alpine + 0.24f * shelf + 0.11f * grit + 0.08f * rib);
        material->moisture = unit(0.51f - 0.38f * spur + 0.30f * rib + 0.18f * shelf + 0.13f * grit +
                                  0.4f * (1 - fade(bank * 0.021f)));
    }
    return h;
}

float world_height(float x, float z) {
    return surface(x, z, 0);
}

WorldSample world_sample(float x, float z) {
    WorldSample value;
    value.height = surface(x, z, &value);
    return value;
}
