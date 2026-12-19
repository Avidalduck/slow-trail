#pragma once

typedef struct {
    float x, y, z;
    float r, g, b, a;
} Vtx;

static inline int mesh_vert(Vtx *v, int n, int max, float x, float y, float z, float r, float g, float b,
                            float a) {
    if (n >= max) return n;
    v[n].x = x;
    v[n].y = y;
    v[n].z = z;
    v[n].r = r;
    v[n].g = g;
    v[n].b = b;
    v[n].a = a;
    return n + 1;
}

static inline int mesh_tri(Vtx *v, int n, int max, float x0, float y0, float z0, float x1, float y1,
                           float z1, float x2, float y2, float z2, float r, float g, float b, float a) {
    n = mesh_vert(v, n, max, x0, y0, z0, r, g, b, a);
    n = mesh_vert(v, n, max, x1, y1, z1, r, g, b, a);
    n = mesh_vert(v, n, max, x2, y2, z2, r, g, b, a);
    return n;
}

static inline int mesh_quad(Vtx *v, int n, int max, float x0, float y0, float z0, float x1, float y1,
                            float z1, float x2, float y2, float z2, float x3, float y3, float z3,
                            float r, float g, float b, float a) {
    n = mesh_tri(v, n, max, x0, y0, z0, x1, y1, z1, x2, y2, z2, r, g, b, a);
    n = mesh_tri(v, n, max, x0, y0, z0, x2, y2, z2, x3, y3, z3, r, g, b, a);
    return n;
}

static inline int mesh_box(Vtx *v, int n, int max, float cx, float cy, float cz, float hx, float hy,
                           float hz, float r, float g, float b, float a) {
    int start = n;
    float x0 = cx - hx, x1 = cx + hx;
    float y0 = cy - hy, y1 = cy + hy;
    float z0 = cz - hz, z1 = cz + hz;
    n = mesh_quad(v, n, max, x0, y0, z1, x1, y0, z1, x1, y1, z1, x0, y1, z1, r, g, b, a);
    n = mesh_quad(v, n, max, x1, y0, z0, x0, y0, z0, x0, y1, z0, x1, y1, z0, r, g, b, a);
    n = mesh_quad(v, n, max, x1, y0, z1, x1, y0, z0, x1, y1, z0, x1, y1, z1, r, g, b, a);
    n = mesh_quad(v, n, max, x0, y0, z0, x0, y0, z1, x0, y1, z1, x0, y1, z0, r, g, b, a);
    n = mesh_quad(v, n, max, x0, y1, z1, x1, y1, z1, x1, y1, z0, x0, y1, z0, r, g, b, a);
    n = mesh_quad(v, n, max, x0, y0, z0, x1, y0, z0, x1, y0, z1, x0, y0, z1, r, g, b, a);
    const float factor[] = {.92f, .82f, 1.f, .72f, 1.10f, .54f};
    for (int i = start; i < n; i++) {
        float f = factor[(i - start) / 6];
        v[i].r *= f;
        v[i].g *= f;
        v[i].b *= f;
    }
    return n;
}
