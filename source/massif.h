#pragma once
#include "world.h"
#include <math.h>
#include <stddef.h>

/* One block of jointed bedrock, in metres. The finest shell also carries
 * the wheels, regardless of which distant silhouette is being drawn. */
typedef struct {
    float x, z, base, rx, rz, h;
    uint32_t key;
    int style; /* granite, red sandstone, pale limestone */
} Massif;
typedef struct {
    float x, y, z;
} MassPoint;
typedef struct {
    Massif m;
    MassPoint p[29]; /* foot, shoulder, crown, centre */
    bool terrace;
} Shape;

/* Two fractures split the opposing shoulders. Both narrow to a point
 * at the foot. Coarser meshes keep the broad, sloping upper surface. */
// clang-format off
#define MS_SIDE(i,j) {i,j,8+j}, {i,8+j,8+i}
#define MS_CAP(i,j) {8+i,8+j,18+i}, {8+j,18+j,18+i}, {18+i,18+j,28}
#define MS_FACE(i,j) MS_SIDE(i,j), MS_CAP(i,j)
#define MS_SPLIT(i,k,j) {i,j,8+j}, {i,8+j,8+k}, {i,8+k,8+i}, MS_CAP(i,k), MS_CAP(k,j)
#define MS_LOW(i,j) MS_SIDE(i,j), {8+i,8+j,28}
static const uint8_t massif_faces[][3] = {
    MS_SPLIT(0,8,1), MS_FACE(1,2), MS_FACE(2,3), MS_FACE(3,4),
    MS_SPLIT(4,9,5), MS_FACE(5,6), MS_FACE(6,7), MS_FACE(7,0),
    MS_LOW(0,1), MS_LOW(1,2), MS_LOW(2,3), MS_LOW(3,4),
    MS_LOW(4,5), MS_LOW(5,6), MS_LOW(6,7), MS_LOW(7,0),
    MS_LOW(0,2), MS_LOW(2,3), MS_LOW(3,5), MS_LOW(5,6), MS_LOW(6,0)
};
/* Reinvest the fracture vertices in a walkable lower bed and a recessed
 * upper bed. Two broken corners widen the shelf where it meets the wall.
 * Same triangle budgets as the granite and the same buried foot. */
#define MS_BED(i,j,a,b) {8+i,8+j,16+b}, {8+i,16+b,16+a}
#define MS_RIM(i,k,j,a,b) {i,k,a}, {k,j,b}, {k,b,a}
#define MS_TOP(i,j) {16+i,16+j,22+i}, {16+j,22+j,22+i}, {22+i,22+j,28}
#define MS_BENCH(i,k,j,a,b) MS_RIM(i,k,j,8+i,8+j), {8+i,8+j,22+b}, {8+i,22+b,22+a}, {22+a,22+b,28}
static const uint8_t terrace_faces[][3] = {
    MS_SIDE(0,1), MS_SIDE(1,2), MS_SIDE(2,3), MS_SIDE(3,4),
    MS_SIDE(4,5), MS_SIDE(5,6), MS_SIDE(6,7), MS_SIDE(7,0),
    MS_RIM(8,9,10,16,17), MS_BED(2,3,1,2), MS_BED(3,4,2,3),
    MS_RIM(12,13,14,19,20), MS_BED(6,7,4,5), MS_BED(7,0,5,0),
    MS_TOP(0,1), MS_TOP(1,2), MS_TOP(2,3), MS_TOP(3,4), MS_TOP(4,5), MS_TOP(5,0),
    MS_BENCH(0,1,2,0,1), MS_BENCH(2,3,4,1,3), MS_BENCH(4,5,6,3,4), MS_BENCH(6,7,0,4,0),
    MS_LOW(0,2), MS_LOW(2,3), MS_LOW(3,5), MS_LOW(5,6), MS_LOW(6,0)
};
// clang-format on
#undef MS_BENCH
#undef MS_TOP
#undef MS_RIM
#undef MS_BED
#undef MS_LOW
#undef MS_SPLIT
#undef MS_FACE
#undef MS_CAP
#undef MS_SIDE

