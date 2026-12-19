#include "model.h"
#include "world.h"
#include <math.h>

#define PI 3.14159265f
static int box(Vtx *v, int n, float x, float y, float z, float a, float b, float c, unsigned rgb) {
    return mesh_box(v, n, MODEL_CAP, x, y, z, a, b, c, ((rgb >> 16) & 255) / 255.f,
                    ((rgb >> 8) & 255) / 255.f, (rgb & 255) / 255.f, 1);
}
static int wheel(Vtx *v, int n, float x, float y, float z, float spin, bool spare) {
    float sign = x > 0 ? 1 : -1;
    int start = n;
    for (int i = 0; i < 10; i++) {
        float a = spin + .2f * PI * i, b = a + .2f * PI;
        float c = cosf(a), s = sinf(a), d = cosf(b), t = sinf(b);
        float l = i % 2 ? .095f : .16f;
        n = mesh_quad(v, n, MODEL_CAP, -.165f, .42f * c, .42f * s, .165f, .42f * c, .42f * s, .165f,
                      .42f * d, .42f * t, -.165f, .42f * d, .42f * t, l, l, .025f + l, 1);
        float u = sign * .165f;
        n = mesh_quad(v, n, MODEL_CAP, u, .42f * c, .42f * s, u, .42f * d, .42f * t, u, .22f * d,
                      .22f * t, u, .22f * c, .22f * s, .105f, .105f, .13f, 1);
        l = i % 2 ? .58f : .4f;
        n = mesh_tri(v, n, MODEL_CAP, u, .22f * c, .22f * s, u, .22f * d, .22f * t, u, 0, 0, l, l * .97f,
                     l * .87f, 1);
    }
    for (int i = start; i < n; i++) {
        float a = v[i].x, c = v[i].z;
        v[i].x = x + (spare ? c : a);
        v[i].y += y;
        v[i].z = z + (spare ? -a : c);
    }
    return n;
}

