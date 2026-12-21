#include "model.h"
#include "rig.h"
#include "rewards.h"
#include "world.h"
#include "formation.h"
#include <math.h>

#define PI 3.14159265f
static int box(Vtx *v, int n, float x, float y, float z, float a, float b, float c, unsigned rgb) {
    return mesh_box(v, n, MODEL_CAP, x, y, z, a, b, c, ((rgb >> 16) & 255) / 255.f,
                    ((rgb >> 8) & 255) / 255.f, (rgb & 255) / 255.f, 1);
}
static int wheel(Vtx *v, int n, float x, float y, float z, float spin, bool spare, float radius,
                 unsigned rims) {
    float sign = x > 0 ? 1 : -1;
    int start = n;
    for (int i = 0; i < 10; i++) {
        float a = spin + .2f * PI * i, b = a + .2f * PI;
        float c = cosf(a), s = sinf(a), d = cosf(b), t = sinf(b);
        float l = i % 2 ? .095f : .16f;
        n = mesh_quad(v, n, MODEL_CAP, -.165f, radius * c, radius * s, .165f, radius * c, radius * s,
                      .165f, radius * d, radius * t, -.165f, radius * d, radius * t, l, l, .025f + l, 1);
        float u = sign * .165f;
        n = mesh_quad(v, n, MODEL_CAP, u, radius * c, radius * s, u, radius * d, radius * t, u, .22f * d,
                      .22f * t, u, .22f * c, .22f * s, .105f, .105f, .13f, 1);
        /* Contrast between the five spokes and the recesses, with one
         * painted balance mark so slow wheel rotation reads at 400 px. */
        l = i % 2 ? .73f : .22f;
        float red = l, green = l * .97f, blue = l * .87f;
        if (rims) {
            float shade = (i % 2 ? 1.f : .33f) / 255.f;
            red = (rims >> 16) * shade;
            green = ((rims >> 8) & 255) * shade;
            blue = (rims & 255) * shade;
        }
        n = mesh_tri(v, n, MODEL_CAP, u, .22f * c, .22f * s, u, .22f * d, .22f * t, u, 0, 0, red, green,
                     blue, 1);
        if (!spare) {
            n = mesh_tri(v, n, MODEL_CAP, -u, radius * c, radius * s, -u, radius * d, radius * t, -u, 0,
                         0, .10f, .105f, .12f, 1);
            if (i == 0) {
                float edge = sign * .17f;
                n = mesh_quad(v, n, MODEL_CAP, edge, .35f * c, .35f * s, edge, .35f * d, .35f * t, edge,
                              .29f * d, .29f * t, edge, .29f * c, .29f * s, .89f, .74f, .45f, 1);
            }
        }
    }
    for (int i = start; i < n; i++) {
        float a = v[i].x, c = v[i].z;
        v[i].x = x + (spare ? c : a);
        v[i].y += y;
        v[i].z = z + (spare ? -a : c);
    }
    return n;
}