static inline void massif_form(Shape *s, Massif m) {
    s->m = m;
    MassPoint *p = s->p;
    p[28] = (MassPoint){m.x, m.base + m.h, m.z};
    uint32_t k = m.key * 2654435761u;
    int climate = biome_world();
    bool bedded = climate == BIOME_REDROCK || (climate < 0 && m.style);
    bool ice = climate == BIOME_FROST;
    bool low = m.h * 4 < m.rx + m.rz;
    /* Sedimentary joints share a strike. A few rounded fins survive
     * between the benches. Granite sheds curved sheets that end in one
     * steep face. In ice the long, abraded shoulder faces up-valley. */
    bool fin = bedded && !low && (m.key & 12) == 4;
    s->terrace = !low && !fin && ((bedded && (m.key & 3)) || (m.key & 3) == 2 || (ice && (m.key & 1)));
    float course = .23f + .025f * ((m.key >> 16) & 15);
    float turn = ((int)(k & 31) - 15) * (bedded ? .012f : .023f);
    float span = .999f / (1 + fabsf(turn));
    float pitch = low ? .020f : bedded ? .005f : .012f;
    float tx = ((int)((k >> 5) & 15) - 7) * pitch;
    float tz = ((int)((k >> 9) & 15) - 7) * pitch;
    float wear = bedded && !fin ? .47f : ice ? .36f : .22f;
    float sink = (m.h < 1.5f ? .10f : .47f) + .08f * m.h;
    float tilt = low ? .16f * (m.rx + m.rz) : m.h * (bedded ? .083f : .17f);
    for (int i = 0; i < 8; i++) {
        int j = (i + (m.key >> 13)) & 7;
        k = k * 1664525u + 1013904223u;
        float cut = wear + (k >> 28) * .027f;
        float u = (j == 0 || j > 4 ? -1 : 1) * (j & 2 ? 1 : cut);
        float v = (j < 3 || j == 7 ? -1 : 1) * (j & 2 ? cut : 1);
        float dx = m.rx * span * (u + turn * v), dz = m.rz * span * (v - turn * u);
        float x = m.x + dx, z = m.z + dz;
        float bed = fminf(m.base + tilt, world_height(x, z));
        p[i] = (MassPoint){x, bed - sink, z};
        /* The shoulder and crown stay on the same ray as the foot.
         * Inset them monotonically so the collision surface remains
         * single-valued even at a deeply chipped corner. */
        float lean = (u * tx + v * tz) * m.h + fmaxf(-tilt, bed - m.base);
        float lee = ice ? .5f - .5f * v : .5f + (m.key & 1 ? .5f : -.5f) * u;
        if (s->terrace) {
            float outer = .82f + .010f * ((k >> 24) & 15);
            float y = m.base + m.h * (course + .003f * ((k >> 16) & 15));
            p[8 + i] = (MassPoint){m.x + outer * dx, y + outer * lean, m.z + outer * dz};
            if (i == 1 || i == 5) continue;
            int j = i - (i > 1) - (i > 5);
            float inset = .695f - .18f * lee + .007f * ((k >> 20) & 15);
            float r = inset - .075f - .008f * ((k >> 12) & 15);
            p[16 + j] = (MassPoint){m.x + inset * dx, y + inset * lean + .052f * m.h, m.z + inset * dz};
            p[22 + j] = (MassPoint){m.x + r * dx, m.base + r * lean + .96f * m.h, m.z + r * dz};
            continue;
        }
        float round = bedded ? (fin ? .85f : .16f) : lee;
        float b = (low ? .55f : .895f - .19f * round) + ((k >> 24) & 15) * .005f;
        float c = b * ((low ? .57f : .86f - .34f * round) + ((k >> 20) & 15) * .006f);
        float rim = (low ? .49f : .855f - .20f * round) + ((k >> 16) & 15) * .005f;
        float cap = .953f - .045f * round + ((k >> 12) & 15) * .003f;
        p[8 + i] = (MassPoint){m.x + b * dx, m.base + b * lean + rim * m.h, m.z + b * dz};
        p[18 + i] = (MassPoint){m.x + c * dx, m.base + c * lean + cap * m.h, m.z + c * dz};
    }
    /* A straight edge between two buried corners can bridge a gully.
     * Probe the longer edges every 2.5 m or less. Give steep slopes an
     * extra margin for curvature between samples. */
    for (int i = 0; i < 8; i++) {
        MassPoint *a = p + i, *b = p + ((i + 1) & 7);
        float dx = b->x - a->x, dz = b->z - a->z;
        int count = 1 + (int)((m.h < 2 ? .72f : .4f) * sqrtf(dx * dx + dz * dz));
        float drop = 0;
        for (int j = 1; j < count; j++) {
            float t = (float)j / count;
            float y = a->y + (b->y - a->y) * t;
            float gap = y + sink - world_height(a->x + t * dx, a->z + t * dz);
            if (gap > drop) drop = gap;
        }
        drop += fabsf(a->y - b->y) * .14f;
        a->y -= drop;
        b->y -= drop;
    }
    if (s->terrace) return;
    for (int i = 0; i < 2; i++) {
        MassPoint a = p[8 + 4 * i], b = p[9 + 4 * i];
        float t = .22f + .033f * ((k >> (5 * i)) & 7);
        float reach = i ? .78f : .91f;
        float dx = reach * (a.x + t * (b.x - a.x) - m.x);
        float dz = reach * (a.z + t * (b.z - a.z) - m.z);
        float h = a.y + t * (b.y - a.y);
        float width = low ? .62f : bedded ? .84f : .72f;
        float y = p[18 + 4 * i].y + t * (p[19 + 4 * i].y - p[18 + 4 * i].y);
        p[16 + i] = (MassPoint){m.x + dx, h - .13f * m.h, m.z + dz};
        p[26 + i] = (MassPoint){m.x + width * dx, y - .064f * m.h, m.z + width * dz};
    }
}

