#include "naos.h"
#include "terrain.h"
#include <math.h>

/* One traversal lays out both the stones and the collision shapes. On a
 * query the origin holds the local truck position and no geometry is built. */
typedef struct {
    Vtx *v;
    int n, cap, lod;
    float x, y, z;
    uint32_t state;
    bool hit;
} Court;

typedef struct {
    float x, y, z, light;
} Point;

static Point p(float x, float y, float z, float l) {
    return (Point){x, y, z, l};
}

static float chip(Court *s) {
    s->state = s->state * 1664525u + 1013904223u;
    return (s->state >> 24) * (1.f / 256);
}

static void put(Court *s, unsigned c, Point a) {
    float l = a.light / 255;
    /* Warm direct light, cooler reflected light in the flutes. */
    s->v[s->n++] = (Vtx){s->x + a.x,
                         s->y + a.y,
                         s->z + a.z,
                         (c >> 16) * l,
                         (c >> 8 & 255) * l,
                         (c & 255) * l + .095f * (1 - a.light),
                         1};
}

static void tri(Court *s, unsigned c, Point a, Point b, Point d) {
    if (s->cap - s->n < 3) return;
    put(s, c, a);
    put(s, c, b);
    put(s, c, d);
}

static void face(Court *s, unsigned c, Point a, Point b, Point d, Point e) {
    tri(s, c, a, b, d);
    tri(s, c, a, d, e);
}

enum { MARBLE = 0xffefd1, LIMESTONE = 0xebcea5, SHADE = 0xa46a50, PAINT = 0x6f989b };

/* A course of cut stone, including the raking cornice on the gable.
 * The lower arris catches the light, the upper sits under an overhang. */
static void course(Court *s, unsigned c, float x, float z, float y, float w, float d, float h,
                   float rise) {
    Point a[4], b[4];
    const float sun[] = {.9f, .98f, .72f, .64f};
    for (int i = 0; i < 4; i++) {
        float u = (i == 1 || i == 2) ? 1 : -1, v = i < 2 ? -1 : 1;
        a[i] = p(x + u * w, y + u * rise, z + v * d, .43f);
        b[i] = p(x + u * w, y + h + u * rise, z + v * d, 1);
    }
    face(s, c, a[0], a[1], a[2], a[3]);
    face(s, c, b[0], b[1], b[2], b[3]);
    for (int i = 0; i < 4; i++) {
        int j = (i + 1) % 4;
        a[i].light = a[j].light = sun[i];
        b[i].light = b[j].light = sun[i] * .82f;
        face(s, c, a[i], a[j], b[j], b[i]);
    }
}

/* The sun direction is the same as on the cliffs. Limit the length near
 * the edge of the flat apron so the shadow never hangs over a slope. */
static void shadow(Court *s, float x, float z, float h, float r) {
    float t = fminf(.73f * h, x + 17.9f - r);
    face(s, SHADE, p(x - r, .046f, z - r, .52f), p(x + r, .046f, z + r, .56f),
         p(x + r - t, .046f, z + r + .49f * t, .93f), p(x - r - t, .046f, z - r + .49f * t, .86f));
    if (s->lod) return;
    Point a = p(x, .058f, z, .35f);
    for (int i = 0; i < 8; i++) {
        float angle = i * .78539816f, next = angle + .78539816f;
        tri(s, 0xc08863, a, p(x + 1.55f * cosf(angle), .058f, z + 1.55f * sinf(angle), .94f),
            p(x + 1.55f * cosf(next), .058f, z + 1.55f * sinf(next), .97f));
    }
}

/* Broken shafts stop at a rough fracture. Whole shafts swell slightly
 * above the foot and flare into a round echinus below a square abacus. */
