#include "landmarks.h"
#include "world.h"
#include <math.h>

/* Local metre frames keep thin details stable on PICA, including a long
 * way from the first district. All six places share one draw call. */
typedef struct {
    Vtx *v;
    int n;
    Site site;
    float x, y, z, time;
    bool close;
} Scene;

typedef struct {
    float x, y, z;
} Point;
typedef unsigned Color;
enum {
    OAK = 0x945834,
    BARK = 0x613d31,
    CUT = 0xd39251,
    IRON = 0x383238,
    RUST = 0xb44926,
    GOLD = 0xffc04b
};

static Point pt(float x, float y, float z) {
    return (Point){x, y, z};
}
static float red(Color c) {
    return (c >> 16) / 255.f;
}
static float green(Color c) {
    return ((c >> 8) & 255) / 255.f;
}
static float blue(Color c) {
    return (c & 255) / 255.f;
}

static void triangle(Scene *s, Color color, float light, Point a, Point b, Point c) {
    s->n = mesh_tri(s->v, s->n, SITE_CAP, s->x + a.x, s->y + a.y, s->z + a.z, s->x + b.x, s->y + b.y,
                    s->z + b.z, s->x + c.x, s->y + c.y, s->z + c.z, red(color) * light,
                    green(color) * light, blue(color) * light, 1);
}

static void face(Scene *s, Color color, float light, Point a, Point b, Point c, Point d) {
    triangle(s, color, light, a, b, c);
    triangle(s, color, light, a, c, d);
}

static void box(Scene *s, Color color, float x, float y, float z, float w, float h, float d) {
    s->n = mesh_box(s->v, s->n, SITE_CAP, s->x + x, s->y + y, s->z + z, w, h, d, red(color),
                    green(color), blue(color), 1);
}

/* Four shaded faces around a diagonal timber. Ends bury in the joints. */
static void beam(Scene *s, Color color, float r, Point a, Point b) {
    float x = b.x - a.x, y = b.y - a.y, z = b.z - a.z;
    float span = sqrtf(x * x + z * z), inv = 1 / sqrtf(span * span + y * y);
    float u = span > 0 ? x / span : 1, v = span > 0 ? z / span : 0;
    Point p[4], q[4];
    for (int i = 0; i < 4; i++) {
        float h = i & 2 ? r : -r, k = (i == 0 || i == 3) ? r : -r;
        float dx = h * v - k * u * y * inv, dy = k * span * inv, dz = -h * u - k * v * y * inv;
        p[i] = pt(a.x + dx, a.y + dy, a.z + dz);
        q[i] = pt(b.x + dx, b.y + dy, b.z + dz);
    }
    for (int i = 0; i < 4; i++) {
        int j = (i + 1) & 3;
        face(s, color, .68f + .12f * i, p[i], p[j], q[j], q[i]);
    }
}

/* Off-centre facets give each talus block a broken, sloping crown. */
static void rock(Scene *s, Color color, float x, float y, float z, float w, float h, float d) {
    static const float dx[] = {-1, -.31f, .66f, 1, .6f, -.76f}, dz[] = {-.4f, -1, -.8f, .1f, .92f, .73f};
    static const float shade[] = {.84f, .74f, .94f, 1, .68f, .62f};
    Point foot[6], shoulder[6];
    for (int i = 0; i < 6; i++) {
        foot[i] = pt(x + w * dx[i], y - h * .27f, z + d * dz[i]);
        shoulder[i] =
            pt(x + w * (dx[i] * .76f + .13f), y + h * (.62f + .1f * (i % 3)), z + d * dz[i] * .76f);
    }
    for (int i = 0; i < 6; i++) {
        int j = (i + 1) % 6;
        triangle(s, color, shade[i], foot[i], foot[j], shoulder[i]);
        triangle(s, color, shade[i] + .09f, shoulder[i], foot[j], shoulder[j]);
        triangle(s, color, shade[i] + .16f, shoulder[i], shoulder[j], pt(x + .28f * w, y + h, z));
    }
}

static Point wall(int side, float x, float y, float z) {
    switch (side) {
    case 1:
        return pt(-z, y, x);
    case 2:
        return pt(-x, y, -z);
    case 3:
        return pt(z, y, -x);
    default:
        return pt(x, y, z);
    }
}