static inline MassPoint massif_delta(MassPoint a, MassPoint b) {
    return (MassPoint){a.x - b.x, a.y - b.y, a.z - b.z};
}
static inline int massif_mesh(const Shape *s, Vtx *v, int n, int cap, int lod) {
    int first = lod == 0 ? 0 : lod == 1 ? 48 : 72;
    int end = lod == 0 ? 48 : lod == 1 ? 72 : 87;
    if (cap - n < 3 * (end - first)) return n;
    /* Sky fill, direct light and freshly exposed upper bed. Separate
     * snow from the blue ice along the shoulder, including at a distance. */
    static const float tint[][9] = {
        {.21f, .24f, .33f, .73f, .67f, .56f, .84f, .80f, .71f},
        {.38f, .13f, .16f, .93f, .44f, .24f, 1.f, .65f, .42f},
        {.32f, .27f, .29f, .86f, .74f, .56f, .96f, .88f, .73f},
        {.10f, .22f, .40f, .51f, .76f, .87f, .98f, .98f, 1.f}};
    int climate = biome_world();
    const float *stone = tint[climate == BIOME_REDROCK ? 1
                              : climate == BIOME_FROST ? 3
                              : climate == BIOME_PINE  ? 0
                                                       : s->m.style];
    bool frost = climate == BIOME_FROST;
    float grain = .86f + .009f * ((s->m.key >> 23) & 15);
    /* Blend the light at shared corners, retaining part of the plane
     * normal so chipped faces still read at 400 x 240. Bake once per
     * stream refresh. The contact shell and vertex count stay fixed. */
    float sun[48], soft[29] = {0};
    uint8_t weight[29] = {0};
    const uint8_t (*faces)[3] = s->terrace ? terrace_faces : massif_faces;
    for (int i = first; i < end; i++) {
        const uint8_t *ids = faces[i];
        MassPoint a = s->p[ids[0]], u = massif_delta(s->p[ids[1]], a), w = massif_delta(s->p[ids[2]], a);
        float x = u.z * w.y - u.y * w.z, y = u.x * w.z - u.z * w.x, z = u.y * w.x - u.x * w.y;
        float dot = .49f * x + .71f * y - .26f * z;
        float f = .22f + dot / sqrtf(x * x + y * y + z * z + 1e-14f);
        sun[i - first] = f = f < 0 ? 0 : f > 1 ? 1 : f;
        for (int j = 0; j < 3; j++) {
            soft[ids[j]] += f;
            weight[ids[j]]++;
        }
    }
    for (int i = 0; i < 29; ++i)
        if (weight[i]) soft[i] *= .64f / weight[i];
    for (int i = first; i < end; i++) {
        const uint8_t *ids = faces[i];
        bool ledge = s->terrace && !lod && i >= 16 && i < 30;
        bool cover = s->terrace ? (ledge || ids[0] >= 22 || (lod == 2 && ids[0] >= 8)) : ids[0] >= 8;
        for (int j = 0; j < 3; j++) {
            int id = ids[j];
            MassPoint p = s->p[id];
            bool split = !s->terrace && (id == 16 || id == 17 || id == 26 || id == 27);
            float light = .36f * sun[i - first] + soft[id];
            float f = grain * (id < 8 ? .45f : split ? .63f : cover ? 1 : .93f);
            if (s->terrace && id >= 16 && id < 22) f *= ledge ? .8f : .58f;
            const float *lit = stone + (cover ? 6 : 3);
            const float *shade = stone;
            if (cover && frost) {
                static const float snow[] = {.39f, .61f, .86f};
                shade = snow;
                f = (id < 18 ? .84f : .985f) * (split ? .86f : 1);
                if (ledge) f = id < 16 ? .99f : .76f;
            }
            v[n++] = (Vtx){p.x, p.y, p.z, f * (shade[0] + light * (lit[0] - shade[0])),
                           f * (shade[1] + light * (lit[1] - shade[1])),
                           f * (shade[2] + light * (lit[2] - shade[2])), 1};
        }
    }
    return n;
}

