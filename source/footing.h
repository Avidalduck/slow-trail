/* Included by world.c. Near rock faces from the submitted batches, sorted
 * into 1 m bins. Reuse the inverse projection across tyres, body and steps.
 * The cache owns its numbers, never pointers into recycled linear memory. */
enum { PATCH = 10, FACE_WORDS = 16 };
typedef struct {
    float x, z, y, ux, uz, uy, vx, vz, vy;
} SupportFace;
static struct {
    float x, z;
    unsigned count;
    bool valid;
    uint32_t bins[PATCH][PATCH][FACE_WORDS];
    SupportFace faces[32 * FACE_WORDS];
} footing;

static void index_faces(const Vtx *p, int n) {
    float ox = footing.x - origin_x, oz = footing.z - origin_z;
    for (; n >= 3; n -= 3, p += 3) {
        float x = p[0].x - ox, z = p[0].z - oz;
        float a = p[1].x - ox, b = p[2].x - ox;
        if ((x < 0 && a < 0 && b < 0) || (x >= PATCH && a >= PATCH && b >= PATCH)) continue;
        float c = p[1].z - oz, d = p[2].z - oz;
        if ((z < 0 && c < 0 && d < 0) || (z >= PATCH && c >= PATCH && d >= PATCH)) continue;
        float dx = a - x, dz = c - z, sx = b - x, sz = d - z;
        float det = dx * sz - dz * sx;
        if (fabsf(det) < 1e-6f) continue;
        unsigned i = footing.count;
        if (i == 32 * FACE_WORDS) return;
        float inv = 1 / det;
        footing.faces[i] = (SupportFace){x, z, p[0].y, sz * inv, -sx * inv, p[1].y - p[0].y,
                                         -dz * inv, dx * inv, p[2].y - p[0].y};
        int l = fmaxf(0, fminf(x, fminf(a, b))), r = fminf(PATCH - 1, fmaxf(x, fmaxf(a, b)));
        int t = fmaxf(0, fminf(z, fminf(c, d))), e = fminf(PATCH - 1, fmaxf(z, fmaxf(c, d)));
        for (int j = t; j <= e; j++)
            for (int k = l; k <= r; k++) footing.bins[j][k][i >> 5] |= 1u << (i & 31);
        footing.count++;
    }
}

static void gather_footing(float x, float z) {
    footing.x = x - PATCH / 2;
    footing.z = z - PATCH / 2;
    footing.count = 0;
    footing.valid = true;
    memset(footing.bins, 0, sizeof footing.bins);
    /* Each adjacent ring of 15 m tiles covers this 10 m patch plus the solid blocks' reach. */
    int cx = (int)floorf(x / CHUNK_WORLD), cz = (int)floorf(z / CHUNK_WORLD);
    for (int i = cx - 1; i <= cx + 1; i++)
        for (int j = cz - 1; j <= cz + 1; j++) {
            if (!ready(0, i, j)) continue;
            const Chunk *s = slot(0, i, j);
            const Vtx *v = s->vbo + s->begin;
            index_faces(v + s->slabs, s->slab_end - s->slabs);
            index_faces(v + s->stones, s->stone_end - s->stones);
            for (int k = 0; k < s->rock_count; k++) {
                const Rock *r = s->rocks + k;
                if (r->end) index_faces(v + r->start, r->end - r->start);
            }
        }
    const Vtx *v;
    int n = formation_faces(&v);
    index_faces(v, n);
}

float world_contact_height(float x, float z) {
    float y = world_mesh_height(x, z);
    float u = x - footing.x, v = z - footing.z;
    if (!footing.valid || u < 0 || u >= PATCH || v < 0 || v >= PATCH) {
        gather_footing(x, z);
        u = x - footing.x;
        v = z - footing.z;
    }
    const uint32_t *bin = footing.bins[(int)v][(int)u];
    for (unsigned i = 0; i * 32 < footing.count; i++)
        for (uint32_t mask = bin[i]; mask; mask &= mask - 1) {
            const SupportFace *p = &footing.faces[i * 32 + __builtin_ctz(mask)];
            float dx = u - p->x, dz = v - p->z;
            float a = dx * p->ux + dz * p->uz, b = dx * p->vx + dz * p->vz;
            if (a >= -1e-5f && b >= -1e-5f && a + b <= 1.00001f)
                y = fmaxf(y, p->y + a * p->uy + b * p->vy);
        }
    return y;
}
