#include "station.h"
#include "model.h"

// A separate bounded batch keeps each station out of the terrain tile
// budget and allows up to four simultaneous pours.
static int box(Vtx *v, int n, float x, float y, float z, float a, float b, float c, unsigned rgb) {
    return mesh_box(v, n, STATION_CAP, x, y, z, a, b, c, (rgb >> 16) / 255.f, ((rgb >> 8) & 255) / 255.f,
                    (rgb & 255) / 255.f, 1);
}
enum {
    CREAM = 0xffe3ac,
    RED = 0xdf4420,
    GREEN = 0x125659,
    DARK = 0x172b32,
    AMBER = 0xffb532,
    STEEL = 0x9db0ae
};
typedef struct {
    float x, y, z;
} Point;
static int line(Vtx *v, int n, Point a, Point b, float w, unsigned rgb) {
    float r = (rgb >> 16) / 255.f, g = ((rgb >> 8) & 255) / 255.f, blue = (rgb & 255) / 255.f;
    // Three crossed ribbons remain visible around the orbit camera.
    for (int i = 0; i < 3; i++) {
        float x = i == 0 ? w : 0, y = i == 1 ? w : 0, z = i == 2 ? w : 0;
        n = mesh_quad(v, n, STATION_CAP, a.x - x, a.y - y, a.z - z, a.x + x, a.y + y, a.z + z, b.x + x,
                      b.y + y, b.z + z, b.x - x, b.y - y, b.z - z, r, g, blue, 1);
    }
    return n;
}
int station_model(Vtx *v, float cx, float cz) {
    int index = station_index(cz);
    if (fabsf(cz - (24.f + 600.f * index)) > 235) return 0;
    Site s = station_at(index);
    if (hypotf(cx - s.x, cz - s.z) > 235) return 0;
    float x = s.x - world_origin_x(), z = s.z - world_origin_z(), y = world_height(s.x, s.z);
    unsigned trim = biome_world() == BIOME_FROST     ? 0x196590
                    : biome_world() == BIOME_REDROCK ? 0x137574
                                                     : GREEN;
    int n = box(v, 0, x, y - .35f, z, .77f, .48f, 1.94f, STEEL);
    n = box(v, n, x, y + 2, z, .16f, 2, .16f, DARK);
    n = box(v, n, x + .55f, y + 3.36f, z, 2.38f, .13f, 2.75f, CREAM);
    n = box(v, n, x + .55f, y + 3.57f, z, 2.42f, .13f, 2.79f, trim);
    n = box(v, n, x + .55f, y + 3.76f, z, 2.4f, .06f, 2.78f, AMBER);
    // Tall two-sided marker with a fuel drop on the approach from either side.
    n = box(v, n, x, y + 4.5f, z, .18f, .74f, .13f, RED);
    n = box(v, n, x, y + 5.37f, z, .79f, .78f, .13f, CREAM);
    n = box(v, n, x, y + 5.37f, z, .68f, .68f, .15f, trim);
    for (int i = -1; i <= 1; i += 2) {
        float f = z + i * .16f;
        n = mesh_tri(v, n, STATION_CAP, x - .38f, y + 5.22f, f, x, y + 5.92f, f, x + .38f, y + 5.22f, f,
                     1, .72f, .1f, 1);
        n = mesh_quad(v, n, STATION_CAP, x - .38f, y + 5.22f, f, x + .38f, y + 5.22f, f, x + .21f,
                      y + 4.94f, f, x - .21f, y + 4.94f, f, 1, .72f, .1f, 1);
        float h = z + 1.19f * i;
        n = box(v, n, x, y + .99f, h, .36f, .88f, .42f, RED);
        n = box(v, n, x, y + 1.49f, h, .39f, .42f, .45f, CREAM);
        n = box(v, n, x + .397f, y + 1.56f, h, .016f, .198f, .34f, DARK);
        n = box(v, n, x + .42f, y + 1.56f, h, .016f, .045f, .23f, AMBER);
        n = box(v, n, x, y + 1.94f, h, .385f, .06f, .438f, RED);
        float b = h - i * .44f;
        Point port = {x, y + 1.64f, b}, loop = {x + .24f, y + .46f, b - i * .34f},
              nozzle = {x + .38f, y + 1.38f, b};
        n = line(v, n, port, loop, .05f, DARK);
        n = line(v, n, loop, nozzle, .05f, DARK);
    }
    return n;
}