/* In wheel coordinates x runs forward and z across the axle. A point
 * on the tread at lateral offset v and depth d has
 *   z = c*v + s*d,  hub height = y + c*d - s*v,  x*x + d*d <= r*r.
 * The highest support is either tangent to a face, on a triangle edge
 * or at a corner. Keep the full .33 m tread even on narrow creases. */
static inline float massif_edge(MassPoint a, MassPoint e, float r, float c, float s, float best) {
    const float w = .165f;
    float dx = e.x - a.x, dz = e.z - a.z, dy = e.y - a.y;
    float rr = r * r;
    if (fabsf(a.x) <= r) {
        float d = sqrtf(rr - a.x * a.x);
        if (fabsf(a.z) <= c * w + s * d) {
            float y = a.y + (c == 0 || a.z < s * d - c * w ? (w + c * a.z) / s : (d - s * a.z) / c);
            if (y > best) best = y;
        }
    }
    if ((a.x > r && e.x > r) || (a.x < -r && e.x < -r)) return best;
    /* Tangency of the edge to the curved tread, between the shoulders. */
    if (dx != 0 && c > 0) {
        float b = c * dy - s * dz;
        float norm = r / sqrtf(dx * dx + b * b);
        float t = (((dx > 0) ? b : -b) * norm - a.x) / dx;
        if (t > 0 && t < 1) {
            float d = fabsf(dx) * norm, z = a.z + t * dz;
            if (fabsf(z - s * d) <= w * c) {
                float y = a.y + t * dy + (d - s * z) / c;
                if (y > best) best = y;
            }
        }
    }
    /* On a shoulder v is fixed. Intersect the edge's projection
     * dz*x - s*dx*d = k with the tyre circle, including steep lips. */
    float b = s * dx;
    float len = dz * dz + b * b;
    if (len == 0) return best;
    float inv = 1 / len;
    for (int sign = -1; sign <= 1; sign += 2) {
        float v = w * sign;
        float k = (dz * a.x - dx * (a.z - c * v)) * inv;
        float half = rr * inv - k * k;
        if (half < 0) continue;
        float j = sqrtf(half);
        for (int side = -1; side <= 1; side += 2) {
            float x = k * dz + side * j * b, d = -k * b + side * j * dz;
            float t = fabsf(dx) > fabsf(dz) ? (x - a.x) / dx : (s * d + c * v - a.z) / dz;
            if (t < 0 || t > 1) continue;
            float y = a.y + t * dy + c * d - s * v;
            if (y > best) best = y;
        }
    }
    return best;
}