static void lookout(Scene *s) {
    /* Splayed legs, three landings, then the wraparound catwalk. */
    for (int i = 0; i < 4; i++) {
        Point foot = wall(i, 4.3f, 0, 4.3f);
        foot.y = world_height(s->site.x + foot.x, s->site.z + foot.z) - s->y;
        box(s, 0x888888, foot.x, foot.y - .38f, foot.z, .55f, 1, .55f);
        beam(s, BARK, .24f, foot, wall(i, 2.65f, 18, 2.65f));
        for (int j = 0; j < 3; j++) {
            float w = 4.3f - .55f * j, h = 6 * j;
            Point a = wall(i, -w, h, w), b = wall(i, w, h, w);
            w -= .55f;
            Point c = wall(i, w, h + 6, w), d = wall(i, -w, h + 6, w);
            beam(s, OAK, .14f, a, c);
            beam(s, OAK, .14f, b, d);
            beam(s, CUT, .14f, c, d);
        }
        for (int j = -2; j <= 2; j++) {
            Point r = wall(i, 1.56f * j, 18.7f, 3.92f);
            box(s, BARK, r.x, r.y, r.z, .066f, .57f, .066f);
        }
        beam(s, CUT, .09f, wall(i, -4, 19.27f, 3.92f), wall(i, 4, 19.27f, 3.92f));
        if (s->close) beam(s, OAK, .055f, wall(i, -4, 18.74f, 3.92f), wall(i, 4, 18.74f, 3.92f));
        /* Amber glass, blue reflections and overhanging red hip roof. */
        for (int j = -2; j <= 2; j++) {
            float a = j - .42f, b = j + .42f;
            Color pane = (i + j + 2) % 4 == 1 ? 0xffdf86 : 0x79bdd0;
            face(s, pane, 1, wall(i, a, 19.17f, 2.57f), wall(i, b, 19.17f, 2.57f),
                 wall(i, b, 20.98f, 2.57f), wall(i, a, 20.98f, 2.57f));
            triangle(s, 0xfce6a6, .88f, wall(i, a, 20.94f, 2.58f), wall(i, b, 20.94f, 2.58f),
                     wall(i, b, 20.34f, 2.58f));
        }
        triangle(s, 0xcb3d29, .74f + .1f * i, wall(i, -3.55f, 21.45f, 3.55f),
                 wall(i, 3.55f, 21.45f, 3.55f), pt(0, 23.2f, 0));
    }
    for (int j = 0; j < 3; j++) {
        float y = 6 * j, sign = j % 2 ? -1 : 1;
        float x = -2.2f * sign;
        box(s, OAK, -x, y + 5.88f, 0, .54f, .12f, 2.5f);
        beam(s, CUT, .12f, pt(x, y, sign), pt(-x, y + 6, sign));
        beam(s, OAK, .085f, pt(x, y + .94f, sign * 1.64f), pt(-x, y + 6.94f, sign * 1.64f));
        if (s->close)
            for (int k = 1; k <= 20; k++)
                box(s, CUT, x * (1 - k * .1f), y + k * .30f, sign, .16f, .064f, .65f);
    }
    box(s, BARK, 0, 18, 0, 4.15f, .23f, 4.15f);
    box(s, 0xf0c583, 0, 18.66f, 0, 2.59f, .48f, 2.59f);
    box(s, 0x513530, 0, 20.11f, 0, 2.55f, 1, 2.55f);
    box(s, 0xf7dec2, 0, 21.26f, 0, 3.56f, .19f, 3.56f);
    box(s, IRON, 0, 24.3f, 0, .07f, 1.8f, .07f);
    /* The striped windsock flexes along its length, fixed at the mast. */
    for (int i = 0; i < 5; i++) {
        float a = i * .64f, b = a + .64f, w = .53f - .06f * i;
        float y = 25.55f + .16f * a * sinf(s->time * 3 - a),
              h = 25.55f + .16f * b * sinf(s->time * 3 - b);
        face(s, i % 2 ? 0xfff4cf : 0xf04722, 1, pt(a, y - w, 0), pt(a, y + w, 0), pt(b, h + w - .06f, 0),
             pt(b, h - w + .06f, 0));
    }
}

static void mine(Scene *s) {
    rock(s, 0x887571, 0, 0, 5, 12, 10, 8);
    rock(s, 0x69565a, -6, 0, 1.5f, 5.9f, 7.4f, 6);
    rock(s, 0x756362, 6, 0, 2, 5, 8.8f, 6);
    rock(s, 0x91705b, 8, 0, -3, 3.4f, 4, 4);
    rock(s, 0xb18a61, -7, 0, -4, 3.5f, 2.4f, 3);
    /* The cap and post portal sits proud of the rock. Boards close it off. */
    box(s, 0x180f1a, 0, 2.42f, -3.15f, 3, 2.8f, .18f);
    for (int i = -1; i <= 1; i += 2) {
        box(s, OAK, i * 3.1f, 2.65f, -3.65f, .36f, 3.18f, .56f);
        beam(s, CUT, .23f, pt(i * 3, 3.2f, -4.1f), pt(i * 1.28f, 5.3f, -4.1f));
        beam(s, 0xb57944, .2f, pt(i * 2.85f, 3, -3.76f), pt(-i * 2.85f, .58f, -3.76f));
        /* A battered timber headframe and a cable down to the lift. */
        beam(s, BARK, .33f, pt(i * 6, 0, 2), pt(i * 1.8f, 15.8f, -.3f));
        beam(s, OAK, .27f, pt(i * 3.15f, 5.5f, -3.5f), pt(i * 1.8f, 15.8f, -.3f));
        beam(s, CUT, .165f, pt(i * 3, 8.2f, -2.6f), pt(-i * 2, 13, -1.06f));
        box(s, IRON, i * .65f, .16f, -7.45f, .082f, .09f, 4.13f);
    }
    box(s, CUT, 0, 5.55f, -3.8f, 4, .41f, .6f);
    box(s, BARK, 0, 12.88f, -.5f, 3.6f, .33f, 1.6f);
    box(s, 0xb43d27, 0, 16.2f, -.26f, 3.3f, .24f, 1.65f);
    box(s, 0x5e4542, 0, 14.54f, -.2f, 2.22f, 1.4f, .78f);
    for (int i = 0; i < 12; i++) {
        float a = i * .5235988f, b = (i + 1) * .5235988f;
        Point rim = pt(1.36f * cosf(a), 14.55f + 1.36f * sinf(a), -1.42f);
        beam(s, RUST, .14f, rim, pt(1.36f * cosf(b), 14.55f + 1.36f * sinf(b), -1.42f));
        if (!(i % 2)) beam(s, CUT, .083f, pt(0, 14.55f, -1.42f), rim);
    }
    beam(s, IRON, .083f, pt(1.36f, 14.6f, -1.5f), pt(4, 3, -4.9f));
    if (!s->close) return;
    for (int j = 0; j < 10; j++)
        box(s, BARK, 0, .04f, -4 - j * .8f, 1.14f, .073f, .18f);
    /* Rusted skip on two axles with visible flared rim and tailings. */
    box(s, RUST, 0, 1.05f, -8, .84f, .52f, 1);
    box(s, IRON, 0, 1.55f, -8, .93f, .1f, 1.1f);
    rock(s, 0xb8ada0, -.28f, 1.6f, -8, .67f, .6f, .65f);
    rock(s, 0x8e8788, .36f, 1.6f, -8.3f, .5f, .48f, .56f);
    for (int i = -1; i <= 1; i += 2) {
        for (int j = -1; j <= 1; j += 2)
            box(s, IRON, .68f * i, .41f, -8 + j * .65f, .15f, .23f, .23f);
        box(s, IRON, 2.32f * i, 4.66f, -4.5f, .21f, .4f, .21f);
        box(s, GOLD, 2.32f * i, 4.64f, -4.5f, .23f, .26f, .23f);
        beam(s, GOLD, .115f, pt(-.7f, 4.12f + i * .6f, -3.62f), pt(.7f, 4.12f - i * .6f, -3.62f));
    }
}