int truck_model(Vtx *v, const Truck *t, bool blue, bool ping) {
    int n = 0;
    unsigned paint = blue ? 0x227f9c : 0xd55526;
    unsigned glass = 0x223e49, steel = 0x343943, trim = 0xffe6ae;
    /* Short wheelbase expedition wagon, roof rails and tied-down canvas. */
    n = box(v, n, 0, .49f, 0, .66f, .14f, 1.42f, steel);
    n = box(v, n, 0, .82f, 0, .82f, .28f, 1.54f, paint);
    n = box(v, n, 0, 1.09f, -.42f, .81f, .08f, 1.12f, trim);
    n = box(v, n, 0, 1.44f, -.42f, .746f, .29f, 1.04f, glass);
    n = box(v, n, 0, 1.78f, -.42f, .82f, .07f, 1.12f, trim);
    n = box(v, n, 0, 1.13f, 1.09f, .77f, .048f, .44f, paint);
    n = box(v, n, 0, .8f, 1.548f, .45f, .127f, .025f, steel);
    n = box(v, n, 0, .56f, -1.57f, .91f, .09f, .12f, steel);
    n = box(v, n, 0, .56f, 1.57f, .91f, .09f, .12f, steel);
    n = box(v, n, -.37f, .82f, -1.55f, .17f, .078f, .02f, trim);
    for (int k = -1; k <= 1; k += 2) {
        n = box(v, n, .74f * k, 1.44f, -1.45f, .055f, .3f, .055f, trim);
        n = box(v, n, .74f * k, 1.44f, .59f, .055f, .3f, .055f, trim);
        n = box(v, n, .76f * k, 1.44f, -.35f, .03f, .3f, .055f, trim);
        n = box(v, n, .94f * k, 1.32f, .5f, .12f, .09f, .07f, steel);
        n = box(v, n, .65f * k, .87f, 1.55f, .13f, .112f, .04f, t->lights ? 0xfff4c4 : 0x6d6450);
        if (t->lights)
            n = box(v, n, .65f * k, .87f, 1.62f, .07f, .06f, .02f, 0xfffbe8);
        n = box(v, n, .68f * k, .86f, -1.56f, .095f, .115f, .045f, t->brake ? 0xff442a : 0xa21c1a);
        n = box(v, n, .68f * k, 1.02f, -1.56f, .095f, .039f, .045f, 0xffbf43);
        n = box(v, n, .69f * k, 1.94f, -.42f, .038f, .066f, 1.01f, steel);
        n = box(v, n, 0, 1.92f, -.42f + .78f * k, .72f, .048f, .033f, steel);
        for (int j = -1; j <= 1; j += 2) {
            /* k > 0 is local +X (left). j > 0 is local +Z (nose). */
            int slot = (k > 0 ? 0 : 1) + (j > 0 ? 0 : 2);
            float drop = t->spring[slot];
            n = box(v, n, .8f * k, .89f - drop * .35f, j * 1.04f, .117f, .075f, .49f, steel);
            n = wheel(v, n, k * .84f, .4f - drop, j * 1.06f, t->spin, false);
        }
    }
    n = box(v, n, -.14f, 2.025f, -.73f, .47f, .139f, .38f, 0x897343);
    for (int k = -1; k <= 1; k += 2)
        n = box(v, n, -.14f + .27f * k, 2.03f, -.73f, .039f, .151f, .392f, steel);
    n = wheel(v, n, .18f, 1.028f, -1.722f, 0, true);
    if (ping) n = box(v, n, 0, 2.2f, .18f, .39f, .1f, .13f, 0xffef52);
    float cp = cosf(t->pitch), sp = sinf(t->pitch), cr = cosf(t->roll), sr = sinf(t->roll);
    float cy = cosf(t->yaw), sy = sinf(t->yaw), ox = world_origin_x(), oz = world_origin_z();
    for (int i = 0; i < n; i++) {
        float y = v[i].y * cp + v[i].z * sp, z = -v[i].y * sp + v[i].z * cp;
        float x = v[i].x * cr - y * sr;
        v[i].y = t->y + v[i].x * sr + y * cr;
        v[i].x = t->x - ox + x * cy + z * sy;
        v[i].z = t->z - oz - x * sy + z * cy;
    }
    /* Project a contact shadow over the surface. */
    for (int j = 0; j < 12; j++) {
        float a = j * PI / 6, b = (j + 1) * PI / 6;
        float x = t->x - ox, z = t->z - oz;
        float ax = x + 1.08f * cosf(a) * cy + 1.88f * sinf(a) * sy,
              az = z - 1.08f * cosf(a) * sy + 1.88f * sinf(a) * cy;
        float bx = x + 1.08f * cosf(b) * cy + 1.88f * sinf(b) * sy,
              bz = z - 1.08f * cosf(b) * sy + 1.88f * sinf(b) * cy;
        n = mesh_tri(v, n, MODEL_CAP, x, t->y, z, ax, world_height(ax + ox, az + oz) + .045f, az, bx,
                     world_height(bx + ox, bz + oz) + .045f, bz, .24f, .195f, .146f, 1);
    }
    if (t->winching) {
        float x = t->x - ox + 1.62f * sy, z = t->z - oz + 1.62f * cy, y = t->y + .7f;
        float ax = t->anchor_x - ox, az = t->anchor_z - oz,
              ay = world_height(t->anchor_x, t->anchor_z) + 1.3f;
        n = mesh_quad(v, n, MODEL_CAP, x, y, z, x, y + .057f, z, ax, ay + .057f, az, ax, ay, az, .94f,
                      .68f, .2f, 1);
    }
    return n;
}

/* Ground pool in front of the nose. Drawn with its own tint so night does not swallow it.
 * Forward matches drive: yaw 0 looks along +Z, (sin yaw, cos yaw). */