static void column(Court *s, float x, float z, float h, bool whole) {
    if (!s->v) {
        float u = s->x - x, v = s->z - z;
        if (u * u + v * v < 4) s->hit = true;
        return;
    }
    if (s->lod < 2) shadow(s, x, z, h, .78f);
    int count = s->lod == 2 ? 4 : !s->lod && whole && z < 0 ? 12 : 8;
    float end = whole ? h - (s->lod == 2 ? 0 : s->lod ? .38f : .87f) : h;
    Point a[12], b[12], m[12], c[12];
    for (int i = 0; i < count; i++) {
        float angle = i * (6.2831853f / count);
        float u = cosf(angle), v = sinf(angle);
        float r = !s->lod && (i & 1) ? .80f : .96f;
        float tip = whole ? end : end + .31f * sinf(3 * angle + x) + .22f * u;
        a[i] = p(x + u * r, 0, z + v * r, 1);
        b[i] = p(x + u * r * .78f, tip, z + v * r * .78f, 1);
        m[i] = p(x + u * r * .97f, .31f * end, z + v * r * .97f, 1);
        c[i] = p(x + u * 1.15f, h - .34f, z + v * 1.15f, 1);
    }
    for (int i = 0; i < count; i++) {
        int j = (i + 1) % count;
        float light = .74f + .14f * (b[i].x + b[j].x - 2 * x) - .10f * (b[i].z + b[j].z - 2 * z);
        if (!s->lod && (i & 1)) light *= .81f;
        a[i].light = a[j].light = light * (s->lod ? .77f : .51f);
        b[i].light = b[j].light = light * (whole && !s->lod ? .62f : 1);
        if (!s->lod && (whole || h > 4)) {
            m[i].light = m[j].light = light;
            face(s, LIMESTONE, a[i], a[j], m[j], m[i]);
            face(s, MARBLE, m[i], m[j], b[j], b[i]);
        } else
            face(s, MARBLE, a[i], a[j], b[j], b[i]);
        if (!whole) {
            b[i].light = .89f;
            b[j].light = 1;
            tri(s, LIMESTONE, b[i], b[j], p(x, h + .12f, z, .82f));
        } else if (!s->lod) {
            c[i].light = c[j].light = light;
            face(s, MARBLE, b[i], b[j], c[j], c[i]);
        }
    }
    if (whole && s->lod < 2)
        course(s, MARBLE, x, z, h - (s->lod ? .38f : .34f), 1.18f, 1.18f, s->lod ? .38f : .34f, 0);
    if (whole && s->lod == 2) face(s, MARBLE, b[0], b[1], b[2], b[3]);
}

/* A toppled drum with its two exposed ends, lying diagonally across
 * the sand. The footprint is a rounded rectangle in the same frame. */
static void drum(Court *s, float x, float z, float u, float v) {
    if (!s->v) {
        float a = s->x - x, b = s->z - z;
        float dx = fmaxf(0, fabsf(u * a + v * b) - 1.13f), dz = fmaxf(0, fabsf(v * a - u * b) - .84f);
        if (dx * dx + dz * dz < 1) s->hit = true;
        return;
    }
    if (s->lod == 2) return;
    shadow(s, x, z, 1.7f, .92f);
    int count = s->lod ? 4 : 8;
    Point a[8], b[8];
    for (int i = 0; i < count; i++) {
        float t = i * (6.2831853f / count), r = cosf(t) * .84f, h = sinf(t) * .84f;
        float l = .7f + .34f * h;
        a[i] = p(x - 1.13f * u + r * v, .72f + h, z - 1.13f * v - r * u, l);
        b[i] = p(x + 1.13f * u + r * v, .76f + h, z + 1.13f * v - r * u, l);
    }
    for (int i = 0; i < count; i++) {
        int j = (i + 1) % count;
        face(s, i % 2 ? LIMESTONE : MARBLE, a[i], a[j], b[j], b[i]);
        tri(s, 0xc79b78, a[i], a[j], p(x - 1.13f * u, .72f, z - 1.13f * v, .61f));
        tri(s, LIMESTONE, b[i], b[j], p(x + 1.13f * u, .76f, z + 1.13f * v, .86f));
    }
}

static void lintel(Court *s, float x, float z, float y, float w, float d) {
    if (!s->v) return;
    if (s->lod == 2) {
        course(s, MARBLE, x, z, y, w, d, 1.57f, 0);
        return;
    }
    course(s, LIMESTONE, x, z, y, w, d, .72f, 0);
    course(s, MARBLE, x, z, y + .72f, w + .06f, d + .06f, .85f, 0);
    if (s->lod == 1 && d > w) return;
    if (!s->lod && w > d) {
        float a = fmaxf(-17.9f, x - w - .73f * y), b = x + w - .73f * y;
        float t = z + .36f * y;
        face(s, SHADE, p(a, .041f, t - d, .86f), p(b, .041f, t - d, .77f), p(b, .041f, t + d, .89f),
             p(a, .041f, t + d, .93f));
    }
    course(s, MARBLE, x, z, y + 1.57f, w + .32f, d + .32f, .24f, 0);
    int count = (int)(fmaxf(w, d) * .78f);
    for (int i = 0; i < count; i++) {
        float t = (i - (count - 1) * .5f) * 2.5f;
        for (int j = -1; j <= 1; j++) {
            float a = t + j * .35f;
            float l = .64f + .14f * ((i + 3) % 3);
            Point p0 = p(x + a - .132f, y + .73f, z - d - .08f, l),
                  p1 = p(x + a + .132f, y + .73f, z - d - .08f, l);
            if (d > w) {
                p0.x = p1.x = x - copysignf(w + .08f, x);
                p0.z = z + a - .132f;
                p1.z = z + a + .132f;
            }
            Point p2 = p1, p3 = p0;
            p2.y = p3.y = y + 1.55f;
            p2.light = p3.light = .53f;
            face(s, PAINT, p0, p1, p2, p3);
        }
    }
}