/* Both faces point down the cut, towards +X. Keep the posts beyond the
 * verge on a bend as well as clear of the turning circle. */
static float sign_x(float z) {
    return fmaxf(world_trail(z).x + 8, world_trail(z + 5.5f).x + 8);
}
static void bridge_sign(Scene *s) {
    Scene sign = *s;
    float x = sign_x(s->site.z), z = s->site.z + 5.5f;
    sign.x = x - world_origin_x();
    sign.y = world_height(x, z);
    sign.z = z - world_origin_z();
    for (int j = -1; j <= 1; j += 2)
        box(&sign, BARK, 1.18f * j, .85f, 0, .11f, 1.42f, .13f);
    box(&sign, CUT, 0, 2.1f, 0, 1.67f, .83f, .15f);
    box(&sign, 0x174a46, 0, 2.1f, 0, 1.55f, .72f, .16f);
    box(&sign, 0xfff3c9, -.57f, 2.28f, 0, .81f, .085f, .18f);
    for (int j = -1; j <= 1; j += 2) {
        box(&sign, 0xfff3c9, -.57f + j * .46f, 2.13f, 0, .074f, .36f, .18f);
        triangle(&sign, GOLD, 1, pt(.87f, 1.72f, j * .18f), pt(.87f, 2.46f, j * .18f),
                 pt(1.43f, 2.09f, j * .18f));
    }
    box(&sign, GOLD, .66f, 2.09f, 0, .29f, .1f, .18f);
    box(&sign, 0x70d9e6, -.57f, 1.69f, 0, .8f, .068f, .18f);
    s->n = sign.n;
}

static void bridge(Scene *s) {
    bridge_sign(s);
    const float end = BRIDGE_LENGTH * .5f, edge = BRIDGE_WIDTH * .5f;
    box(s, BARK, 0, -.25f, 0, end, .17f, edge);
    /* Cross planking, bright edges of the wheel lines and two full-length
     * curbs. The collision surface is exactly at the plank tops. */
    static const Color plank[] = {0xa46c42, 0xab794e, 0xbd8254, 0xa3724c, 0xb97746};
    int count = s->close ? 120 : 24;
    for (int i = 0; i < count; i++) {
        float a = -end + i * BRIDGE_LENGTH / count, b = a + BRIDGE_LENGTH / count - .021f;
        face(s, plank[i % 5], 1, pt(a, 0, -edge), pt(b, 0, -edge), pt(b, 0, edge), pt(a, 0, edge));
    }
    for (int side = -1; side <= 1; side += 2) {
        float rail = (edge - .25f) * side;
        box(s, OAK, 0, -.54f, rail, end, .32f, .22f);
        box(s, CUT, 0, .13f, rail, end, .13f, .16f);
        box(s, OAK, 0, 1.16f, rail, end, .12f, .125f);
        face(s, 0x865336, 1, pt(-end, .018f, .64f * side), pt(end, .018f, .64f * side),
             pt(end, .018f, 1.06f * side), pt(-end, .018f, 1.06f * side));
        for (int i = -6; i <= 6; i++) {
            float x = i * 5;
            box(s, BARK, x, .5f, rail, .15f, .96f, .15f);
            if (i % 3 == 0) box(s, GOLD, x, 1.5f, rail, .17f, .14f, .17f);
            if (i % 2 == 0) {
                box(s, 0x50382a, x, -3.2f, rail, .27f, 3.15f, .27f);
                if (side == 1) {
                    box(s, OAK, x, -.98f, 0, .38f, .19f, edge + .24f);
                    beam(s, CUT, .115f, pt(x, -.98f, rail), pt(x, -4.4f, -rail));
                    beam(s, CUT, .115f, pt(x, -.98f, -rail), pt(x, -4.4f, rail));
                }
            }
            if (i < 6)
                beam(s, OAK, .082f, pt(x, i % 2 ? .25f : 1.12f, rail),
                     pt(x + 5, i % 2 ? 1.12f : .25f, rail));
        }
    }
}

/* An open, truck-sized tunnel. Extrude the broken profile along the
 * actual road so both mouths meet the hillside even on a steep bend. */