int headlight_beam(Vtx *v, const Truck *t) {
    if (!t->lights || t->tipped) return 0;
    int n = 0;
    float ox = world_origin_x(), oz = world_origin_z();
    float nose_x = t->x - ox + sinf(t->yaw) * 1.7f;
    float nose_z = t->z - oz + cosf(t->yaw) * 1.7f;
    float nose_y = t->y + .82f;
    for (int i = 0; i < 6; i++) {
        float a0 = (i - 3.f) * .14f, a1 = a0 + .14f;
        float ax = t->x - ox + sinf(t->yaw + a0) * 12.f, az = t->z - oz + cosf(t->yaw + a0) * 12.f;
        float bx = t->x - ox + sinf(t->yaw + a1) * 12.f, bz = t->z - oz + cosf(t->yaw + a1) * 12.f;
        float ay = world_height(ax + ox, az + oz) + .07f, by = world_height(bx + ox, bz + oz) + .07f;
        float hot = i == 2 || i == 3 ? 1.f : .72f;
        n = mesh_tri(v, n, 48, nose_x, nose_y, nose_z, ax, ay, az, bx, by, bz, hot, hot * .84f,
                     hot * .42f, 1);
    }
    return n;
}

/* Camera-centred backdrop rendered without depth writes or fog. */
int sky_model(Vtx *v, float x, float y, float z, float r, float g, float b, float clock) {
    float light = .5f + .5f * cosf((clock - .38f) * 2 * PI);
    int n = 0;
    for (int i = 0; i < 24; i++) {
        float a = i * PI / 12, d = (i + 1) * PI / 12;
        float ax = x + cosf(a) * 500, az = z + sinf(a) * 500, bx = x + cosf(d) * 500,
              bz = z + sinf(d) * 500;
        for (int j = 0; j < 3; j++) {
            float y0 = y + (j == 0   ? -600
                            : j == 1 ? 0
                                     : 230),
                  y1 = y + (j == 0   ? 0
                            : j == 1 ? 230
                                     : 1100);
            int first = n;
            n = mesh_quad(v, n, SKY_CAP, ax, y0, az, bx, y0, bz, bx, y1, bz, ax, y1, az, r, g, b, 1);
            for (int k = first; k < n; k++) {
                float f = v[k].y <= y ? 0 : v[k].y < y + 250 ? .78f : 1;
                v[k].r = r + (.035f + .17f * light - r) * f;
                v[k].g = g + (.06f + .46f * light - g) * f;
                v[k].b = b + (.16f + .59f * light - b) * f;
            }
        }
    }
    float az = clock * 2 * PI - 1.35f, sx = sinf(az), sz = cosf(az);
    float h = 50 + 110 * light;
    float sun = .12f + .88f * light;
    for (int i = 0; i < 18; i++) {
        float a = i * PI / 9, d = (i + 1) * PI / 9, xx = x + sx * 395, zz = z + sz * 395;
        n = mesh_tri(v, n, SKY_CAP, xx, y + h, zz, xx + sz * 23 * cosf(a), y + h + 23 * sinf(a),
                     zz - sx * 23 * cosf(a), xx + sz * 23 * cosf(d), y + h + 23 * sinf(d),
                     zz - sx * 23 * cosf(d), sun, sun * .94f, sun * .76f, 1);
    }
    if (light < .45f) {
        float mx = sinf(az + PI), mz = cosf(az + PI), mh = 90 + 70 * (.45f - light);
        float pale = .55f + .35f * (.45f - light);
        for (int i = 0; i < 14; i++) {
            float a = i * PI / 7, d = (i + 1) * PI / 7, xx = x + mx * 390, zz = z + mz * 390;
            n = mesh_tri(v, n, SKY_CAP, xx, y + mh, zz, xx + mz * 16 * cosf(a), y + mh + 16 * sinf(a),
                         zz - mx * 16 * cosf(a), xx + mz * 16 * cosf(d), y + mh + 16 * sinf(d),
                         zz - mx * 16 * cosf(d), pale, pale, pale * 1.05f, 1);
        }
    }
    return n;
}