/* The surviving raking course ends at a sloping break. Leave the other
 * half intact to retain the characteristic triangle from a distance. */
static void gate(Court *s, float x, float z, float h, float w, float broken) {
    if (!s->v) return;
    lintel(s, x, z, h, w, .83f);
    float y = h + (s->lod == 2 ? 1.57f : 1.81f);
    float height = .215f * w;
    for (int side = -1; side <= 1; side += 2) {
        bool lost = side * broken > 0;
        float span = lost ? fabsf(broken) : 1;
        float dx = w * side * span, dy = height * (1 - span);
        Point a = p(x, y, z - .72f, .86f), b = p(x, y + height, z - .72f, .59f);
        Point c = p(x + dx, y + dy, z - .72f, .93f), d = p(x + dx + .71f * side, y, z - .72f, .79f);
        Point e = a, f = b, g = c, k = d;
        e.z = f.z = g.z = k.z = z + .72f;
        tri(s, 0xdcb693, a, b, c);
        tri(s, LIMESTONE, e, f, g);
        if (lost) {
            tri(s, LIMESTONE, a, c, d);
            tri(s, LIMESTONE, e, g, k);
            face(s, LIMESTONE, c, d, k, g);
        }
        if (s->lod == 2)
            face(s, MARBLE, b, c, g, f);
        else
            course(s, MARBLE, x + dx * .5f, z, y + (height + dy) * .5f, fabsf(dx) * .5f, 1.06f, .35f,
                   -side * (height - dy) * .5f);
    }
    if (s->lod == 2 || w < 6) return;
    /* Strips of pigment and a sunburst in low relief. */
    for (int i = 0; i < 16; i++) {
        float a = i * .39269908f, b = a + .39269908f;
        float r = height * .38f;
        Point u = p(x + cosf(a) * r, y + height * .46f + sinf(a) * r, z - .78f, .82f);
        Point v = p(x + cosf(b) * r, y + height * .46f + sinf(b) * r, z - .78f, .97f);
        tri(s, i % 2 ? 0xd78e3b : 0xf8cb73, u, v, p(x, y + height * .46f, z - .97f, 1));
    }
    for (int side = -1; side <= 1; side += 2)
        for (int i = 0; i < 3; i++) {
            float b = y + height * (.12f + i * .19f), a = x + side * height * .55f;
            float wing = side * broken > 0 ? fminf(.42f, side * broken - .14f) : .42f;
            tri(s, i == 1 ? MARBLE : PAINT, p(a, b, z - .76f, .76f),
                p(a, b + height * .15f, z - .76f, 1),
                p(a + side * w * wing * (1 - .23f * i), b, z - .76f, .97f));
        }
}

/* The same terrace can host a sawmill yard or an arctic survey station.
 * Use the same seeded bounds for walls and volumes at all three LODs. */