static void cave(Scene *s) {
    static const float inner[][2] = {{-5.4f, -3},  {-5.1f, 3.5f}, {-3.9f, 6.6f}, {-1.8f, 7.7f},
                                     {2.1f, 7.3f}, {4.8f, 5.3f},  {5.5f, 2.5f},  {5.7f, -3}};
    static const float outer[][2] = {{-19, -7},     {-15.5f, 7},    {-10.3f, 15.2f}, {-3.6f, 17},
                                     {4.5f, 14.2f}, {11.6f, 12.5f}, {15.8f, 7.6f},   {19, -7}};
    Point last[8], top[8];
    for (int j = 0; j < 5; j++) {
        float z = j * 4 - 8;
        TrailPoint r = world_trail(s->site.z + z);
        float x = r.x - s->site.x, y = r.height - s->y;
        Point a[8], b[8];
        for (int i = 0; i < 8; i++) {
            float ridge = 1 - fabsf((float)j - 2) * .5f;
            float facet = ((3 * j + 7 * i) % 5 - 2) * .32f;
            a[i] = pt(x + inner[i][0], y + inner[i][1] + facet, z);
            b[i] = pt(x + outer[i][0] * (1 + ridge * .19f),
                      y + outer[i][1] * (.84f + .39f * ridge) + 2 * facet, z * .84f + facet);
            if (!i) continue;
            if (j == 0 || j == 4) {
                triangle(s, 0x927666, .8f + .24f * (i % 2), a[i - 1], a[i], b[i]);
                triangle(s, 0x847270, .84f + .08f * i, b[i], b[i - 1], a[i - 1]);
            }
            if (j) {
                float light = (j == 1 || j == 4) ? .67f : .4f;
                triangle(s, 0x786464, light, last[i - 1], a[i - 1], a[i]);
                triangle(s, 0x776066, light - .07f, last[i - 1], a[i], last[i]);
                triangle(s, 0x846f65, .66f + .06f * i, top[i - 1], b[i - 1], b[i]);
                triangle(s, 0x937c6e, .85f + .1f * (i % 3), top[i - 1], b[i], top[i]);
            }
        }
        for (int i = 0; i < 8; i++) {
            last[i] = a[i];
            top[i] = b[i];
        }
    }
    for (int i = -1; i <= 1; i += 2) {
        rock(s, 0x81716b, 12 * i, 0, -6, 5, 7 - i, 6);
        rock(s, 0xad8f75, 10 * i, 0, 7, 4, 4 + i, 5);
        rock(s, 0xb39780, 8 * i, 0, -8, 2.4f, 3 + i, 3);
    }
    if (s->close)
        for (int i = 0; i < 8; i++) {
            float z = i * 1.81f - 6.4f;
            TrailPoint r = world_trail(s->site.z + z);
            float x = r.x - s->site.x + (i % 3 - 1) * 1.8f, y = r.height - s->y;
            Point tip = pt(x, y + 5.46f + .15f * (i % 4), z);
            Point a = pt(x - .72f, y + 8.6f, z - .8f), b = pt(x + .69f, y + 8.6f, z - .56f),
                  c = pt(x, y + 8.6f, z + .7f);
            triangle(s, 0x494048, 1, tip, a, b);
            triangle(s, 0x494048, .69f, tip, b, c);
            triangle(s, 0x494048, .8f, tip, c, a);
        }
}

/* The sheet accelerates away from the lip. Moving white streaks use the
 * same parabola as the underlying blue facets, with a little clearance. */
static Point stream(float t, float z, float offset) {
    return pt(7.6f - 10 * t - offset, 19.6f - 19.4f * t * t, z * (.84f + .37f * t * t) + .32f * t * t);
}

static void falls(Scene *s) {
    rock(s, 0x4e6461, 12, 0, 1, 10, 22.4f, 14);
    rock(s, 0x626666, 7, 0, -8, 7, 16.3f, 8);
    rock(s, 0x605958, 7, 0, 8, 6, 17.5f, 8);
    rock(s, 0x68806b, 1, 0, -8, 4.7f, 8, 4.7f);
    rock(s, 0x6f786c, 2, 0, 9, 5.5f, 10, 5.4f);
    rock(s, 0x496158, 9, 0, -2, 4.2f, 24.5f, 5);
    /* Deep centre and an irregular ring of pale shallows. */
    for (int i = 0; i < 16; i++) {
        float a = i * .3926991f, b = (i + 1) * .3926991f;
        Point p = pt(-1 + 7 * cosf(a), .095f, 8 * sinf(a)), q = pt(-1 + 7 * cosf(b), .095f, 8 * sinf(b));
        triangle(s, 0x51bebe, .91f + .08f * (i % 2), pt(-1, .22f, 0), p, q);
        if (i % 3 != 2) rock(s, 0x757470, p.x, 0, p.z, 1.24f, .72f + .28f * (i % 3), 1.3f);
    }
    static const Color water[] = {0x9cebee, 0x71d1e3, 0x92e5ee, 0xc7f8f8, 0x86dae8};
    static const float lip[] = {-4.6f, -3.9f, -2.55f, -2, -.4f, .36f, 1.8f, 2.7f, 3.82f, 4.6f};
    static const float drop[] = {.08f, .49f, .21f, .74f, .89f, .62f, .78f, .36f, .28f, .07f};
    for (int j = 0; j < 9; j++) {
        float z = lip[j], end = lip[j + 1];
        float extra = drop[j], next = drop[j + 1];
        for (int k = 0; k < 8; k++) {
            float a = k * .125f, b = a + .125f;
            triangle(s, water[j % 5], 1, stream(a, z, extra), stream(a, end, next),
                     stream(b, end, next));
            triangle(s, water[(j + k / 3) % 5], 1, stream(a, z, extra), stream(b, end, next),
                     stream(b, z, extra));
        }
        if (s->close)
            for (int k = 0; k < 3; k++) {
                float f = s->time * (.47f + .019f * j) + k * .33f + j * .23f;
                float a = f - floorf(f), b = fminf(1, a + .061f + .014f * ((j + k) % 4));
                float t = .22f + .23f * k, w = z + t * (end - z), d = extra + t * (next - extra) + .17f;
                face(s, 0xeaffff, 1, stream(a, w, d), stream(a, w + .16f, d), stream(b, w + .27f, d),
                     stream(b, w - .08f, d));
            }
        float h = 1.13f + .38f * sinf(s->time * 4 + j * 2);
        rock(s, 0xd7ffff, -2.9f, .24f, .58f * (z + end), 1.47f, h, 1.38f);
    }
    if (s->close)
        for (int j = 0; j < 28; j++) {
            float t = s->time * (1.1f + .11f * (j % 5)) + .36f * j;
            t -= floorf(t);
            float x = -3 - 3 * t, y = .78f + (5 + j % 4) * t * (1 - t), z = (j % 9) - 4 + .58f * sinf(j);
            triangle(s, 0xf3ffff, 1, pt(x - .22f, y, z), pt(x, y + .32f, z + .15f), pt(x, y, z - .18f));
        }
}

