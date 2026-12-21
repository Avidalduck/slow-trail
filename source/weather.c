#include "weather.h"
#include "save.h" /* DAY_SECONDS */

static inline float unit(float x) {
    return x < 0 ? 0 : x > 1 ? 1 : x;
}

static float ramp(float x, float a, float b) {
    float u = unit((x - a) / (b - a));
    return u * u * (3 - 2 * u);
}

/* Rise from a to b, hold, then fall from c to d. */
static float window(float x, float a, float b, float c, float d) {
    return x < b ? ramp(x, a, b) : 1 - ramp(x, c, d);
}

Weather weather_at(float day, float altitude, uint32_t seed) {
    /* Separate five-bit offsets keep the fronts apart for every seed. Each
     * envelope ends before midnight, including the last melt. */
    uint32_t k = (seed ^ (seed >> 16)) * 0x7feb352du;
    k = (k ^ (k >> 15)) * 0x846ca68bu;
    k ^= k >> 16;
    float t = day * DAY_SECONDS;
    float dawn = t - (k & 31);
    float morning = t - (116 + ((k >> 5) & 31));
    float afternoon = t - (364 + ((k >> 10) & 31));
    float night = t - (698 + ((k >> 15) & 31));
    float lift = ramp(altitude, 90, 300);
    float valley = 1 - ramp(altitude, 65, 220);
    Weather w = {0};

    /* Cold air pools along the river at dawn. The morning shower and
     * night bank intensify on the hills, with a lower freezing level at
     * night. A deeper afternoon cell reaches the whole valley. */
    float shower = window(morning, 0, 14, 40, 60);
    float front = window(afternoon, 0, 20, 90, 110);
    float bank = window(night, 0, 18, 48, 68);
    w.storm = window(afternoon, 22, 40, 68, 84);
    w.cloud = .76f * window(morning, -20, 2, 45, 77) + window(afternoon, -30, 6, 87, 134) +
              (.51f + .40f * lift) * window(night, -20, 4, 55, 82);
    w.fog = window(dawn, 0, 22, 54, 90) * (.18f + .82f * valley) + shower * (.21f + .48f * lift) +
            front * (.19f + .25f * lift) + .29f * w.storm +
            window(afternoon, 84, 110, 118, 161) * (.09f + .56f * valley) + bank * (.18f + .61f * lift);

    float precip = (.47f + .28f * lift) * shower + (.55f + .08f * lift) * front + .37f * w.storm +
                   (.24f + .57f * lift) * bank;
    float freezing = morning < 160 ? 194 : afternoon < 235 ? 233 : 178;
    int climate = biome_world();
    float ice = climate < 0 ? ramp(altitude, freezing, freezing + 68) : climate == BIOME_FROST;
    if (climate == BIOME_REDROCK) {
        /* Brief downpours at the oasis, dust haze on the open flats. */
        precip *= .28f + .55f * w.storm;
        w.fog *= .42f;
        w.cloud *= .72f;
    }
    w.rain = precip * (1 - ice);
    w.snowfall = precip * ice;

    /* A slower envelope reproduces the same damp track or melting snow
     * after resting, loading a save or driving back down from the pass. */
    float cover = (.62f + .22f * lift) * window(morning, 3, 36, 58, 145) +
                  window(afternoon, 4, 53, 108, 226) +
                  (.37f + .49f * lift) * window(night, 3, 42, 66, 162);
    if (climate == BIOME_REDROCK) cover *= .26f;
    w.snow = cover * ice;
    w.wetness = cover * (1 - .76f * ice);

    /* Two spaced, softly fading sheet-lightning pulses per day. */
    float strike = afternoon - (62 + ((k >> 20) & 7));
    w.flash = window(afternoon, 40.7f, 41, 41, 41.9f) + window(strike, -.3f, 0, 0, .9f);
    if (w.snowfall > w.rain && w.snowfall > .03f)
        w.name = "Snow";
    else if (w.storm > .15f)
        w.name = "Storm";
    else if (w.rain > .03f)
        w.name = "Rain";
    else if (w.fog > .25f)
        w.name = "Fog";
    else if (cover > .06f)
        w.name = "Drying";
    else if (w.cloud > .08f)
        w.name = "Cloudy";
    else
        w.name = "Clear";
    return w;
}

static inline float mix(float a, float b, float u) {
    return a + (b - a) * u;
}

