#include "chart.h"
#include "station.h"
#include "fractures.h"
#include "survey.h"
#include "trip.h"
#include "ui.h"
#include <stdio.h>
#include <math.h>

static C3D_Tex paper;
static AtlasView eye;
static float mx, my, scale, half_w, half_h;
static bool large;
bool chart_init(void) {
    if (!C3D_TexInit(&paper, ATLAS_SIZE, ATLAS_SIZE, GPU_RGBA8)) return false;
    C3D_TexSetFilter(&paper, GPU_LINEAR, GPU_LINEAR);
    C3D_TexSetWrap(&paper, GPU_REPEAT, GPU_REPEAT);
    return true;
}
void chart_free(void) {
    if (paper.data) C3D_TexDelete(&paper);
}
static float xat(float x) {
    return mx - (x - eye.x) * scale;
}
static float yat(float z) {
    return my - (z - eye.z) * scale;
}
static bool inside(float x, float y, int margin) {
    return fabsf(x - mx) < half_w - margin && fabsf(y - my) < half_h - margin;
}
static void arrow(float x, float y, float yaw, u32 color) {
    float dx = -sinf(yaw), dy = -cosf(yaw);
    for (int i = 0; i < 2; ++i) {
        int s = (large ? 9 : 7) - i * 2;
        u32 c = i ? color : INK;
        C2D_DrawTriangle(x + dx * s * 1.5f, y + dy * s * 1.5f, c, x - dx * s + dy * s,
                         y - dy * s - dx * s, c, x - dx * s - dy * s, y - dy * s + dx * s, c,
                         .74f + .04f * i);
    }
}
static void point(float x, float y, bool hidden, u32 color) {
    C2D_DrawCircleSolid(x, y, .46f, 7, INK);
    if (hidden) {
        label(x - 6, y - 8, 12, .5f, GOLD, "?", true);
    } else {
        C2D_DrawCircleSolid(x, y, .48f, 5, color);
        C2D_DrawCircleSolid(x, y, .49f, 2, INK);
    }
}
static void stroke(Site a, Site b, u32 ink, float weight, bool outline) {
    float x = xat(a.x), y = yat(a.z), x1 = xat(b.x), y1 = yat(b.z);
    if (!inside(x, y, 2) || !inside(x1, y1, 2) || survey_light(a.x, a.z) < .3f ||
        survey_light(b.x, b.z) < .3f)
        return;
    if (outline) C2D_DrawLine(x, y, INK, x1, y1, INK, weight + 1.7f, .22f);
    C2D_DrawLine(x, y, ink, x1, y1, ink, weight, .26f);
}
static void roads(void) {
    int steps = large ? 42 : 24;
    float half = half_h / scale;
    Site prev[4] = {0}, other = {0};
    for (int j = 0; j <= steps; j++) {
        float z = eye.z + half * (1 - 2.f * j / steps);
        float track = world_trail(z).x, pass = world_pass(z).x, spur = world_spur(z).x;
        float rim = world_rim_x(z);
        /* At driving scale show the cleft, never a gold line straight
         * into the tower. Keep the unmarked cross-slope gaps to discover. */
        float fork = scale > .16f ? fracture_fork(fracture_crest(z)) : 0;
        Site row[] = {{track, z}, {pass - fork, z}, {spur, z}, {rim, z}};
        Site branch = {pass + fork, z};
        if (j && (fork > 0 || prev[1].x != other.x))
            stroke(other, branch, GOLD, 1.9f, true);
        other = branch;
        for (int r = 0; r < 4; r++) {
            bool open = !r || (r == 1 && track - pass > 4) ||
                        (r == 2 && pass - spur > 6 && (j & 1)) || (r == 3 && rim - track > 4);
            if (j && open)
                stroke(prev[r], row[r],
                       r == 0   ? PAPER
                       : r == 1 ? GOLD
                       : r == 2 ? RUST
                                : hud_rgb(81, 225, 207),
                       r == 2 ? 1.6f : 2.2f, r != 2);
            prev[r] = row[r];
        }
    }
    for (int d = (int)floorf((eye.z - half) / 3600); d <= (int)floorf((eye.z + half) / 3600); d++)
        for (int i = 0; i < CROSSCUT_COUNT; i++) {
            Crosscut c = world_cut(d, i);
            if (fabsf(c.z - eye.z) > half || c.east <= c.west) continue;
            float step = (c.east - c.west + 10) / 24;
            for (int j = 0; j < 24; j++) {
                float x = c.west - 5 + j * step;
                stroke((Site){x, c.z}, (Site){x + step, c.z}, PAPER, 1.5f, true);
            }
            stroke((Site){c.x - CUT_HALF, c.z}, (Site){c.x + CUT_HALF, c.z}, GOLD, 3, true);
            for (int sign = -1; sign <= 1; sign += 2)
                stroke((Site){c.x, c.z + 5 * sign}, (Site){c.x, c.z + 28 * sign},
                       hud_rgb(81, 225, 207), 1.8f, true);
        }
    float ford = world_ford_z(eye.z), x = world_river_x(ford), road = world_trail(ford).x;
    if (fabsf(yat(ford) - my) < half_h) {
        for (int j = 0; j < 16; j += 2)
            stroke((Site){road + (x - road) * j / 16, ford},
                   (Site){road + (x - road) * (j + 1) / 16, ford}, PAPER, 2, false);
        if (inside(xat(x), yat(ford), 9) && survey_light(x, ford) > .7f)
            C2D_DrawRectSolid(xat(x) - 6, yat(ford) - 2, .35f, 12, 4, GOLD);
    }
}
static void place_name(float x, float y, const char *name, const Bearing *driver) {
    if (!large || x < 55 || x > 345 || y < 36 || y > 209) return;
    float tx = xat(driver->car->x), ty = yat(driver->car->z);
    float label_y = y - 30;
    if (label_y < 29 || (fabsf(x - tx) < 66 && fabsf(label_y + 9 - ty) < 26)) label_y = y + 12;
    if (label_y > 194 || (fabsf(x - tx) < 66 && fabsf(label_y + 9 - ty) < 24)) return;
    C2D_DrawRectSolid(x - 51, label_y, .5f, 102, 18, INK);
    label(x - 50, label_y + 2, 100, .45f, PAPER, name, true);
}
static void cabin_icon(float x, float y, float depth, u32 roof) {
    C2D_DrawRectSolid(x - 6, y - 3, depth, 12, 10, INK);
    C2D_DrawRectSolid(x - 4, y - 3, depth + .01f, 8, 8, PAPER);
    C2D_DrawRectSolid(x - 1, y + 1, depth + .02f, 3, 5, INK);
    C2D_DrawTriangle(x - 8, y - 2, roof, x, y - 9, roof, x + 8, y - 2, roof, depth + .03f);
}
static void features(const Bearing *driver) {
    float half = half_h / scale;
    int first = (int)floorf((eye.z - half - 24) / 300);
    for (int i = first; i <= first + 1 + (int)(2 * half / 300); ++i) {
        float z = 24 + i * 300.f, x = world_trail(z).x - 11;
        float px = xat(x), py = yat(z);
        if (!inside(px, py, 8) || survey_light(x, z) < .73f) continue;
        cabin_icon(px, py, .40f, RUST);
    }
    /* In the field, only hint at sites on the edge of explored land. */
    int district = (int)floorf((eye.z + 350) / 3600);
    for (int region = district - 1; region <= district + 1; region++) {
        if (fabsf(eye.z - (region * 3600.f + 1450.f)) > half + 1800.f) continue;
        for (int k = 0; k < SITE_COUNT; k++) {
            Site p = site_at(k, region);
            float x = xat(p.x), y = yat(p.z);
            if (!inside(x, y, 10) || survey_light(p.x, p.z) < .02f) continue;
            bool seen = survey_seen(p.x, p.z);
            point(x, y, !seen, PAPER);
            if (seen) place_name(x, y, place_title(k), driver);
        }
    }
    /* Off-route sanctuaries only appear where the driver has scouted. */
    int band = (int)floorf(eye.z / 1200);
    for (int i = band - 2; i <= band + 2; i++) {
        if (!(i % 3)) continue;
        Precinct p = world_precinct(i);
        float x = xat(p.x), y = yat(p.z);
        if (!inside(x, y, 10) || survey_light(p.x, p.z) < .02f) continue;
        bool known = survey_seen(p.x, p.z);
        point(x, y, !known, PAPER);
        if (known) {
            static const char *const name[] = {"Twin Gates", "Stoa", "Sun Gate"};
            place_name(x, y,
                       biome_world() == BIOME_PINE    ? "Timber mill"
                       : biome_world() == BIOME_FROST ? "Polar station"
                                                      : name[p.key % 3],
                       driver);
        }
    }
    for (int line = 0; line < TRAIL_COUNT; line++) {
        Trailhead h = trailhead_near(line, eye.z);
        Site gate = trailhead_at(h, 0);
        if (fabsf(eye.z - gate.z) > half + 200 || fabsf(eye.x - gate.x) > half_w / scale + 400) continue;
        /* An interrupted rust line follows the known portion of the crawl.
         * The wash also has a fork just beyond the first cabin. */
        for (int j = line == CRAWL_PRIMER ? -12 : 0; j < (line == MARBLE_PASS ? 56 : 20); j += 2) {
            float step = j < 0 ? 1.f / 12 : line == MARBLE_PASS ? 1.f / 56 : .05f;
            stroke(trailhead_at(h, j * step), trailhead_at(h, (j + 1) * step), RUST, large ? 3 : 2,
                   false);
        }
        if (line == CRAWL_MESA) {
            for (int j = -332; j < 40; j += 20) {
                float cz = gate.z - 40;
                stroke((Site){world_mesa_x(h.region, j), cz + j},
                       (Site){world_mesa_x(h.region, j + 10), cz + j + 10}, RUST, 2, false);
            }
        }
        float x = xat(gate.x), y = yat(gate.z);
        if (!inside(x, y, 10)) continue;
        bool known = survey_seen(gate.x, gate.z);
        point(x, y, !known, PAPER);
        if (known) place_name(x, y, world_crawl_name(line), driver);
    }
}
static void constrain(float *x, float *y) {
    float k = fmaxf(1, fmaxf(fabsf(*x - mx) / (half_w - 12), fabsf(*y - my) / (half_h - 12)));
    *x = mx + (*x - mx) / k;
    *y = my + (*y - my) / k;
}
static void pump_icon(float x, float y, bool focus) {
    u32 blue = hud_rgb(20, 105, 138);
    C2D_DrawCircleSolid(x, y, .58f, focus ? 11 : 9, focus ? GOLD : INK);
    C2D_DrawCircleSolid(x, y, .59f, focus ? 9.5f : 8, blue);
    C2D_DrawRectSolid(x - 4, y - 5, .60f, 7, 10, PAPER);
    C2D_DrawRectSolid(x - 3, y - 4, .61f, 5, 3, blue);
    C2D_DrawRectSolid(x - 5, y + 4, .60f, 9, 2, PAPER);
    C2D_DrawRectSolid(x + 2, y + 1, .60f, 4, 2, PAPER);
    C2D_DrawRectSolid(x + 5, y - 3, .60f, 1, 5, PAPER);
    C2D_DrawRectSolid(x + 4, y - 4, .60f, 2, 2, PAPER);
}
static void pumps(const Bearing *b) {
    float half = half_h / scale;
    for (int i = station_index(eye.z - half); i <= station_index(eye.z + half); ++i) {
        if (b->locate && i == b->pump) continue;
        Site p = station_at(i);
        float x = xat(p.x) + 10, y = yat(p.z);
        if (inside(x, y, 10)) pump_icon(x, y, false);
    }
    if (!b->locate) return;
    Site p = station_at(b->pump);
    float x = xat(p.x), y = yat(p.z);
    if (hypotf(x - xat(b->car->x), y - yat(b->car->z)) < 22) x += 20;
    constrain(&x, &y);
    pump_icon(x, y, true);
}
void chart_draw(AtlasView view, bool big, const Bearing *b) {
    eye = view;
    large = big;
    mx = big ? 200 : 98;
    my = big ? 120 : 101;
    half_w = big ? 200 : 92;
    half_h = big ? 120 : 72;
    int w = big ? 120 : 92, h = 72;
    float pixels = half_w * 2 / w;
    scale = pixels / view.stride;
    if (paper.data) {
        if (atlas_update(paper.data, eye)) C3D_TexFlush(&paper);
        /* Restrict coordinates to a single repeat plus the visible width
         * to keep the PICA's 24-bit floats precise in distant districts. */
        float u = (-eye.x / view.stride - w * .5f) / ATLAS_SIZE,
              v = (eye.z / view.stride + h * .5f) / ATLAS_SIZE;
        u -= floorf(u);
        v -= floorf(v - 1);
        Tex3DS_SubTexture box = {w, h, u, v, u + w / (float)ATLAS_SIZE, v - h / (float)ATLAS_SIZE};
        C2D_DrawImageAt((C2D_Image){&paper, &box}, mx - half_w, my - half_h, .12f, NULL, pixels, pixels);
    } else {
        C2D_DrawRectSolid(mx - half_w, my - half_h, .12f, half_w * 2, half_h * 2, HAZE);
    }
    roads();
    features(b);
    for (int i = 0; i < b->points; i++) {
        float x = xat(b->path_x[i]), y = yat(b->path_z[i]);
        if (inside(x, y, 2)) C2D_DrawRectSolid(x - 1, y - 1, .51f, 2, 2, INK);
    }
    if (b->pinned) {
        float x = xat(b->target.x), y = yat(b->target.z);
        /* At low zoom the short preview through a switchback would sit
         * under the truck. Keep a separate directional pointer in view. */
        float dx = x - xat(b->car->x), dy = y - yat(b->car->z);
        float length = hypotf(dx, dy);
        if (length > 0 && length < 22) {
            x += dx * (22 - length) / length;
            y += dy * (22 - length) / length;
        }
        constrain(&x, &y);
        for (int i = 0; i < 2; i++) {
            float r = i ? 7 : 9;
            u32 c = i ? GOLD : INK;
            C2D_DrawTriangle(x - r, y, c, x, y - r, c, x + r, y, c, .54f + .02f * i);
            C2D_DrawTriangle(x - r, y, c, x, y + r, c, x + r, y, c, .54f + .02f * i);
        }
        C2D_DrawCircleSolid(x, y, .57f, 2, INK);
    }
    pumps(b);
    // At driving zoom a whole convoy can fit under one arrow. Fan
    // numbered dots out along their bearings and keep a line to each rig.
    float x = xat(b->car->x), y = yat(b->car->z);
    float dot_x[NET_PLAYERS] = {x}, dot_y[NET_PLAYERS] = {y};
    int dots = 1;
    for (int i = 1; i <= NET_PLAYERS; i++) {
        const NetPose *p = b->peers[i];
        if (!p) continue;
        float px = xat(p->x), py = yat(p->z);
        constrain(&px, &py);
        float sx = px, sy = py, angle = atan2f(py - y, px - x);
        // Clamp candidates inside both map sizes, avoiding the scale legend.
        for (int k = 0; k < 24; k++) {
            bool free = !(sx < mx - half_w + 56 && sy > my + half_h - 32) &&
                        (big || sx < mx + 36 || sy > my - half_h + 30);
            for (int j = 0; j < dots && free; j++)
                if (hypotf(sx - dot_x[j], sy - dot_y[j]) < (j ? 19 : 22)) free = false;
            if (free) break;
            float r = k < 12 ? 23 : 41, a = angle + k * .523599f;
            sx = px + r * cosf(a);
            sy = py + r * sinf(a);
            constrain(&sx, &sy);
        }
        dot_x[dots] = sx;
        dot_y[dots++] = sy;
        if (sx != px || sy != py) C2D_DrawLine(px, py, INK, sx, sy, INK, 1.5f, .61f);
        C2D_DrawCircleSolid(sx, sy, .64f, 9, p->ping ? GOLD : driver_ink(i));
        C2D_DrawCircleSolid(sx, sy, .67f, 6.7f, INK);
        char id[2] = {(char)('0' + i), 0};
        label(sx - 6, sy - 7.5f, 12, .43f, p->ping ? GOLD : PAPER, id, true);
    }
    if (inside(x, y, 9)) arrow(x, y, b->car->yaw, b->self ? driver_ink(b->self) : RUST);
    int metres = big ? 20 * eye.stride : 100;
    char text[24];
    snprintf(text, sizeof text, "%d m", metres);
    C2D_DrawRectSolid(mx - half_w + 3, my + half_h - 25, .58f, metres * scale + 8, 23, INK);
    C2D_DrawRectSolid(mx - half_w + 7, my + half_h - 6, .59f, metres * scale, 2, PAPER);
    label(mx - half_w + 6, my + half_h - 24, metres * scale, .39f, PAPER, text, true);
    if (big) {
        C2D_DrawRectSolid(5, 5, .57f, 130, 22, INK);
        const CabinRow *c = b->cabin;
        const char *area = c ? biome_name(c->x, c->z) : biome_name(b->car->x, b->car->z);
        label(9, 8, 122, .46f, GOLD, area, false);
        C2D_DrawRectSolid(306, 5, .57f, 89, 22, INK);
        label(309, 8, 83, .42f, PAPER, "L / R   Zoom", true);
        if (c) {
            /* A saved destination can be off the currently revealed paper.
             * Show its actual position without revealing any more terrain. */
            float px = xat(c->x), py = yat(c->z);
            if (inside(px, py, 16)) {
                C2D_DrawCircleSolid(px, py, .68f, 15, INK);
                C2D_DrawCircleSolid(px, py, .69f, 13, GOLD);
                C2D_DrawCircleSolid(px, py, .70f, 11, INK);
                cabin_icon(px, py, .71f, GOLD);
            }
            char name[12];
            cabin_name(name, c->z);
            snprintf(text, sizeof text, "Cabin   %s", name);
            C2D_DrawRectSolid(132, 211, .57f, 136, 24, INK);
            label(136, 215, 128, .48f, GOLD, text, true);
        } else {
            C2D_DrawRectSolid(207, 214, .57f, 188, 21, INK);
            label(210, 217, 182, .4f, PAPER, "Gold   Pass     Rust   Crawl", true);
        }
    } else {
        C2D_DrawRectSolid(142, 32, .58f, 45, 18, INK);
        label(143, 34, 43, .4f, GOLD, "Map +", true);
        C2D_DrawRectSolid(9, 32, .58f, 93, 18, INK);
        label(12, 34, 87, .4f, PAPER, biome_name(b->car->x, b->car->z), true);
    }
}
static void row_distance(int y, float d, bool focus) {
    char distance[24];
    if (d < 1000)
        snprintf(distance, sizeof distance, "%.0f m", d);
    else
        snprintf(distance, sizeof distance, "%.1f km", d / 1000);
    label(220, y + 5, 82, .46f, focus ? PAPER : INK, distance, true);
}
static void cabin_menu(const CabinMap *map) {
    int first = map->selected / CABINS_PER_PAGE * CABINS_PER_PAGE;
    for (int i = first; i < first + CABINS_PER_PAGE && i < map->count; ++i) {
        const CabinRow *c = &map->rows[i];
        int y = 28 + (i - first) * 31;
        bool focus = i == map->selected;
        C2D_DrawRectSolid(7, y, .30f, 306, 29, focus ? INK : HAZE);
        C2D_DrawRectSolid(7, y, .32f, 4, 29, focus ? GOLD : RUST);
        cabin_icon(26, y + 15, .34f, focus ? GOLD : RUST);
        char name[12];
        cabin_name(name, c->z);
        label(42, y + 5, 62, .49f, focus ? GOLD : INK, name, false);
        label(108, y + 6, 111, .43f, focus ? PAPER : INK, biome_name(c->x, c->z), false);
        row_distance(y, c->dist, focus);
    }
    if (map->count <= 2) {
        label(10, 100, 300, .47f, INK, "Drive within 13 m of a cabin", true);
        label(10, 119, 300, .47f, INK, "to add it to this map.", true);
    }
    if (map->count > CABINS_PER_PAGE) {
        char info[32];
        int pages = (map->count + CABINS_PER_PAGE - 1) / CABINS_PER_PAGE;
        snprintf(info, sizeof info, "Page %d of %d", first / CABINS_PER_PAGE + 1, pages);
        button(7, 157, 68, 37, "Prev", HAZE, INK);
        button(245, 157, 68, 37, "Next", HAZE, INK);
        label(77, 156, 166, .46f, INK, info, true);
        label(77, 176, 166, .41f, INK, "Up / Down   Choose", true);
    } else {
        label(8, 155, 304, .45f, INK, "Select a cabin to see it on the map.", true);
        label(8, 176, 304, .42f, RUST, "Up / Down   Choose      X   Locate cabin", true);
    }
    button(6, 201, 140, 33, "B   Back", INK, PAPER);
    char action[32] = "No cabins";
    if (map->count) {
        char name[12];
        cabin_name(name, map->rows[map->selected].z);
        snprintf(action, sizeof action, "A   Respawn at %s", name);
    }
    button(151, 201, 163, 33, action, map->count ? RUST : HAZE, map->count ? PAPER : INK);
}
void chart_menu(const Truck *t, int selection, Trailhead pin, bool job, const CabinMap *cabins) {
    char title[32];
    snprintf(title, sizeof title, "%sCabins (%d)", cabins ? "" : "Y    ", world_cabin_count());
    button(0, 0, 160, 26, cabins ? "Y    Rock trails" : "Rock trails", cabins ? INK : GOLD,
           cabins ? PAPER : INK);
    button(160, 0, 160, 26, title, cabins ? GOLD : INK, cabins ? INK : PAPER);
    if (cabins) {
        cabin_menu(cabins);
        return;
    }
    static const char *const advice[] = {
        "Turn right past Home. Try low range.", "Follow the gold pass. Lock the rear on slabs.",
        "Take the crossing. Follow the narrow gorge.", "Cross the basin. Aim for the high bridge."};
    for (int i = 0; i < TRAIL_COUNT; i++) {
        Trailhead h = trailhead_near(i, t->z);
        Site p = trailhead_at(h, 0);
        bool known = survey_seen(p.x, p.z);
        float d = hypotf(t->x - p.x, t->z - p.z);
        int y = 28 + i * 31;
        bool focus = i == selection;
        C2D_DrawRectSolid(7, y, .3f, 306, 29, focus ? INK : HAZE);
        C2D_DrawRectSolid(7, y, .32f, 4, 29, focus ? GOLD : RUST);
        label(18, y + 4, 128, .51f, focus ? PAPER : INK, world_crawl_name(i), false);
        row_distance(y, d, focus);
        label(143, y + 6, 74, .43f, focus ? GOLD : INK, known ? "Mapped" : "?   Scout", true);
    }
    Trailhead selected = trailhead_near(selection, t->z);
    Site start = trailhead_at(selected, 0);
    bool here = hypotf(t->x - start.x, t->z - start.z) < 24;
    const char *tip = selection == MARBLE_PASS     ? "Follow the track and explore the far bank."
                      : selection == CRAWL_GRANITE ? "Pick a line. Try REAR on the tall steps."
                      : selection == CRAWL_MESA    ? "Straddle the V. Keep a tyre on each bank."
                                                   : "Down for low, Select to crawl. Hold A.";
    label(8, 154, 304, .448f, INK, here ? tip : advice[selection], true);
    label(8, 176, 304, .42f, RUST,
          job ? "Choose Free drive in Trips to set a pin."
              : "Circle Pad   Pan      X   Center      Up / Down   Trail",
          true);
    button(6, 201, 140, 33, "B   Back", INK, PAPER);
    button(151, 201, 163, 33,
           job                     ? "Trip active"
           : pin.line == selection ? "A   Remove pin"
                                   : "A   Guide me",
           job ? HAZE : RUST, job ? INK : PAPER);
}
