#include "massif.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

/* An inclined, slightly folded substrate. Keep this test independent of
 * the game's streaming, placement rules and other rocks. */
float world_height(float x, float z) {
    return 53.f + .19f * (x + 15) - .24f * (z - 30) + .014f * (x + 15) * (z - 30);
}

int biome_world(void) {
    return -1;
}
static Vtx mesh[144];

static double cross(double x, double z, double u, double v) {
    return x * v - z * u;
}

/* Cast through the submitted vertices in double precision. */
static double visible(double x, double z) {
    double y = -1e8;
    for (int i = 0; i < 144; i += 3) {
        Vtx a = mesh[i], b = mesh[i + 1], c = mesh[i + 2];
        double det = cross(b.x - a.x, b.z - a.z, c.x - a.x, c.z - a.z);
        double u = cross(x - a.x, z - a.z, c.x - a.x, c.z - a.z) / det;
        double v = cross(b.x - a.x, b.z - a.z, x - a.x, z - a.z) / det;
        if (u >= -1e-8 && v >= -1e-8 && u + v <= 1.00000001)
            y = fmax(y, a.y + u * (b.y - a.y) + v * (c.y - a.y));
    }
    return y;
}

/* Intersect a tread or sidewall segment with each submitted triangle in
 * plan view. A line clipped to a plane is highest at one of its ends. */
static double segment(double x, double z, double dx, double dz, double y, double dy, double half) {
    double best = -1e8;
    for (int i = 0; i < 144; i += 3) {
        double lo = -half, hi = half;
        for (int j = 0; j < 3; j++) {
            Vtx a = mesh[i + j], b = mesh[i + (j + 1) % 3];
            double k = cross(b.x - a.x, b.z - a.z, x - a.x, z - a.z);
            double m = cross(b.x - a.x, b.z - a.z, dx, dz);
            if (m > 0)
                lo = fmax(lo, -k / m);
            else if (m < 0)
                hi = fmin(hi, -k / m);
            else if (k < 0)
                hi = -1;
            if (hi < lo) break;
        }
        if (hi < lo) continue;
        for (int side = 0; side < 2; side++) {
            double w = side ? hi : lo;
            double ground = visible(x + w * dx, z + w * dz);
            best = fmax(best, ground + y + w * dy);
        }
    }
    return best;
}

/* Sweep the whole circumference at quarter-degree intervals. Include both
 * end disks because a sharp lip can meet the sidewall on a traverse. */
static double sweep(float x, float z, float fx, float fz, float radius, float roll) {
    double best = -1e8, s = sin(roll), c = cos(roll);
    for (int step = -720; step < 720; step++) {
        double angle = step * (3.141592653589793 / 720);
        double t = radius * sin(angle), d = radius * cos(angle);
        double px = x + fx * t, pz = z + fz * t;
        best = fmax(best, segment(px + fz * s * d, pz - fx * s * d, fz * c, -fx * c, d * c, -s, .165));
        if (d < 0 || !roll) continue;
        for (int face = -1; face <= 1; face += 2) {
            double v = .165 * face;
            best = fmax(best, segment(px + fz * c * v, pz - fx * c * v, fz * s, -fx * s, -s * v, c, d));
        }
    }
    return best;
}

/* Exactly the exposed shell should be closed. Find every unmatched edge
 * in the submitted geometry and verify that it runs below the slope. */
static void buried_foot(void) {
    int rim = 0;
    for (int i = 0; i < 144; i++) {
        Vtx a = mesh[i], b = mesh[i + (i % 3 == 2 ? -2 : 1)];
        int matches = 0;
        for (int j = 0; j < 144; j++) {
            Vtx u = mesh[j], v = mesh[j + (j % 3 == 2 ? -2 : 1)];
            if (u.x == b.x && u.z == b.z && u.y == b.y && v.x == a.x && v.z == a.z && v.y == a.y)
                matches++;
        }
        assert(matches <= 1);
        if (matches) continue;
        rim++;
        for (int j = 0; j <= 16; j++) {
            float t = j * .0625f;
            float x = a.x + t * (b.x - a.x), z = a.z + t * (b.z - a.z);
            assert(a.y + t * (b.y - a.y) < world_height(x, z));
        }
    }
    assert(rim == 8);
}

