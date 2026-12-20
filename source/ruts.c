#include "ruts.h"
#include "rig.h"
#include "world.h"
#include <math.h>
#include <string.h>

/* Only the four open ends change as the truck moves. Store finished
 * triangles in world space so revisiting them costs no terrain samples. */
enum { CUTS = 64, CLODS = 20 };
_Static_assert((CUTS + 4) * 12 + CLODS * 9 <= RUTS_CAP, "rut buffer");
typedef struct {
    float x, z, dx, dz, left, right, depth, grain;
} Print;
typedef struct {
    Vtx p[12];
} Cut;
typedef struct {
    float x, y, z, vx, vy, vz, size;
} Clod;
static Cut cuts[CUTS + 4];
static Print start[4];
static Clod spray[CLODS];
static float burst[4], px, pz, motion;
static unsigned tail, next, seed;

void ruts_clear(void) {
    memset(cuts, 0, sizeof cuts);
    memset(start, 0, sizeof start);
    memset(spray, 0, sizeof spray);
    tail = next = seed = 0;
    motion = 0;
    for (int i = 0; i < 4; i++)
        burst[i] = i * .25f;
}

static float scatter(void) {
    seed = 1664525u * seed + 1013904223u;
    return (seed >> 16) / 65536.f;
}

/* Split each near cell on its low-to-high XZ diagonal, as in world.c. The smooth
 * collision height can lie below a bank's actual rendered surface. */
static float floor_y(float x, float z) {
    const float step = CHUNK_WORLD / CHUNK_N;
    int i = (int)floorf(x / step), j = (int)floorf(z / step);
    float u = (x - i * step) / step, v = (z - j * step) / step;
    float a = world_grid_height(i, j), c = world_grid_height(i + 1, j + 1);
    if (u > v) return a * (1 - u) + c * v + world_grid_height(i + 1, j) * (u - v);
    return a * (1 - v) + c * u + world_grid_height(i, j + 1) * (v - u);
}

/* Dark, wet tread bounded by broken heaps of displaced soil. Keep each
 * heap's shape fixed as the open end grows. */
static void cut(Vtx *v, Print a, Print b) {
    float r = .225f - .095f * b.depth + .045f * a.grain;
    mesh_quad(v, 0, 12, a.x + a.dx, a.left, a.z + a.dz, a.x - a.dx, a.right, a.z - a.dz,
              b.x - b.dx, b.right, b.z - b.dz, b.x + b.dx, b.left, b.z + b.dz,
              r, .56f * r, .32f * r, 1);
    /* The tread leaves a slanted ridge across the dark floor. */
    v[1].r += .09f;
    v[1].g += .061f;
    v[1].b += .036f;
    for (int k = 0; k < 2; k++) {
        float g = k ? 1 - a.grain : a.grain;
        Vtx p = v[k], q = v[k ? 2 : 5];
        float w = (k ? -1 : 1) * (.35f + .56f * g);
        float x = p.x + (.25f + .5f * g) * (q.x - p.x) + w * b.dx;
        float z = p.z + (.25f + .5f * g) * (q.z - p.z) + w * b.dz;
        float y = floor_y(x, z) + .045f + b.depth * (.04f + .09f * g);
        r = .245f + .085f * g;
        mesh_tri(v, 6 + k * 3, 12, p.x, p.y, p.z, q.x, q.y, q.z, x, y, z, r, .61f * r, .35f * r, 1);
        Vtx *lip = &v[8 + k * 3];
        lip->r += .21f;
        lip->g += .155f;
        lip->b += .115f;
    }
}

static void finish(int i) {
    Cut *end = &cuts[CUTS + i];
    if (end->p[0].a) {
        /* A second pass pushes down earlier ridges in the tread's path.
         * Keep the floor of the first rut where the two diverge. */
        float x = .5f * (end->p[0].x + end->p[2].x), z = .5f * (end->p[0].z + end->p[2].z);
        for (int j = 0; j < CUTS; j++) {
            Vtx *p = cuts[j].p;
            if (!p[6].a) continue;
            float dx = .5f * (p[0].x + p[2].x) - x, dz = .5f * (p[0].z + p[2].z) - z;
            if (dx * dx + dz * dz < .14f) p[6].a = 0;
        }
        cuts[tail] = *end;
        tail = (tail + 1) % CUTS;
        end->p[0].a = 0;
    }
    start[i].depth = 0;
}