static inline float massif_hub(const Shape *shape, float x, float z, float fx, float fz, float radius,
                               const TyrePlane *plane) {
    const float miss = -1e8f;
    float reach = radius > 0 ? radius + .165f : 0;
    if (fabsf(x - shape->m.x) > shape->m.rx + reach || fabsf(z - shape->m.z) > shape->m.rz + reach)
        return miss;
    float c = plane ? plane->cos_roll : 1, s = plane ? plane->sin_roll : 0;
    float flip = c * s < 0 ? -1 : 1;
    c = fabsf(c);
    s = fabsf(s);
    if (!radius) {
        fx = 1;
        fz = 0;
    } else if (fx == 0 && fz == 0)
        return miss;
    const float w = .165f;
    float width = radius > 0 ? w * c + radius * s : 0;
    MassPoint p[29];
    uint8_t outside[29];
    for (int i = 0; i < 29; i++) {
        MassPoint a = shape->p[i];
        float dx = a.x - x, dz = a.z - z;
        float t = fx * dx + fz * dz, q = flip * (fz * dx - fx * dz);
        p[i] = (MassPoint){t, a.y, q};
        outside[i] = (t < -radius ? 1 : t > radius ? 2 : 0) | (q < -width ? 4 : q > width ? 8 : 0);
    }
    float best = miss;
    const uint8_t (*faces)[3] = shape->terrace ? terrace_faces : massif_faces;
    for (int i = 0; i < 48; i++) {
        const uint8_t *ids = faces[i];
        if (outside[ids[0]] & outside[ids[1]] & outside[ids[2]]) continue;
        MassPoint a = p[ids[0]], b = p[ids[1]], d = p[ids[2]];
        MassPoint u = massif_delta(b, a), v = massif_delta(d, a);
        float area = u.x * v.z - u.z * v.x;
        if (area == 0) continue;
        float inv = 1 / area;
        float t = -a.x, q = -a.z, dy = 0;
        if (radius) {
            float g = (u.y * v.z - u.z * v.y) * inv;
            float bank = (u.x * v.y - u.y * v.x) * inv;
            float normal = c + s * bank;
            float dist = sqrtf(g * g + normal * normal);
            if (dist == 0) dist = 1;
            float arc = normal * (radius / dist);
            float side = c * bank > s ? w : -w;
            t += g * (radius / dist);
            q += s * arc + c * side;
            dy = c * arc - s * side;
        }
        float r = (t * v.z - q * v.x) * inv, h = (u.x * q - u.z * t) * inv;
        if (r >= -1e-6f && h >= -1e-6f && r + h <= 1.000001f) {
            float y = a.y + u.y * r + v.y * h + dy;
            if (!radius) return y;
            if (y > best) best = y;
        } else if (radius) {
            best = massif_edge(a, b, radius, c, s, best);
            best = massif_edge(b, d, radius, c, s, best);
            best = massif_edge(d, a, radius, c, s, best);
        }
    }
    return best;
}
static inline float massif_top(const Shape *s, float x, float z) {
    return massif_hub(s, x, z, 1, 0, 0, NULL);
}
static inline float massif_tyre(const Shape *s, float x, float z, float fx, float fz, float radius) {
    return massif_hub(s, x, z, fx, fz, radius, NULL) - radius;
}