static void shape(Massif m, Shape *s) {
    massif_form(s, m);
    Vtx buf[150] = {{.x = 1}};
    const int sizes[] = {144, 72, 45};
    for (int lod = 2; lod >= 0; lod--) {
        int n = sizes[lod];
        assert(massif_mesh(s, buf, 3, 2 + n, lod) == 3);
        assert(massif_mesh(s, buf, 3, 3 + n, lod) == 3 + n);
        assert(buf[0].x == 1 && buf[147].a == 0);
        float dark = 1, sun = 0;
        for (int i = 3; i < 3 + n; i++) {
            Vtx a = buf[i];
            assert(fabsf(a.x - m.x) <= m.rx && fabsf(a.z - m.z) <= m.rz && isfinite(a.y));
            assert(a.a == 1 && a.r > 0 && a.r <= 1 && a.g > 0 && a.g <= 1 && a.b > 0 && a.b <= 1);
            dark = fminf(dark, a.g);
            sun = fmaxf(sun, a.g);
            if (i % 3 == 0) {
                Vtx b = buf[i + 1], c = buf[i + 2];
                assert(cross(b.x - a.x, b.z - a.z, c.x - a.x, c.z - a.z) > 0);
            }
        }
        assert(sun > dark * 2);
    }
    memcpy(mesh, buf + 3, sizeof mesh);
    buried_foot();
    Shape repeat;
    massif_form(&repeat, m);
    assert(massif_mesh(&repeat, buf, 0, 144, 0) == 144);
    assert(memcmp(mesh, buf, sizeof mesh) == 0);
    assert(fabsf(massif_top(s, m.x, m.z) - m.base - m.h) < .0001f);
    assert(massif_top(s, m.x + m.rx + 1, m.z) == -1e8f);
    assert(massif_tyre(s, m.x, m.z - m.rz - 1, 1, 0, .47f) == -1e8f);
}

/* Tip a real slab to a 45 degree ramp. The uphill bumper has room
 * when pitched, but a two metre step still stops the same truck. */
static void bumper_clearance(Shape s) {
    float x = s.m.x, z = s.m.z, y = s.m.base;
    for (int i = 0; i < 29; ++i) s.p[i].y = y + s.p[i].z - z;
    Bumper flat = {0, 1, 0, 0}, pitched = {0, 1, 1.72f * .7071f, 0};
    assert(massif_blocks(&s, x, z, y, flat));
    assert(!massif_blocks(&s, x, z, y, pitched));
    assert(massif_blocks(&s, x, z, y - 2, pitched));
    assert(!massif_blocks(&s, x, z, y, (Bumper){0, -1, -pitched.nose_rise, 0}));
}

int main(void) {
    Shape s;
    Massif sample = {-15, 30, 53, 6, 6, 8, 19, 1};
    shape(sample, &s);
    bumper_clearance(s);
    Vtx corner = mesh[0];
    sample.key++;
    shape(sample, &s);
    assert(corner.x != mesh[0].x && corner.z != mesh[0].z);
    float worst = 0;
    for (int i = 0; i < 120; i++) {
        Massif m = {-15,
                    30,
                    world_height(-15, 30),
                    3 + i % 10,
                    2.8f + i % 8,
                    i % 2 ? .82f : 3 + i % 14,
                    i * 2654435761u,
                    i % 3};
        shape(m, &s);
        for (int j = 0; j < 144; j += 3) {
            float x = .5f * mesh[j].x + .25f * (mesh[j + 1].x + mesh[j + 2].x);
            float z = .5f * mesh[j].z + .25f * (mesh[j + 1].z + mesh[j + 2].z);
            float top = massif_top(&s, x, z);
            float error = fabs(top - visible(x, z));
            worst = fmaxf(worst, error);
            assert(error < .001f);
            float stock = massif_tyre(&s, x, z, .6f, .8f, .42f);
            float large = massif_tyre(&s, x, z, .6f, .8f, .47f);
            float reverse = massif_tyre(&s, x, z, -.6f, -.8f, .47f);
            assert(stock >= top - .001f && large >= stock - .001f && fabsf(large - reverse) < .001f);
        }
        /* Cross the tile border at x = -15. */
        float a = massif_tyre(&s, -15.001f, 30, 1, 0, .42f);
        float b = massif_tyre(&s, -14.999f, 30, 1, 0, .42f);
        assert(fabsf(a - b) < .02f);
        if (i < 6) {
            for (int j = -2; j <= 2; j++) {
                float x = m.x + .32f * m.rx * j, z = m.z - .11f * m.rz * j;
                float radius = j % 2 ? .42f : .47f;
                float roll = j * .16f;
                TyrePlane plane = {sinf(roll), cosf(roll), radius};
                double hub = massif_hub(&s, x, z, .6f, .8f, radius, &plane);
                double check = sweep(x, z, .6f, .8f, radius, roll);
                assert(hub >= check - .001 && hub < check + .008);
            }
        }
    }
    printf("122 jointed blocks, 5760 face checks, seam and banked wheel sweeps passed, worst height "
           "error %.5f m\n",
           worst);
    return 0;
}