void ruts_step(const Truck *t, float dt) {
    if (!(dt > 0) || !isfinite(dt)) return;
    dt = fminf(dt, .1f);
    px = t->x;
    pz = t->z;
    for (int i = 0; i < CLODS; i++) {
        Clod *p = spray + i;
        if (!p->size) continue;
        p->x += dt * p->vx;
        p->z += dt * p->vz;
        p->y += dt * (p->vy - 4.905f * dt);
        p->vy -= 9.81f * dt;
        if (p->vy < -6 || fabsf(p->x - px) > 26 || fabsf(p->z - pz) > 26 ||
            p->y <= floor_y(p->x, p->z))
            p->size = 0;
    }
    if (t->airborne || t->floating || t->tipped || !(t->mud[0] + t->mud[1] + t->mud[2] + t->mud[3])) {
        for (int i = 0; i < 4; i++)
            finish(i);
        return;
    }
    /* Save even an unfinished impression when rocking out of a hole. */
    if (t->speed * motion < 0)
        for (int i = 0; i < 4; i++)
            finish(i);
    if (t->speed) motion = t->speed;
    float fx = sinf(t->yaw), fz = cosf(t->yaw), cp = cosf(t->pitch), sp = sinf(t->pitch);
    float cr = cosf(t->roll), sr = sinf(t->roll);
    for (int i = 0; i < 4; i++) {
        if (t->mud[i] <= .025f || t->load[i] < .04f || t->tyre_lift[i] > .02f) {
            finish(i);
            continue;
        }
        /* Same pitch, roll, hub drop and steering as the visible tyre. */
        float side = i & 1 ? -1 : 1, nose = i < 2 ? 1.06f : -1.06f;
        float dy = .4f - lift_height(t->kit) - tyre_radius(t->kit) - TRUCK_PIVOT - t->spring[i];
        float along = nose * cp - dy * sp, across = .84f * side * cr - (dy * cp + nose * sp) * sr;
        float x = px + along * fx + across * fz, z = pz + along * fz - across * fx;
        float angle = t->yaw - (i < 2 ? .46f * t->steer : 0);
        float sx = sinf(angle), sz = cosf(angle);
        float d = fminf(1, .45f * t->mud[i] + 4 * t->sink[i]);
        float w = .145f + .055f * d, bias = i < 2 ? .026f : .039f;
        Print b = {x, z, sz * w, -sx * w, floor_y(x + sz * w, z - sx * w) + bias,
                   floor_y(x - sz * w, z + sx * w) + bias, d, 0};
        Print a = start[i];
        float dx = x - a.x, dz = z - a.z, dist = dx * dx + dz * dz;
        if (a.depth && dist > .001f && dist < 1.44f)
            cut(cuts[CUTS + i].p, a, b);
        if (!a.depth || dist >= .20f) {
            finish(i);
            b.grain = scatter();
            start[i] = b;
        }
        /* Rolling squeezes mud sideways. A spinning tread throws it
         * opposite the driven direction even when the truck is stuck. */
        float slip = t->slip[i];
        float roll = t->speed + copysignf(slip * (t->low ? 6 : 12), t->torque[i]);
        float kick = fminf(1, fabsf(t->speed) * .11f + slip + fabsf(t->slide) * .08f);
        burst[i] += dt * (18 - 8 * kick) * kick * (.3f + .7f * d) * fminf(1, 2 * t->load[i]);
        while (burst[i] >= 1) {
            burst[i]--;
            float sign = copysignf(1, roll), u = scatter(), h = scatter();
            float back = sign * (.3f + (1 + 4 * slip) * u);
            float out = side * (.6f + kick * (1 + 2 * h));
            float cx = x - .19f * sign * sx + side * .15f * sz;
            float cz = z - .19f * sign * sz - side * .15f * sx;
            spray[next] = (Clod){cx, floor_y(cx, cz) + .1f, cz, out * sz - back * sx,
                                 .95f + (1.2f + 2 * u) * kick, -out * sx - back * sz,
                                 .044f + .074f * h};
            next = (next + 1) % CLODS;
        }
    }
}

int ruts_draw(Vtx *v, float ox, float oz) {
    int n = 0;
    for (int i = 0; i < CUTS + 4; i++) {
        const Vtx *p = cuts[i].p;
        if (!p->a || fabsf(p->x - px) > 26 || fabsf(p->z - pz) > 26) continue;
        int count = p[6].a ? 12 : 6;
        for (int j = 0; j < count; j++) {
            v[n] = p[j];
            v[n].x -= ox;
            v[n++].z -= oz;
        }
    }
    for (int i = 0; i < CLODS; i++) {
        Clod p = spray[i];
        if (!p.size) continue;
        float x = p.x - ox, y = p.y, z = p.z - oz, r = p.size;
        float j = .23f * p.vy * r, w = copysignf(r, p.vx);
        n = mesh_tri(v, n, RUTS_CAP, x - w, y - j, z, x + j, y - r, z + r, x + w, y + j, z - r,
                     .18f, .10f, .045f, 1);
        n = mesh_tri(v, n, RUTS_CAP, x - w, y - j, z, x + w, y + j, z - r, x - j, y + r, z,
                     .46f, .29f, .17f, 1);
        n = mesh_tri(v, n, RUTS_CAP, x + j, y - r, z + r, x + w, y + j, z - r, x - j, y + r, z,
                     .33f, .20f, .10f, 1);
    }
    return n;
}