static void tent(Scene *s, float x, float z, float h, Color cloth) {
    Point front = pt(x + 1.85f, h, z), back = pt(x - 1.85f, h, z);
    for (int j = -1; j <= 1; j += 2) {
        Point a = pt(x + 1.85f, -.13f, z + 1.9f * j), b = pt(x - 1.85f, -.13f, z + 1.9f * j);
        face(s, cloth, j < 0 ? .82f : 1, a, b, back, front);
        triangle(s, cloth, .62f, back, b, pt(b.x, 0, z));
        triangle(s, cloth, 1, front, a, pt(a.x + .1f, 0, z + .74f * j));
        beam(s, 0xffda98, .049f, a, front);
        beam(s, 0xf4dcae, .025f, front, pt(x + 2.6f, 0, z + 2.04f * j));
    }
    triangle(s, 0x40272a, 1, front, pt(x + 1.84f, -.08f, z - .93f), pt(x + 1.84f, -.08f, z + .93f));
    box(s, 0x754533, x, 0, z, 1.85f, .11f, 1.93f);
    beam(s, 0xffdea0, .064f, back, front);
}

static void camp(Scene *s) {
    tent(s, -3.1f, 2.5f, 2.7f, 0xf58823);
    tent(s, -3.75f, -2.2f, 2.16f, 0x229692);
    /* Fire circle, log seats, kettle stand and lantern on a cooler. */
    for (int i = 0; i < 10; i++) {
        float a = i * .62831853f;
        rock(s, i % 2 ? 0xa59a83 : 0x787271, .97f * cosf(a), 0, .97f * sinf(a), .39f, .38f, .31f);
    }
    for (int j = -1; j <= 1; j += 2) {
        box(s, OAK, 1.4f, .26f, j * 2.42f, 1.45f, .28f, .29f);
        box(s, CUT, 2.86f, .26f, j * 2.42f, .05f, .25f, .26f);
        beam(s, IRON, .048f, pt(.58f, 0, 1.05f * j), pt(-.57f, 2.22f, 0));
        beam(s, BARK, .14f, pt(-.63f, .16f, j * .52f), pt(.63f, .16f, -j * .52f));
    }
    beam(s, IRON, .048f, pt(-1.16f, 0, .1f), pt(-.57f, 2.22f, 0));
    box(s, IRON, -.57f, 1.73f, 0, .032f, .42f, .032f);
    box(s, 0x3e3437, -.57f, 1.31f, 0, .27f, .19f, .26f);
    box(s, 0xcd4834, 1.6f, .39f, 4.14f, .57f, .4f, .47f);
    box(s, 0xffebc8, 1.6f, .84f, 4.14f, .6f, .09f, .5f);
    box(s, BARK, 1.48f, 1.2f, 4.2f, .15f, .29f, .15f);
    box(s, GOLD, 1.48f, 1.2f, 4.2f, .17f, .18f, .17f);
    for (int j = 0; j < 7; j++) {
        float h = .68f + .38f * sinf(s->time * 7 + j * 2);
        float x = .3f * cosf(j), z = .36f * sinf(j);
        rock(s, j % 2 ? 0xff641a : 0xffc12a, x, .24f, z, .38f, h, .28f);
        float t = s->time * .84f + .146f * j;
        t -= floorf(t);
        float y = .54f + 2.34f * t;
        x += 1.52f * t * t;
        triangle(s, GOLD, 1, pt(x - .044f, y, z), pt(x + .06f, y, z), pt(x, y + .17f, z + .03f));
    }
}

bool site_blocked(float x, float z) {
    int region = (int)floorf(z / 3600);
    for (int i = 0; i < SITE_COUNT; i++) {
        Site p = site_at(i, region);
        float u = x - p.x, w = z - p.z, a = fabsf(u), b = fabsf(w);
        if (i == SITE_BRIDGE && fabsf(w - 5.5f) < 1.25f && fabsf(x - sign_x(p.z)) < 2.3f) return true;
        if (a > 32 || b > 18) continue;
        /* Bound the approach to the new buildings. Leave the trail through
         * the portal, the depot loading apron and the icefall bypass open. */
        if (biome_world() > BIOME_PINE) {
            bool cold = biome_world() == BIOME_FROST;
            if (i == SITE_MINE) {
                if ((a < 11.7f && w > -5.4f && w < 9.3f) || (!cold && a < 3 && w > -11 && w < 0))
                    return true;
                continue;
            }
            if (i == SITE_CAVE) {
                float offset = fabsf(x - world_trail(z).x);
                if (b < 10.6f && offset > (cold ? 4.65f : 4.2f) && offset < (cold ? 9.4f : 16.5f))
                    return true;
                continue;
            }
            if (i == SITE_FALLS) {
                if (u > -7 && u < 18 && b < 8.5f) return true;
                continue;
            }
        }
        switch (i) {
        case SITE_MINE:
            if ((w > -5.5f && w < 12 && a < 12) || (a < 1.92f && w >= -10 && w <= -5.5f) ||
                (w > -7 && w < 0 && a > 5 && a < 11))
                return true;
            break;
        case SITE_TOWER:
            if (a < 5.34f && b < 5.34f) return true;
            break;
        case SITE_FALLS:
            if (u > -8.4f && u < 20 && b < 9) return true;
            if (u > -2 && u < 16 && b < 14) return true;
            break;
        case SITE_CAVE:
            if (b < 10 && a < 19 && fabsf(x - world_trail(z).x) > 4.2f) return true;
            break;
        case SITE_BRIDGE:
            if (a < BRIDGE_LENGTH * .5f + .6f && b > BRIDGE_WIDTH * .5f - 1.28f && b < 4) return true;
            break;
        case SITE_CAMP:
            if ((u > -6 && u < -.2f && b < 5) || (u >= -.2f && u < 3.8f && b < 3.6f) ||
                (fabsf(u - 1.6f) < 1.5f && fabsf(w - 4.14f) < 1.3f))
                return true;
            break;
        }
    }
    return false;
}