static void yard(Court *s, bool polar) {
    for (int side = -1; side <= 1; side += 2)
        for (int i = -1; i <= 1; i++) {
            float x = side * (9.6f + chip(s) * 2), z = i * 14 + chip(s) * 2 - 1;
            float w = polar ? 3.6f : 4.3f, d = 3.6f + chip(s) * 1.1f, h = 3.1f + chip(s) * 2;
            if (!s->v) {
                if (fabsf(s->x - x) < w + 1.18f && fabsf(s->z - z) < d + 1.4f) s->hit = true;
                continue;
            }
            if (polar) {
                /* Insulated pods on black skids. The central one carries
                 * the mast and a red aviation marker. */
                course(s, 0x243653, x, z, 0, w, d, .64f, 0);
                course(s, i ? 0xe09933 : 0xc74028, x, z, .64f, w, d, h, 0);
                course(s, 0xeafaff, x, z, h + .64f, w + .34f, d + .35f, .48f, 0);
                if (!i) {
                    course(s, 0x3d566d, x, z, h + 1, .16f, .16f, 9, 0);
                    course(s, 0xff6140, x, z, h + 10, .25f, .25f, .54f, 0);
                    if (s->lod < 2)
                        for (int j = 0; j < 3; j++)
                            course(s, 0x98b5c0, x, z, h + 6 + j, 1.53f - j * .27f, .1f, .14f, 0);
                }
                if (s->lod < 2) {
                    course(s, 0x274761, x - side * w, z, 2.28f, .07f, d - .45f, .85f, 0);
                    course(s, 0x35526a, x, z - d, .53f, .94f, .12f, 2.38f, 0);
                    course(s, 0xffedab, x, z - d - .11f, 2.12f, .46f, .07f, .52f, 0);
                    if (!s->lod) {
                        /* Wind porch, reflective corner stripes and station windows. */
                        course(s, 0x253f54, x, z - d - .35f, 2.98f, 1.28f, .66f, .16f, 0);
                        course(s, 0xccdfeb, x, z - d - .32f, .28f, 1.25f, .65f, .31f, 0);
                        for (int j = -1; j <= 1; j += 2) {
                            course(s, 0xf6f7de, x + j * (w - .18f), z - d, .64f, .17f, .12f, h, 0);
                            course(s, 0x26485d, x + 2.26f * j, z - d, 1.92f, .74f, .08f, .85f, 0);
                            course(s, 0xaadbea, x + 2.26f * j, z - d - .08f, 2.18f, .6f, .06f, .43f, 0);
                            course(s, 0xededd4, x - side * w, z + j * 1.56f, .64f, .13f, .11f, h, 0);
                        }
                    }
                }
            } else {
                if (i == side) {
                    /* Stacked timber awaiting the mill. */
                    course(s, 0x543426, x, z, 0, w, d, 1.9f, 0);
                    if (!s->lod)
                        for (int r = 0; r < 2; r++)
                            for (int j = -3; j <= 3; j++)
                                course(s, 0xc88a53, x + j * 1.1f, z - d, .18f + r * .91f, .44f, .13f,
                                       .74f, 0);
                    if (s->lod < 2)
                        for (int j = -3; j <= 3; j++) {
                            course(s, 0x955b36, x + j * 1.1f, z, 1.9f, .49f, d, .83f, 0);
                            if (!s->lod)
                                course(s, 0xedba7c, x + j * 1.1f, z - d, 1.98f, .37f, .13f, .66f, 0);
                        }
                    continue;
                }
                course(s, 0x985233, x, z, 0, w, d, h, 0);
                for (int j = -1; j <= 1; j += 2) {
                    course(s, 0x284740, x + j * (w * .5f + .21f), z, h + .79f, w * .5f + .25f, d + .56f,
                           .33f, -j * 1.05f);
                    tri(s, 0xb67444, p(x - w, h, z + j * d, .8f), p(x + w, h, z + j * d, .8f),
                        p(x, h + 2, z + j * d, .5f));
                }
                if (!i) course(s, 0x57332b, x + 1, z + 1, h, .54f, .54f, 6.4f, 0);
                if (s->lod < 2) {
                    course(s, 0x382624, x, z - d, 0, 2.1f, .12f, 2.74f, 0);
                    if (!s->lod) {
                        /* Braced sliding doors, lintel and a vent under the ridge. */
                        for (int j = -1; j <= 1; j += 2) {
                            course(s, 0x75432e, x + j, z - d - .14f, .08f, .96f, .05f, 2.52f, 0);
                            course(s, 0xdd995f, x + j, z - d - .21f, 1.22f, .9f, .05f, .18f, j * 1.1f);
                            course(s, 0xc98d50, x + j * 2.17f, z - d, 0, .13f, .24f, 2.95f, 0);
                        }
                        course(s, 0xe2b67a, x, z - d, 2.68f, 2.55f, .28f, .25f, 0);
                        course(s, 0x412a24, x, z - d, h + .22f, .66f, .11f, .55f, 0);
                    }
                    course(s, 0x382624, x - side * w, z, h * .55f, .14f, d - .45f, .84f, 0);
                    for (int j = -2; j <= 2; j++)
                        course(s, 0xc98d50, x - side * w, z + j * 1.4f, 0, .2f, .12f, h, 0);
                }
            }
        }
}
static void ruins(Court *s, uint32_t key) {
    int district = biome_world();
    if (district == BIOME_PINE || district == BIOME_FROST) {
        yard(s, district == BIOME_FROST);
        return;
    }

    int kind = key % 3;
    int hand = chip(s) > .5f ? 1 : -1;
    float cut = hand * (.46f + .37f * chip(s));
    float inner = 5.3f + .6f * chip(s);
    if (kind == 2) {
        /* A broad six-column propylon with the stone wings receding
         * behind it. The wide central opening frames the climb beyond. */
        gate(s, 0, -7.5f, 8.15f, 15, cut);
        column(s, 13 * hand, -17, 1.5f + 2.6f * chip(s), false);
        for (int side = -1; side <= 1; side += 2) {
            float x = 14 * side;
            column(s, inner * side, -7.5f, 8.15f, true);
            column(s, 9.9f * side, -7.5f, 8.15f, true);
            column(s, x, -7.5f, 8.15f, true);
            int bays = (side == hand ? 0 : 2) + (chip(s) > .5f);
            if (bays) lintel(s, x, -7.5f + 3 * bays + .95f, 8.15f, .83f, 3 * bays - .1f);
            for (int i = 1; i <= 4; i++)
                column(s, x, -7.5f + 6 * i, i <= bays ? 8.15f : 1 + 5.2f * chip(s), i <= bays);
            column(s, inner * side, 16.5f, side == hand ? 7.4f : 1 + 3 * chip(s), side == hand);
        }
    } else if (kind == 0) {
        /* Two gates of different heights. A view through both from either
         * approach, with isolated shafts outside the little inner court. */
        for (int side = -1; side <= 1; side += 2) {
            float z = side * (10 + 3 * chip(s)), h = side == hand ? 8.9f : 6.9f;
            gate(s, 0, z, h, 11.8f, side > 0 ? cut : -cut * .69f);
            for (int i = -1; i <= 1; i += 2) {
                column(s, inner * i, z, h, true);
                column(s, 10.7f * i, z, h, true);
                column(s, 15 * i, z + 4 * side, 1 + 4 * chip(s), false);
            }
            column(s, 10.7f * side, 0, side == hand ? 8.9f : 2 + 3 * chip(s), side == hand);
        }
    } else {
        /* Facing stoas. The back row is wider-spaced. On one bank the
         * entablature has fallen away, exposing the edge of the terrace. */
        for (int side = -1; side <= 1; side += 2) {
            float x = side * (inner + 1), h = side == hand ? 8.85f : 6.95f;
            int bays = side == hand ? 4 : 2;
            float front = side == hand ? -15 : -7.5f;
            gate(s, x + 3.6f * side, front, h, 4.66f, cut);
            for (int i = -2; i <= 2; i++) {
                bool whole = side == hand || (i > -2 && i < 2);
                column(s, x, i * 7.5f, whole ? h : 1 + 4 * chip(s), whole);
            }
            for (int i = 0; i <= bays; i += 2)
                column(s, x + side * 7.2f, front + i * 7.5f, h, true);
            for (int i = 0; i < 2; i++)
                lintel(s, x + i * side * 7.2f, front + bays * 3.75f + .95f, h, .83f, bays * 3.75f - .1f);
        }
    }
    for (int side = -1; side <= 1; side += 2) {
        if (side == hand)
            drum(s, (9.2f + chip(s)) * side, -18.6f, .8f, side * .6f);
        else
            drum(s, (7.4f + chip(s)) * side, -19.9f, .96f, side * .28f);
        drum(s, (9.2f + chip(s)) * side, 3.8f * side, .6f, -side * .8f);
    }
    if (!s->v || s->lod) return;
    /* Staggered islands of surviving pavement, flush with the track. */
    for (int i = -8; i <= 8; i++)
        for (int j = -3; j <= 3; j++) {
            float a = chip(s);
            if (a < .31f + .04f * fabsf((float)i)) continue;
            float x = 3.45f * j + 1.5f * (i & 1), z = 2.35f * i;
            face(s, 0xe3bd91, p(x - 1.6f, .023f, z - 1.1f, .9f), p(x + 1.64f, .023f, z - 1.11f, .91f),
                 p(x + 1.68f, .023f, z + 1.11f, .82f + .16f * a),
                 p(x - 1.19f - a * .46f, .023f, z + 1.09f, .82f));
        }
}

int naos_model(Vtx *v, int n, int cap, float cx, float y, float cz, uint32_t key, int lod) {
    Court s = {v, n, cap, lod, cx, y, cz, key * 2654435761u, false};
    ruins(&s, key);
    return s.n;
}

bool naos_blocked(float x, float z, uint32_t key) {
    if (fabsf(x) <= 3 || fabsf(x) > 18 || fabsf(z) > 23) return false;
    Court s = {.x = x, .z = z, .state = key * 2654435761u};
    ruins(&s, key);
    return s.hit;
}