void weather_tint(Weather w, float *sr, float *sg, float *sb, float *tr, float *tg, float *tb) {
    /* Keep night fog dark. Desaturate against the current horizon rather
     * than interpolating to a fixed daytime grey. */
    float haze = unit(w.cloud + w.fog);
    float light = .25f * *sr + .6f * *sg + .15f * *sb;
    float shade = 1 - .18f * w.cloud - .29f * w.storm + .21f * w.fog + .17f * w.snowfall;
    float grey = light * shade;
    float flash = .14f * w.flash;
    *sr = unit(mix(*sr, grey * .89f, haze) + flash);
    *sg = unit(mix(*sg, grey, haze) + flash);
    *sb = unit(mix(*sb, grey * 1.10f, haze) + flash);
    float dim = .13f * w.cloud + .10f * w.storm + .05f * w.wetness;
    *tr = unit(*tr * (1 - dim) + .55f * flash);
    *tg = unit(*tg * (1 - .81f * dim) + .60f * flash);
    *tb = unit(*tb * (1 - .46f * dim) + .65f * flash);
}

void weather_sky(Vtx *v, int n, Weather w, float sr, float sg, float sb) {
    /* Bring the zenith, stars and discs under the same cloud layer as
     * the horizon. Vertices already on the horizon retain its exact hue. */
    float cover = unit(w.cloud + .69f * w.fog);
    if (cover == 0) return;
    for (int i = 0; i < n; i++) {
        v[i].r = mix(v[i].r, sr, cover);
        v[i].g = mix(v[i].g, sg, cover);
        v[i].b = mix(v[i].b, sb, cover);
    }
}

/* The origin moves by multiples of 1024 m. Folding each particle into a
 * 16 m cube about the eye keeps drift continuous through those rebases.
 * Truncation plus a correction avoids a library floorf per coordinate. */
static inline float wrap(float x) {
    x += 8;
    int cell = (int)(x * (1.f / 16));
    return x - 16.f * (cell - (x < 16.f * cell)) - 8;
}

static inline float random_unit(uint32_t *s) {
    *s = *s * 1664525u + 1013904223u;
    return (float)(*s >> 16) * (1.f / 65536);
}

static int particles(Vtx *v, int n, float amount, bool flakes, float cx, float cy, float cz,
                     float time) {
    int count = (int)(amount * (WEATHER_CAP / 3));
    uint32_t state = flakes ? 1789 : 9127;
    /* Repeat motion every 256 s. Speeds are multiples of 16 / 256 m/s
     * so the repeat doesn't introduce a discontinuity. */
    for (int i = 0; i < count; i++) {
        float x = 16 * random_unit(&state);
        float y = 16 * random_unit(&state);
        float z = 16 * random_unit(&state);
        float u = random_unit(&state);
        float speed = flakes ? 1 + ((state >> 8) & 15) * .0625f : 9 + ((state >> 8) & 63) * .0625f;
        float dx = wrap(x + time * (flakes ? .625f : 2.f) - cx);
        float dz = wrap(z + time * (flakes ? .25f : .75f) - cz);
        float dy = wrap(y - time * speed - cy);
        if (dx * dx + dz * dz < 4) continue;
        float width = flakes ? .0058f : .0024f;
        float height = flakes ? .054f + .045f * u : .22f + .13f * u;
        float drift = flakes ? 0 : .18f * height;
        float light = flakes ? .85f + .15f * u : .65f + .26f * u;
        x = cx + dx;
        y = cy + dy;
        z = cz + dz;
        /* Tangential base facing the eye. Width scales with distance
         * so even nearby streaks stay around one pixel on the top LCD. */
        n = mesh_tri(v, n, WEATHER_CAP, x - width * dz, y, z + width * dx, x + width * dz, y,
                     z - width * dx, x - drift, y + height, z - .375f * drift,
                     light * (flakes ? .94f : .74f), light * (flakes ? .97f : .88f), light, 1);
    }
    return n;
}

int weather_model(Vtx *v, Weather w, float cx, float cy, float cz, float time) {
    if (w.rain + w.snowfall <= 0) return 0;
    time -= 256 * (int)(time / 256);
    int n = particles(v, 0, w.rain, false, cx, cy, cz, time);
    return particles(v, n, w.snowfall, true, cx, cy, cz, time);
}