/* The four posts land on separate patches of the second bench. */
static void rim_tower(Scene *s, float x, float z) {
    float foot[4], y = 0;
    for (int i = 0; i < 4; i++) {
        float sx = x + (i & 1 ? 1.35f : -1.35f);
        float sz = z + (i & 2 ? 1.35f : -1.35f);
        foot[i] = world_height(s->site.x + sx, s->site.z + sz) - s->y;
        y = fmaxf(y, foot[i]);
    }
    for (int i = 0; i < 4; i++) {
        float sx = x + (i & 1 ? 1.35f : -1.35f);
        float sz = z + (i & 2 ? 1.35f : -1.35f);
        float h = (y - foot[i] + 9.6f) * .5f;
        box(s, 0x8a8078, sx, y + 8.5f - h, sz, .18f, h, .18f);
    }
    box(s, 0x6e5044, x, y + 8.55f, z, 1.7f, .12f, 1.7f);
    box(s, 0xc47848, x, y + 9.1f, z, 1.35f, .48f, 1.35f);
    box(s, 0x36545a, x, y + 10.f, z, 1.33f, .46f, 1.33f);
    box(s, 0x8d3a32, x, y + 10.55f, z, 1.75f, .16f, 1.75f);
}

static void supply_crate(Scene *s, float x, float z) {
    float y = world_height(s->site.x + x, s->site.z + z) - s->y;
    box(s, 0x8a5a32, x, y + .33f, z, .55f, .37f, .42f);
    box(s, GOLD, x, y + .72f, z, .58f, .06f, .45f);
    if (!s->close) return;
    /* Two hoops and a pale diagonal brace are legible across the wash. */
    for (int i = -1; i <= 1; i += 2) {
        float a = x + i * .36f, b = z + i * .431f;
        face(s, IRON, 1, pt(a - .054f, y + .79f, z - .45f), pt(a + .054f, y + .79f, z - .45f),
             pt(a + .054f, y + .79f, z + .45f), pt(a - .054f, y + .79f, z + .45f));
        face(s, CUT, .95f, pt(x - .48f, y, b), pt(x - .23f, y, b), pt(x + .48f, y + .66f, b),
             pt(x + .23f, y + .66f, b));
        for (int side = -1; side <= 1; side += 2) {
            float d = x + side * .36f;
            face(s, IRON, 1, pt(d - .054f, y, b), pt(d + .054f, y, b), pt(d + .054f, y + .66f, b),
                 pt(d - .054f, y + .66f, b));
        }
    }
}

/* A free span cannot be expressed by the height field. Sweep a ragged
 * polygon through both shoulders, leaving the undercut open to traffic. */
static void sandstone_arch(Scene *s) {
    static const float cut[][3] = {{-12, 2, 8},         {-7.6f, .4f, 10.2f}, {-5.4f, 3.9f, 10.4f},
                                   {-3.7f, 5.7f, 9.4f}, {-.6f, 6.8f, 9.2f},  {2.6f, 6.5f, 8.8f},
                                   {4.8f, 4.7f, 9.5f},  {7.3f, .6f, 10},     {12, 1, 8}};
    static const Color bands[] = {0x87352b, 0xc0613d, 0xf7b375, 0xfaca8b,
                                  0xee9a56, 0xb05336, 0x7d342f, 0x622e2c};
    Point rings[2][8];
    for (int i = 0; i < 9; i++) {
        float x = cut[i][0], low = cut[i][1], top = cut[i][2];
        float z = -18 + .19f * ((i * 2) % 5 - 2), w = 1.1f + .12f * fabsf(x);
        Point *p = rings[i & 1], *q = rings[1 - (i & 1)];
        p[0] = pt(x, low, z - .65f * w);
        p[1] = pt(x, low + .55f, z - w);
        p[2] = pt(x, top - .7f, z - .94f * w);
        p[3] = pt(x, top, z - .73f * w);
        p[4] = pt(x, top - .14f, z + .7f * w);
        p[5] = pt(x, top - .9f, z + w);
        p[6] = pt(x, low + .6f, z + .92f * w);
        p[7] = pt(x, low + .09f, z + .62f * w);
        if (i)
            for (int j = 0; j < 8; j++) {
                int k = (j + 1) & 7;
                face(s, bands[j], .89f + .05f * (i % 3), q[j], p[j], p[k], q[k]);
            }
    }
    rock(s, 0xc87848, -7.f, .9f, -18.f, 2.4f, 7.2f, 2.7f);
    rock(s, 0xb85f38, 7.f, .9f, -18.f, 2.5f, 7.7f, 2.5f);
}

/* A spring over the lower ledge. Its head and feet follow the same
 * terrain samples as the truck, including the variable bed thickness. */
