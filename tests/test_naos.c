#include "naos.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

/* Build with source/naos.c and -lm. No map, terrain or SDK required. */
static Vtx mesh[10000], other[10000];
static const int budget[] = {7500, 2400, 798};
static int peak[3];

static float area2(Vtx a, Vtx b, Vtx c) {
    float u = b.x - a.x, v = b.y - a.y, w = b.z - a.z;
    float i = c.x - a.x, j = c.y - a.y, k = c.z - a.z;
    float x = v * k - w * j, y = w * i - u * k, z = u * j - v * i;
    return x * x + y * y + z * z;
}

static int inspect(uint32_t key, int lod) {
    int n = naos_model(mesh, 0, 10000, 0, 0, 0, key, lod);
    assert(n > 300 && n % 3 == 0 && n <= budget[lod]);
    if (n > peak[lod]) peak[lod] = n;
    float height = 0;
    for (int i = 0; i < n; i++) {
        Vtx q = mesh[i];
        assert(fabsf(q.x) <= 18 && fabsf(q.z) <= 23 && q.y >= -.13f && q.y < 14);
        assert(q.r >= 0 && q.r <= 1 && q.g >= 0 && q.g <= 1 && q.b >= 0 && q.b <= 1 && q.a == 1);
        if (i % 3 == 2) assert(area2(mesh[i - 2], mesh[i - 1], q) > 1.e-11f);
        if (q.y > height) height = q.y;
        /* Just the flush pavement and shadows can cross under a truck.
         * Every solid part up to roof height must have a matching blocker. */
        if (q.y > .06f && q.y < 2.65f) {
            assert(fabsf(q.x) > 4);
            assert(naos_blocked(q.x, q.z, key));
        }
    }
    assert(height > 10.5f);
    return n;
}

static void append(uint32_t key, int lod, int n) {
    int m = naos_model(other, 3, 10000, 212.5f, 31, -700, key, lod);
    assert(m == n + 3);
    for (int i = 0; i < n; i++) {
        Vtx q = mesh[i];
        q.x += 212.5f;
        q.y += 31;
        q.z -= 700;
        assert(!memcmp(&other[i + 3], &q, sizeof q));
    }
    /* No partly written last triangle, even with one or two slots left. */
    for (int room = 0; room < n + 4; room += 137) {
        memset(other, 0, sizeof other);
        int end = naos_model(other, 3, 3 + room, 0, 0, 0, key, lod);
        assert(end == 3 + (room < n ? room - room % 3 : n));
        assert(!memcmp(mesh, other + 3, (end - 3) * sizeof(Vtx)));
        assert(!other[2].a && !other[end].a);
    }
}

static void drive(uint32_t key) {
    int hits = 0, crossings = 0;
    for (int j = -46; j <= 46; j++) {
        float z = .5f * j;
        bool free = true;
        for (int i = -36; i <= 36; i++) {
            bool blocked = naos_blocked(.5f * i, z, key);
            if (i >= -6 && i <= 6) assert(!blocked);
            if (blocked) {
                hits++;
                free = false;
            }
        }
        if (free && j >= -20 && j <= 20) crossings++;
    }
    /* Side exits remain available. A permanently empty collision field
     * would also pass all lane checks, hence the occupied area bound. */
    assert(hits > 400 && hits < 1250 && crossings >= 2);
}

int main(void) {
    for (int i = 0; i < 512; i++) {
        uint32_t key = i < 80 ? (uint32_t)i : ((uint32_t)i * 2246822519u);
        int previous = 10000;
        for (int lod = 0; lod < 3; lod++) {
            int n = inspect(key, lod);
            assert(n < previous);
            previous = n;
            if (i >= 71 && i <= 73) append(key, lod, n);
        }
        if (i < 90) drive(key);
    }
    /* Adjacent seeds change the plan, not just the surface colours. */
    assert(naos_blocked(14, -7.5f, 71));
    assert(!naos_blocked(14, -7.5f, 72));
    assert(naos_blocked(6.5f, 0, 73));
    assert(!naos_blocked(6.5f, 0, 71));
    assert(!naos_blocked(6.5f, 0, 72));
    assert(naos_blocked(10.7f, 0, 72));
    assert(!naos_blocked(10.7f, 0, 71));
    printf("Greek ruins: 512 plans, peak %d / %d / %d vertices, centre lanes and side exits clear.\n",
           peak[0], peak[1], peak[2]);
}
