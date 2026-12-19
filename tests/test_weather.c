#include "weather.h"
#include "save.h"
#include "surface.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static Weather at(float seconds, float altitude) {
    return weather_at(seconds / DAY_SECONDS, altitude, 71);
}

static void check_day(uint32_t seed, float altitude) {
    Weather p = weather_at(1, altitude, seed);
    int flashes = 0, last = -10000, clear = 0, rain = 0, snow = 0, fog = 0, storm = 0, drying = 0;
    for (int i = 0; i < 60 * DAY_SECONDS; ++i) {
        float day = i / (60.f * DAY_SECONDS);
        Weather w = weather_at(day, altitude, seed);
        float values[] = {w.wetness, w.snow, w.rain, w.snowfall, w.fog, w.cloud, w.storm, w.flash};
        for (int j = 0; j < 8; ++j)
            assert(values[j] >= 0 && values[j] <= 1);
        assert(w.rain + w.snowfall <= 1.000001f);
        assert(fabsf(w.wetness - p.wetness) < .002f && fabsf(w.snow - p.snow) < .002f);
        assert(fabsf(w.rain - p.rain) < .003f && fabsf(w.snowfall - p.snowfall) < .003f);
        assert(fabsf(w.fog - p.fog) < .003f && fabsf(w.cloud - p.cloud) < .003f);
        assert(fabsf(w.flash - p.flash) < .09f);
        if (w.flash > 0) {
            assert(w.storm > .95f);
            if (!p.flash) {
                assert(i - last > 20 * 60);
                flashes++;
                last = i;
            }
        }
        clear += !strcmp(w.name, "Clear");
        rain += !strcmp(w.name, "Rain");
        snow += !strcmp(w.name, "Snow");
        fog += !strcmp(w.name, "Fog");
        storm += !strcmp(w.name, "Storm");
        drying += !strcmp(w.name, "Drying");
        p = w;
    }
    assert(flashes == 2 && clear > 240 * 60 && drying > 80 * 60);
    if (altitude <= 150) assert(fog && rain > 120 * 60 && storm > 40 * 60 && !snow);
    if (altitude >= 310) assert(!rain && snow > 180 * 60);
}

static void terrain(void) {
    Weather start = weather_at(.35f, 20, 71);
    assert(!strcmp(start.name, "Clear") && !start.rain && !start.fog && !start.wetness);
    assert(at(45, 20).fog > .95f && at(45, 330).fog < .2f);
    assert(at(165, 20).rain > 0 && at(165, 330).snowfall > 0);
    assert(at(416, 20).flash > .999f && at(443, 20).flash > .999f);
    assert(at(390, 20).rain > .4f && at(390, 20).wetness < .2f);
    assert(at(485, 20).rain == 0 && at(485, 20).wetness > .95f);
    assert(at(765, 20).rain > 0 && at(765, 330).snowfall > .75f);
    assert(weather_at(385.f / DAY_SECONDS, 20, 1).rain != at(385, 20).rain);

    Weather low = at(430, 20), high = at(430, 330);
    assert(low.rain > .9f && !low.snow && !low.snowfall);
    assert(high.snowfall > .9f && high.snow > .9f && !high.rain);
    assert(high.flash == low.flash && high.storm == low.storm);
    float previous = 0;
    for (int y = 150; y <= 330; ++y) {
        Weather w = at(430, y);
        assert(w.snow >= previous && w.snow - previous < .023f);
        previous = w.snow;
    }

    WorldSample trail = {.height = 20, .trail = 1};
    float grip = 0;
    for (int t = 485; t <= 602; t++) {
        Weather w = at(t, 20);
        Surface s = surface_at(trail, 0, w.wetness, w.snow);
        assert(!w.rain && s.grip >= grip);
        if (t == 530) assert(s.grip < .94f && at(t, 330).snow > .5f);
        grip = s.grip;
    }
    assert(grip == 1 && at(602, 330).snow == 0);
}

static void colours(void) {
    float r = .42f, g = .66f, b = .90f, tr = .92f, tg = .94f, tb = 1;
    weather_tint(at(315, 20), &r, &g, &b, &tr, &tg, &tb);
    assert(r == .42f && b == .90f && tg == .94f);
    Weather storm = at(430, 20);
    weather_tint(storm, &r, &g, &b, &tr, &tg, &tb);
    assert(r < g && g < b && b < .55f && tr > .6f && tg < .85f);
    Vtx sun = {.r = 1, .g = .94f, .b = .76f};
    weather_sky(&sun, 1, storm, r, g, b);
    assert(fabsf(sun.r - r) < .0001f && fabsf(sun.g - g) < .0001f);
    r = .012f;
    g = .016f;
    b = .04f;
    weather_tint(at(765, 330), &r, &g, &b, &tr, &tg, &tb);
    assert(r < .04f && g < .04f && b < .05f);
}

static void precipitation(void) {
    static Vtx v[WEATHER_CAP], shifted[WEATHER_CAP];
    assert(!weather_model(v, at(315, 20), 0, 0, 0, 0));
    for (int height = 20; height <= 420; height += 5) {
        Weather w = at(430, height);
        int n = weather_model(v, w, -7, height, 4, 13);
        assert(n > WEATHER_CAP * .8f && n <= WEATHER_CAP && !(n % 3));
        assert(weather_model(shifted, w, 1017, height, -1020, 269) == n);
        for (int i = 0; i < n; i++) {
            assert(fabsf(v[i].x + 7) < 8.1f && fabsf(v[i].z - 4) < 8.1f);
            assert(fabsf(v[i].y - height) < 8.4f);
            assert(fabsf(v[i].x + 1024 - shifted[i].x) < .001f);
            assert(fabsf(v[i].z - 1024 - shifted[i].z) < .001f);
            assert(v[i].y == shifted[i].y && v[i].b <= 1 && v[i].r > .4f);
        }
        if (height == 20) assert(v[2].y - v[0].y > .2f);
        if (height == 420) assert(v[2].y - v[0].y < .1f);
    }
}

int main(void) {
    uint32_t seeds[] = {0, 1, 71, 12345678, UINT32_MAX};
    float heights[] = {-2, 150, 248, 310, 470};
    for (int i = 0; i < 5; ++i)
        for (int j = 0; j < 5; ++j)
            check_day(seeds[i], heights[j]);
    terrain();
    colours();
    precipitation();
    puts("Weather: 25 full cycles, runoff, snow line, storm light and rebasing passed");
    return 0;
}