static void canyon_falls(Scene *s) {
    float top = world_height(s->site.x + 13, s->site.z + 6) - s->y;
    float low = world_height(s->site.x + 7, s->site.z + 6) - s->y;
    Point sheet[2][6];
    static const Color water[] = {0xe0ffff, 0x6abdd0, 0xc1f2f9, 0x81d4df, 0xe0ffff};
    static const float disperse[] = {-.96f, -.82f, -.39f, -.14f, .76f, 1};
    static const float reach[] = {.2f, .25f, -.5f, -.32f, .28f, .1f};
    int layers = s->close ? 8 : 4;
    for (int k = 0; k <= layers; k++) {
        float t = (float)k / layers;
        float sway = sinf(s->time * 2.4f + t * 4);
        float y = top + .14f - (top - low + .5f) * t * t;
        float x = 13 - 6 * t, z = 6 + .18f * sway, w = 1.25f + .62f * t;
        Point *p = sheet[k & 1], *q = sheet[1 - (k & 1)];
        float shimmer = .9f + .09f * sinf(17 * t - 6 * s->time);
        for (int i = 0; i < 6; i++) {
            p[i] = pt(x + t * reach[i], y, z + w * disperse[i]);
            if (k && i) face(s, water[i - 1], shimmer, q[i - 1], q[i], p[i], p[i - 1]);
        }
    }
    if (!s->close) return;
    /* Foamy shallows, with a split fringe of airborne spray. */
    Point last = pt(8.65f, low + .08f, 6);
    for (int i = 1; i <= 12; i++) {
        float a = i * .52359878f, wave = .085f * sinf(s->time * 4 + a * 3);
        Point edge = pt(6.9f + 1.75f * cosf(a), low + .08f, 6 + 2.5f * sinf(a));
        triangle(s, i % 2 ? 0x67bec8 : 0x8dd6d9, 1, pt(7, low + .18f, 6), last, edge);
        triangle(s, 0xe6ffff, 1, pt(7, low + .24f, 6),
                 pt(7 + 1.35f * cosf(a), low + .22f, 6 + 1.68f * sinf(a)),
                 pt(7 + cosf(a + .4f), low + .44f + wave, 6 + 1.12f * sinf(a + .4f)));
        last = edge;
    }
}

static void canyon_set(Scene *s, int pocket) {
    float cx, cz;
    world_pocket(pocket, &cx, &cz);
    s->site.x = cx;
    s->site.z = cz;
    s->x = cx - world_origin_x();
    s->y = world_height(cx, cz);
    s->z = cz - world_origin_z();
    int biome = biome_world();
    if (biome < 0 || biome == BIOME_REDROCK) {
        sandstone_arch(s);
        rim_tower(s, 28, -6);
    } else {
        bool ice = biome == BIOME_FROST;
        for (int j = -1; j <= 1; j += 2) {
            float y = world_height(cx + j * 7, cz - 18) - s->y;
            if (ice)
                rock(s, 0x9bdaeb, 7 * j, y, -18, 2.6f, 10 + j * 2, 2.2f);
            else {
                box(s, BARK, 7 * j, y + 2, -18, 1, 6, 1.15f);
                box(s, CUT, 7 * j, y + 7, -18, 1.2f, .43f, 1.38f);
            }
        }
        if (!ice) box(s, OAK, 0, 7.6f, -18, 8.4f, .36f, .52f);
        rock(s, ice ? 0xaddbea : 0x666263, 28, world_height(cx + 28, cz - 6) - s->y, -6, 2, 6, 2);
    }
    /* A pair of small, pale-capped cairns frames the optional traverse
     * just upstream of the arch. Leave both lines clear of the stacks. */
    for (int side = -1; side <= 1; side += 2) {
        float x = 8 + side, z = -31 + .4f * x + 3.75f * side;
        float y = world_height(cx + x, cz + z) - s->y;
        rock(s, 0x793c2f, x, y, z, .64f, .38f, .59f);
        rock(s, 0xdd6a38, x - .06f, y + .28f, z, .48f, .31f, .4f);
        rock(s, 0xffe2ac, x, y + .5f, z, .32f, .29f, .27f);
    }
    for (int i = 0; i < 3; i++) {
        float x, z;
        world_crate_spot(pocket, i, &x, &z, 0);
        supply_crate(s, x - cx, z - cz);
    }
    if (biome != BIOME_FROST && (pocket & 1) == 0) canyon_falls(s);
}

/* Expeditions keep the same approachable footprints and centre lanes.
 * Desert landmarks use stepped battered walls and turquoise inlay. Alpine
 * landmarks use high visibility paint, steel frames and blue ice. */
