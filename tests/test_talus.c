/* Exercise the actual tile meshes. The sampler has no knowledge of the
 * slab profile or the partition used to look up nearby contacts. */
#include "world.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

typedef struct {
    Vtx a, b, c;
    float det;
} Face;

static Face faces[4096];
static int count;
static float cx, cz;

static void capture(const Vtx *v, int n) {
    assert(n > 0 && n % 3 == 0);
    for (int i = 0; i < n; i += 3) {
        Vtx a = v[i], b = v[i + 1], c = v[i + 2];
        if (fabsf(a.x - cx) > 12 || fabsf(a.z - cz) > 12) continue;
        float det = (b.x - a.x) * (c.z - a.z) - (b.z - a.z) * (c.x - a.x);
        if (fabsf(det) < .04f) continue;
        /* Skip the graded ground and fine decorative grit. */
        if (c.y - world_height(c.x + world_origin_x(), c.z + world_origin_z()) < .11f &&
            b.y - world_height(b.x + world_origin_x(), b.z + world_origin_z()) < .11f &&
            a.y - world_height(a.x + world_origin_x(), a.z + world_origin_z()) < .11f)
            continue;
        assert(count < (int)(sizeof faces / sizeof *faces));
        faces[count++] = (Face){a, b, c, det};
    }
}

/* Intersect the submitted triangles with a vertical ray. Overlapping
 * flakes may have several surfaces. Only the highest one carries load. */
static float visible(float x, float z, float ground) {
    float top = ground;
    for (int i = 0; i < count; ++i) {
        const Face *f = &faces[i];
        const Vtx *a = &f->a, *b = &f->b, *c = &f->c;
        float u = ((x - a->x) * (c->z - a->z) - (z - a->z) * (c->x - a->x)) / f->det;
        if (u < 0 || u > 1) continue;
        float v = ((z - a->z) * (b->x - a->x) - (x - a->x) * (b->z - a->z)) / f->det;
        if (v < 0 || u + v > 1) continue;
        top = fmaxf(top, a->y + (b->y - a->y) * u + (c->y - a->y) * v);
    }
    return top - ground;
}

static void compare(int line, int district, float t) {
    float x, z;
    world_crawl_line(line, district, t, &x, &z);
    world_warm(x, z);
    assert(!world_clipped() && !world_pending());
    assert(world_crawl_clear(x, z) && !world_obstacle(x, z));
    count = 0;
    cx = x - world_origin_x();
    cz = z - world_origin_z();
    world_draw(x, z - 10, 0, 1, 60, 0, capture);
    int on = 0, flank = 0;
    float peak = 0, worst = 0;
    for (int j = -25; j <= 25; ++j)
        for (int i = -25; i <= 25; ++i) {
            float px = x + i * .21f, pz = z + j * .21f;
            float ground = world_height(px, pz);
            float y = visible(px - world_origin_x(), pz - world_origin_z(), ground);
            float point = world_rock_lift(px, pz);
            float tyre = world_tyre_lift(px, pz, ground, .6f, .8f);
            float large = world_tyre_lift_sized(px, pz, ground, .6f, .8f, .47f);
            float rev = world_tyre_lift_sized(px, pz, ground, -.6f, -.8f, .47f);
            assert(isfinite(y + point + tyre + large + rev));
            assert(tyre >= point - .001f && large >= tyre - .001f && fabsf(rev - large) < .001f);
            flank += tyre > point + .1f;
            if (fmaxf(y, point) <= .17f) continue;
            ++on;
            if (fabsf(y - point) > worst) {
                worst = fabsf(y - point);
                if (worst > .01f)
                    fprintf(stderr, "%s %d x%f z%f ground%f visible%f point%f tyre%f\n",
                            world_crawl_name(line), district, px, pz, ground, y, point, tyre);
            }
            peak = fmaxf(peak, point);
        }
    printf("%s %d, %d loaded samples, %d on tread shoulders, peak %.2f m, mesh error %.4f m\n",
           world_crawl_name(line), district, on, flank, peak, worst);
    assert(on > 160 && flank > 70 && worst < .01f && peak > .5f);
}

static void seams(void) {
    float x, z;
    world_crawl_line(CRAWL_GRANITE, 0, .33f, &x, &z);
    world_warm(x, z);
    float edge = CHUNK_WORLD * roundf(x / CHUNK_WORLD);
    float peak = 0, row = 0;
    int across = 0;
    for (int j = -120; j <= 120; ++j) {
        float v = z + j * .1f;
        float a = world_rock_lift(edge - .001f, v);
        float b = world_rock_lift(edge + .001f, v);
        assert(fabsf(a - b) < .025f);
        across += a > .3f;
        float tyre = world_tyre_lift(edge, v, world_height(edge, v), 1, 0);
        if (tyre > peak) {
            peak = tyre;
            row = v;
        }
    }
    assert(across > 20 && peak > .5f);
    float h = world_height(edge, row);
    world_warm(x + 1200, z - 2400);
    assert(world_rock_lift(edge, row) == 0 && world_tyre_lift(edge, row, h, 1, 0) == 0);
    world_warm(x, z);
    assert(world_tyre_lift(edge, row, h, 1, 0) == peak && !world_clipped());
}

int main(void) {
    for (int profile = 0; profile < 2; ++profile) {
        world_init(71, profile);
        compare(CRAWL_PRIMER, 0, .34f);
        compare(CRAWL_GRANITE, 0, .32f);
        compare(CRAWL_GRANITE, -1, .45f);
        compare(CRAWL_MESA, 0, .65f);
        seams();
        world_free();
    }
}