int truck_model(Vtx *v, const Truck *t, int slot, bool ping) {
    int n = 0;
    bool pickup = t->rig == RIG_PICKUP, scout = t->rig == RIG_SCOUT;
    unsigned paint = slot ? player_paint(slot) : pickup ? 0xa52e28 : scout ? 0xe9a231 : 0xd55526;
    unsigned glass = 0x223e49, steel = 0x343943, trim = 0xffe6ae;
    unsigned roof = scout ? 0x57553f : (pickup ? paint : trim);
    // Preserve the slot colour on the roof when wearing desert paint.
    if (t->parts & PART_PAINT) {
        if (slot) roof = paint;
        paint = 0xd8b56a;
    }
    unsigned rims = finish_rgb(t->livery & RIMS);
    if (t->livery & PAINTS) {
        paint = finish_rgb(t->livery & PAINTS);
        roof = slot                             ? player_paint(slot)
               : (t->livery & (1u << FOLKLORE)) ? 0xbe9142
               : (t->livery & (1u << SALVAGE))  ? steel
                                                : trim;
    }
    float back = pickup ? -.39f : scout ? -.68f : -1.45f;
    float length = (.59f - back) * .5f, centre = .59f - length;
    n = box(v, n, 0, .49f, 0, .66f, .14f, 1.42f, steel);
    n = box(v, n, 0, .82f, 0, .82f, .28f, 1.54f, paint);
    n = box(v, n, 0, 1.09f, centre, .81f, .08f, length + .1f, roof);
    n = box(v, n, 0, 1.44f, centre, .746f, .29f, length + .01f, glass);
    n = box(v, n, 0, 1.78f, centre, .82f, .07f, length + .09f, roof);
    if (pickup || scout) {
        float bed = (back - 1.54f) * .5f;
        n = box(v, n, 0, 1.105f, bed, .75f, .016f, back - bed, steel);
        for (int k = -1; k <= 1; k += 2) {
            n = box(v, n, .76f * k, 1.21f, bed, .054f, .11f, back - bed, paint);
            if (scout) n = box(v, n, .68f * k, 1.46f, -1.25f, .05f, .33f, .051f, steel);
        }
        n = box(v, n, 0, 1.21f, -1.5f, .79f, .11f, .04f, paint);
        if (scout) n = box(v, n, 0, 1.77f, -1.25f, .73f, .05f, .051f, steel);
    }
    n = box(v, n, 0, 1.13f, 1.09f, .77f, .048f, .44f, paint);
    if (t->livery & STRIPES) {
        unsigned rgb = finish_rgb(t->livery & STRIPES);
        float r = (rgb >> 16) / 255.f, g = ((rgb >> 8) & 255) / 255.f, b = (rgb & 255) / 255.f;
        /* Decals clear the actual hood and both sides of all three body shapes. */
        for (int k = -1; k <= 1; k += 2) {
            float x = k * .824f, a = k * .20f - .12f, d = a + .24f;
            n = mesh_quad(v, n, MODEL_CAP, x, .82f, -1.53f * k, x, .99f, -1.53f * k, x, .99f, 1.53f * k,
                          x, .82f, 1.53f * k, r, g, b, 1);
            n = mesh_quad(v, n, MODEL_CAP, a, 1.183f, 1.52f, d, 1.183f, 1.52f, d, 1.183f, .66f, a,
                          1.183f, .66f, r, g, b, 1);
            n = mesh_quad(v, n, MODEL_CAP, a, 1.855f, .66f, d, 1.855f, .66f, d, 1.855f, back - .07f, a,
                          1.855f, back - .07f, r, g, b, 1);
        }
    }
    n = box(v, n, 0, .8f, 1.548f, .45f, .127f, .025f, steel);
    /* Thin slats, side steps and spring seats stay readable in the garage
     * without a texture atlas. Keep detail behind each wheel's inner face. */
    for (int j = -1; j <= 1; j++)
        n = box(v, n, 0, .825f + j * .075f, 1.577f, .385f, .012f, .012f, 0x939997);
    n = box(v, n, 0, .83f, 1.602f, .088f, .056f, .022f, 0xe7be6a);
    n = box(v, n, 0, .56f, -1.57f, .91f, .09f, .12f, steel);
    n = box(v, n, 0, .56f, 1.57f, .91f, .09f, .12f, steel);
    n = box(v, n, -.37f, .82f, -1.55f, .17f, .078f, .02f, trim);
    for (int k = -1; k <= 1; k += 2) {
        n = box(v, n, .74f * k, 1.44f, back, .055f, .3f, .055f, roof);
        n = box(v, n, .74f * k, 1.44f, .59f, .055f, .3f, .055f, trim);
        if (!pickup && !scout) n = box(v, n, .76f * k, 1.44f, -.35f, .03f, .3f, .055f, trim);
        n = box(v, n, .85f * k, .57f, 0, .085f, .048f, .515f, steel);
        n = box(v, n, .828f * k, 1.015f, back + .24f, .014f, .025f, .113f, steel);
        n = box(v, n, .94f * k, 1.32f, .5f, .12f, .09f, .07f, steel);
        n = box(v, n, .65f * k, .87f, 1.55f, .13f, .112f, .04f, t->lights ? 0xfff4c4 : 0x6d6450);
        if (t->lights) {
            /* The lenses emit light even when the world is tinted for night. */
            int lens = n;
            n = box(v, n, .65f * k, .87f, 1.62f, .117f, .098f, .02f, 0xfffbe8);
            for (int j = lens; j < n; j++) {
                v[j].r *= 8;
                v[j].g *= 6;
                v[j].b *= 3;
            }
        }
        n = box(v, n, .68f * k, .86f, -1.56f, .095f, .115f, .045f, t->brake ? 0xff442a : 0xa21c1a);
        n = box(v, n, .68f * k, 1.02f, -1.56f, .095f, .039f, .045f, 0xffbf43);
        if (t->kit & KIT_RACK) {
            n = box(v, n, .69f * k, 1.94f, centre, .038f, .081f, length + .04f, steel);
            n = box(v, n, 0, 1.92f, centre + .86f * length * k, .72f, .048f, .033f, steel);
        }
        for (int j = -1; j <= 1; j += 2) {
            /* k > 0 is local +X (left). j > 0 is local +Z (nose). */
            int slot = (k > 0 ? 0 : 1) + (j > 0 ? 0 : 2);
            float drop = t->spring[slot] + lift_height(t->kit);
            n = box(v, n, .8f * k, .89f - drop * .35f, j * 1.04f, .117f, .075f, .49f, steel);
            n = box(v, n, .59f * k, .485f - .5f * drop, j * 1.06f, .058f, .155f + .5f * drop, .066f,
                    (t->kit & KIT_LIFT) ? 0xd7a639 : steel);
            int start = n;
            n = wheel(v, n, k * .84f, .4f - drop, j * 1.06f, t->spin + t->phase[slot], false,
                      tyre_radius(t->kit), rims);
            if (j > 0 && t->steer != 0.f) {
                float a = -.46f * t->steer, c = cosf(a), s = sinf(a);
                for (int i = start; i < n; i++) {
                    float x = v[i].x - k * .84f, z = v[i].z - 1.06f;
                    v[i].x = k * .84f + c * x + s * z;
                    v[i].z = 1.06f + c * z - s * x;
                }
            }
        }
    }
    /* Steel hitch and recovery eyes on both bumpers. */
    for (int k = -1; k <= 1; k += 2) {
        n = box(v, n, 0, .58f, k * 1.703f, .14f, .065f, .10f, steel);
        n = box(v, n, 0, .58f, k * 1.804f, .084f, .047f, .032f, 0xeea436);
    }
    if (t->kit & KIT_RACK) {
        n = box(v, n, -.14f, 2.025f, centre, .44f, .139f, .37f, 0x897343);
        n = box(v, n, .48f, 2.03f, centre, .13f, .14f, .35f, 0xb44120);
        for (int k = -1; k <= 1; k += 2)
            n = box(v, n, -.14f + .27f * k, 2.03f, centre, .039f, .151f, .38f, steel);
    }
    if (t->kit & KIT_CARGO) {
        float y = pickup ? 1.44f : (t->kit & KIT_RACK) ? 2.46f : 2.15f;
        float z = pickup ? -.94f : centre;
        n = box(v, n, 0, y, z, .56f, .29f, .39f, 0xe0953b);
        for (int k = -1; k <= 1; k += 2)
            n = box(v, n, .39f * k, y, z, .05f, .30f, .40f, steel);
        n = box(v, n, 0, y, z - .396f, .17f, .12f, .01f, trim);
    }
    if (!pickup)
        n = wheel(v, n, .18f, 1.028f, -1.722f, 0, true, tyre_radius(t->kit), rims);
    else
        n = box(v, n, 0, 1.04f, -1.55f, .36f, .04f, .016f, trim);
    if (ping) n = box(v, n, 0, (t->kit & KIT_CARGO) ? 2.91f : 2.28f, centre, .39f, .1f, .13f, 0xffef52);
    /* Fitted parts add vertices only when that crate has been opened. */
    if (t->parts & PART_LIGHT) {
        unsigned lamp = t->lights ? 0xfff6c8 : 0x8a8474;
        n = box(v, n, 0, 1.96f, centre + .15f, .46f, .04f, .07f, steel);
        n = box(v, n, -.22f, 1.96f, centre + .23f, .07f, .028f, .012f, lamp);
        n = box(v, n, .22f, 1.96f, centre + .23f, .07f, .028f, .012f, lamp);
    }
    if (t->parts & PART_SNORKEL) {
        n = box(v, n, .78f, 1.35f, .95f, .035f, .42f, .035f, steel);
        n = box(v, n, .70f, 1.74f, 1.12f, .11f, .028f, .04f, steel);
    }
    if (t->grime > .02f) {
        float mud_r = t->coat == 2 ? .78f : .42f;
        float mud_g = t->coat == 2 ? .64f : .30f;
        float mud_b = t->coat == 2 ? .38f : .18f;
        float k = fminf(.85f, t->grime);
        for (int i = 0; i < n; i++) {
            if (v[i].y > 1.15f) continue;
            float w = k * (1.15f - v[i].y) / 1.15f;
            v[i].r = v[i].r * (1 - w) + mud_r * w;
            v[i].g = v[i].g * (1 - w) + mud_g * w;
            v[i].b = v[i].b * (1 - w) + mud_b * w;
        }
    }
    float cp = cosf(t->pitch), sp = sinf(t->pitch), cr = cosf(t->roll), sr = sinf(t->roll);
    float cy = cosf(t->yaw), sy = sinf(t->yaw), ox = world_origin_x(), oz = world_origin_z();
    for (int i = 0; i < n; i++) {
        float dy = v[i].y - TRUCK_PIVOT;
        float y = dy * cp + v[i].z * sp, z = -dy * sp + v[i].z * cp;
        float x = v[i].x * cr - y * sr;
        v[i].y = t->y + TRUCK_PIVOT + v[i].x * sr + y * cr;
        v[i].x = t->x - ox + x * cy + z * sy;
        v[i].z = t->z - oz - x * sy + z * cy;
    }
    /* Keep the whole shadow on the ground, including its centre in a jump. */
    bool below = under_viaduct(t->x, t->y, t->z);
    float ground = below ? world_mesh_height(t->x, t->z) : world_height(t->x, t->z);
    for (int j = 0; j < 12 && t->y - ground < 3.f; j++) {
        float a = j * PI / 6, b = (j + 1) * PI / 6;
        float x = t->x - ox, z = t->z - oz;
        float ax = x + 1.08f * cosf(a) * cy + 1.88f * sinf(a) * sy,
              az = z - 1.08f * cosf(a) * sy + 1.88f * sinf(a) * cy;
        float bx = x + 1.08f * cosf(b) * cy + 1.88f * sinf(b) * sy,
              bz = z - 1.08f * cosf(b) * sy + 1.88f * sinf(b) * cy;
        float ay = below ? world_mesh_height(ax + ox, az + oz) : world_height(ax + ox, az + oz);
        float by = below ? world_mesh_height(bx + ox, bz + oz) : world_height(bx + ox, bz + oz);
        n = mesh_tri(v, n, MODEL_CAP, x, ground + .045f, z, ax, ay + .045f, az,
                     bx, by + .045f, bz, .24f, .195f, .146f, 1);
    }
    if (t->winching) {
        float x = t->x - ox + 1.62f * sy, z = t->z - oz + 1.62f * cy, y = t->y + .7f;
        float ax = t->anchor_x - ox, az = t->anchor_z - oz,
              ay = t->anchor_y;
        n = mesh_quad(v, n, MODEL_CAP, x, y, z, x, y + .057f, z, ax, ay + .057f, az, ax, ay, az, .94f,
                      .68f, .2f, 1);
    }
    return n;
}