static void remote_site(Scene *s, int kind, bool cold) {
    const Color wall = cold ? 0x345575 : 0xc87149, pale = cold ? 0xe5f9ff : 0xffcc88;
    const Color accent = cold ? 0xff6624 : 0x297d79;
    switch (kind) {
    case SITE_MINE:
        for (int i = -1; i <= 1; i++) {
            float x = 7 * i;
            int floors = cold ? 1 + (i == 0) : 2 + (i < 0);
            for (int j = 0; j < floors; j++) {
                float y = j * 3.84f, z = 2 + j * 1.42f, d = 6 - j * 1.3f;
                box(s, wall, x, y + 1.64f, z, 3.42f, 2.05f, d);
                box(s, pale, x, y + 3.68f, z, 3.56f, .24f, d + .22f);
                box(s, accent, x, y + 2, z - d, 2.42f, .68f, .11f);
                if (s->close)
                    for (int k = -2; k <= 2; k++)
                        box(s, cold ? pale : BARK, x + 1.22f * k, y + 3.15f, z - d, .12f, .12f, .46f);
            }
        }
        box(s, IRON, 0, 1.3f, -4.35f, 1.44f, 1.55f, .5f);
        if (cold)
            for (int i = -1; i <= 1; i += 2)
                box(s, accent, i * 7, 4.8f, 0, .85f, 1.1f, .94f);
        else
            for (int i = 0; i < 4; i++)
                box(s, pale, 0, .17f * i, -9 + i, 2.2f, .19f, 1.1f);
        break;
    case SITE_TOWER:
        box(s, wall, 0, .36f, 0, 4, 1.05f, 4);
        if (cold) {
            box(s, pale, 0, 11, 0, .67f, 11, .67f);
            box(s, accent, 0, 22, 0, 1.1f, 1.1f, 1.76f);
            for (int i = 0; i < 3; i++) {
                float a = s->time * .86f + i * 2.0943951f;
                Point tip = pt(10 * cosf(a), 22 + 10 * sinf(a), 2);
                triangle(s, pale, 1, pt(0, 22, 2),
                         pt(1.56f * cosf(a + 1.1f), 22 + 1.56f * sinf(a + 1.1f), 2), tip);
                beam(s, pale, .18f, pt(0, 22, 2), tip);
            }
        } else {
            for (int j = 0; j < 7; j++) {
                float w = 3.5f - .34f * j;
                box(s, j % 3 ? wall : pale, 0, 2.8f + 3 * j, 0, w, 1.5f, w);
                box(s, accent, 0, 3.2f + 3 * j, 0, w + .05f, .17f, w + .05f);
            }
            rock(s, GOLD, 0, 22.4f, 0, 1.62f, 3, 1.62f);
        }
        break;
    case SITE_FALLS:
        for (int i = -1; i <= 2; i++)
            for (int j = -1; j <= 1; j++) {
                float x = i * 5 + 3, z = j * 4, h = 7 + 5 * cosf(i * 2 + j) + 5 * (i + 1);
                rock(s, cold ? (j ? 0x83c3de : 0xbdebf5) : wall, x, -1, z, 3.9f, h, 3.26f);
                if (!cold) box(s, pale, x, .76f * h - 1, z, 2.73f, .7f, 2.86f);
            }
        break;
    case SITE_CAVE:
        for (int j = -2; j <= 2; j++) {
            float z = 4 * j;
            TrailPoint t = world_trail(s->site.z + z);
            float x = t.x - s->site.x, y = t.height - s->y;
            for (int i = -1; i <= 1; i += 2) {
                if (cold)
                    box(s, wall, x + i * 7, y + 2, z, 1.2f, 5, 1.32f);
                else
                    rock(s, wall, x + i * 10, y - 1, z, 5.3f, 10, 3.18f);
            }
            box(s, pale, x, y + 7, z, cold ? 9 : 12, cold ? .5f : 1.3f, 2.12f);
            box(s, accent, x, y + 6, z, 7.95f, .24f, .22f);
        }
        break;
    case SITE_BRIDGE: {
        float w = BRIDGE_LENGTH * .5f;
        box(s, pale, 0, -.43f, 0, w, .43f, BRIDGE_WIDTH * .5f);
        for (int j = -1; j <= 1; j += 2) {
            float z = j * (BRIDGE_WIDTH * .5f - .21f);
            box(s, wall, 0, .28f, z, w, .28f, .18f);
            for (int i = -6; i <= 6; i++) {
                box(s, wall, i * 5, .45f, z, .46f, .64f, .32f);
                if (cold && i < 6) {
                    beam(s, accent, .11f, pt(i * 5, .46f, z), pt(i * 5 + 2.5f, 2, z));
                    beam(s, accent, .11f, pt(i * 5 + 2.5f, 2, z), pt(i * 5 + 5, .46f, z));
                }
            }
        }
        break;
    }
    case SITE_CAMP:
        if (cold) {
            rock(s, pale, -3, 0, 0, 2.65f, 3.2f, 3.8f);
            rock(s, accent, 1.47f, 0, -1, 1.56f, 2.47f, 2.4f);
        } else {
            for (int i = -1; i <= 1; i += 2)
                for (int j = -1; j <= 1; j += 2)
                    box(s, BARK, -1 + i * 3.4f, 1.52f, j * 2, .1f, 1.63f, .1f);
            for (int i = -3; i <= 3; i++)
                box(s, i % 2 ? pale : accent, i - 1, 2.95f + .14f * fabsf((float)i), 0, .52f, .065f,
                    2.45f);
        }
        box(s, wall, 1.6f, .38f, 4.14f, .62f, .48f, .53f);
        break;
    }
}
int sites_model(Vtx *v, float cx, float cz, float time) {
    Scene s = {.v = v, .time = time};
    static const float range[] = {240, 540, 300, 300, 320, 105};
    static void (*const build[])(Scene *) = {mine, lookout, falls, cave, bridge, camp};
    int first = (int)floorf((cz - 540) / 3600), last = (int)floorf((cz + 540) / 3600);
    for (int region = first; region <= last; region++)
        for (int i = 0; i < SITE_COUNT; i++) {
            s.site = site_at(i, region);
            float dx = s.site.x - cx, dz = s.site.z - cz;
            float dist = dx * dx + dz * dz;
            if (dist > range[i] * range[i]) continue;
            s.close = dist < 125 * 125;
            s.x = s.site.x - world_origin_x();
            s.y = world_height(s.site.x, s.site.z);
            s.z = s.site.z - world_origin_z();
            if (biome_world() > 0)
                remote_site(&s, i, biome_world() == BIOME_FROST);
            else
                build[i](&s);
        }
    /* The distant walls are terrain. Only the arch, lookout, crates
     * and spring share this draw call with the six district sites. */
    int near = world_pocket_near(cz);
    for (int p = near - 1; p <= near + 1; p++) {
        float px, pz;
        world_pocket(p, &px, &pz);
        float dx = px - cx, dz = pz - cz;
        if (dx * dx + dz * dz > 240.f * 240.f) continue;
        s.close = dx * dx + dz * dz < 95.f * 95.f;
        canyon_set(&s, p);
    }
    return s.n;
}