static Point mix(Point a, Point b, float u) {
    return (Point){a.x + u * (b.x - a.x), a.y + u * (b.y - a.y), a.z + u * (b.z - a.z)};
}
static float ease(float v) {
    v = fmaxf(0, fminf(1, v));
    return v * v * (3 - 2 * v);
}

int pouring(Vtx *v, int n, const Truck *t, const Truck *donor, float p, bool pump, unsigned cans) {
    if (p <= 0 || p >= 1) return n;
    float ox = world_origin_x(), oz = world_origin_z(), c = cosf(t->yaw), s = sinf(t->yaw);
    // Use the same centre of rotation and pitch/roll order as the truck mesh.
    float side = cans ? can_cap_x(cans - 1, cans) : .85f, back = cans ? CAN_RAIL_Z : -1.21f;
    float dy = (cans ? CAN_CAP_Y + .03f : 1.09f) - TRUCK_PIVOT;
    float y = dy * cosf(t->pitch) + back * sinf(t->pitch);
    float z = -dy * sinf(t->pitch) + back * cosf(t->pitch);
    float x = side * cosf(t->roll) - y * sinf(t->roll);
    Point end = {t->x - ox + x * c + z * s,
                 t->y + TRUCK_PIVOT + side * sinf(t->roll) + y * cosf(t->roll),
                 t->z - oz - x * s + z * c};
    Point tip = {end.x + .17f * c, end.y + .68f, end.z - .17f * s};
    float lift = ease(p * 4) * ease((1 - p) * 4);
    if (pump) {
        Site stop = station_at(station_index(t->z));
        Point socket = {stop.x - ox + .46f, world_height(stop.x, stop.z) + 1.55f,
                        stop.z - oz + (t->z < stop.z ? -1 : 1) * 1.19f};
        tip = mix(socket, tip, lift);
        Point a = socket;
        for (int i = 1; i <= 12; i++) {
            float u = i / 12.f;
            Point b = mix(socket, tip, u);
            b.y += 3.6f * u * (1 - u) * lift;
            n = line(v, n, a, b, .061f, DARK);
            if ((i + 12 - (int)(p * 36)) % 4 == 0) n = line(v, n, a, b, .073f, AMBER);
            a = b;
        }
        n = box(v, n, tip.x, tip.y, tip.z, .1f, .095f, .16f, RED);
    } else {
        if (!donor) donor = t;
        Point origin = {donor->x - ox - sinf(donor->yaw) * 2, donor->y + 1.3f,
                        donor->z - oz - cosf(donor->yaw) * 2};
        tip = mix(origin, tip, lift);
        tip.y += 1.85f * 4 * lift * (1 - lift);
        int start = n;
        n = box(v, n, .32f, -.27f, 0, .26f, .32f, .155f, RED);
        n = box(v, n, .32f, -.27f, 0, .20f, .06f, .161f, AMBER);
        n = box(v, n, .37f, .1f, 0, .15f, .044f, .08f, DARK);
        n = box(v, n, .05f, .04f, 0, .075f, .07f, .078f, STEEL);
        float angle = lift * 1.98f, co = cosf(angle), si = sinf(angle);
        for (int i = start; i < n; i++) {
            Vtx *q = &v[i];
            float a = q->x * co - q->y * si, b = q->x * si + q->y * co;
            q->x = tip.x + a * c + q->z * s;
            q->y = tip.y + b;
            q->z = tip.z - a * s + q->z * c;
        }
    }
    if (lift > .99f) {
        n = line(v, n, tip, end, .048f, AMBER);
        for (int i = 0; i < 3; i++) {
            Point drop = mix(tip, end, fmodf(p * 7 + i / 3.f, 1));
            n = box(v, n, drop.x, drop.y, drop.z, .061f, .086f, .061f, CREAM);
        }
        if (!cans) n = box(v, n, end.x, end.y, end.z, .105f, .06f, .108f, DARK);
    }
    return n;
}