typedef struct {
    float x, y, z;
} Hitch;
static Hitch hitch(const Truck *t, const Truck *other) {
    float sy = sinf(t->yaw), cy = cosf(t->yaw);
    float end = (other->x - t->x) * sy + (other->z - t->z) * cy > 0 ? 1.81f : -1.81f;
    float y = .58f - TRUCK_PIVOT;
    float dy = y * cosf(t->pitch) + end * sinf(t->pitch), dz = end * cosf(t->pitch) - y * sinf(t->pitch);
    float dx = -dy * sinf(t->roll);
    return (Hitch){t->x - world_origin_x() + dx * cy + dz * sy, t->y + TRUCK_PIVOT + dy * cosf(t->roll),
                   t->z - world_origin_z() + dz * cy - dx * sy};
}

int tow_model(Vtx *v, int n, const Truck *a, const Truck *b) {
    Hitch start = hitch(a, b), end = hitch(b, a), prev = start;
    float dx = end.x - start.x, dz = end.z - start.z;
    float k = .034f / fmaxf(.01f, hypotf(dx, dz));
    float x = k * dz, z = -k * dx;
    for (int i = 1; i <= 8; i++) {
        float u = i * .125f;
        Hitch next = {start.x + u * dx, start.y + (end.y - start.y) * u - .38f * u * (1 - u),
                      start.z + u * dz};
        if (i < 8) {
            float px = next.x + world_origin_x(), pz = next.z + world_origin_z();
            float y = under_viaduct(px, next.y, pz) ? world_mesh_height(px, pz) : world_height(px, pz);
            next.y = fmaxf(next.y, y + .15f);
        }
        float g = i == 1 || i == 8 ? .32f : .75f;
        n = mesh_quad(v, n, MODEL_CAP, prev.x, prev.y - .038f, prev.z, prev.x, prev.y + .038f, prev.z,
                      next.x, next.y + .038f, next.z, next.x, next.y - .038f, next.z, 1, g, .12f, 1);
        n = mesh_quad(v, n, MODEL_CAP, prev.x - x, prev.y, prev.z - z, prev.x + x, prev.y, prev.z + z,
                      next.x + x, next.y, next.z + z, next.x - x, next.y, next.z - z, 1, g, .16f, 1);
        prev = next;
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
        /* At high camera pitches the lens can see straight overhead.
         * Close the cylinder with the same colour as its upper edge. */
        n = mesh_tri(v, n, SKY_CAP, ax, y + 1100, az, bx, y + 1100, bz, x, y + 1100, z,
                     .035f + .17f * light, .06f + .46f * light, .16f + .59f * light, 1);
        v[n - 1].r *= .60f;
        v[n - 1].g *= .81f;
        v[n - 1].b *= .92f;
    }
    if (light < .28f) {
        /* Fixed points in the upper sky. Rebuild from the same seed so
         * the two drivers see the same stars regardless of position. */
        uint32_t seed = 4981;
        for (int i = 0; i < 136; i++) {
            seed = seed * 1664525u + 1013904223u;
            float u = x + (int)(seed >> 22) - 512, size = .85f + ((seed >> 10) & 7) * .16f;
            seed = seed * 1664525u + 1013904223u;
            float w = z + (int)(seed >> 22) - 512;
            float tint = (.28f - light) * (1.1f + .28f * ((seed >> 9) & 7));
            n = mesh_tri(v, n, SKY_CAP, u - size, y + 420, w - size, u + size, y + 420, w - size, u,
                         y + 420, w + size, .05f + tint, .09f + tint, .15f + tint, 1);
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
