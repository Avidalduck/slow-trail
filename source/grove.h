#pragma once

/* World-space directions shared by overlapping boughs, fan palms and broadleaf
 * crowns. Rotate successive tiers to break up the outline from every angle. */
static const float leaf_x[12] = {1, .866f, .5f, 0, -.5f, -.866f, -1, -.866f, -.5f, 0, .5f, .866f};
static const float leaf_z[12] = {0, .5f, .866f, 1, .866f, .5f, 0, -.5f, -.866f, -1, -.866f, -.5f};

static int leaf(int n, Corner a, Corner b, Corner c, Color base, Color tip) {
    n = mesh_vert(scratch, n, SCRATCH_MAX, a.x, a.y, a.z, base.r, base.g, base.b, 1);
    n = mesh_vert(scratch, n, SCRATCH_MAX, b.x, b.y, b.z, base.r, base.g, base.b, 1);
    return mesh_vert(scratch, n, SCRATCH_MAX, c.x, c.y, c.z, tip.r, tip.g, tip.b, 1);
}

static int stem(int n, Corner a, Corner b, float w, Color bark) {
    for (int i = 0; i < 2; i++) {
        float dx = i ? w : 0, dz = i ? 0 : w;
        Color c = i ? shade(bark, .74f) : bark;
        n = mesh_quad(scratch, n, SCRATCH_MAX, a.x - dx, a.y, a.z - dz, a.x + dx, a.y, a.z + dz,
                      b.x + dx * .68f, b.y, b.z + dz * .68f, b.x - dx * .68f, b.y, b.z - dz * .68f,
                      c.r, c.g, c.b, 1);
    }
    return n;
}

/* A bent stem carries two ranks of fronds. The narrower inner shoots
 * catch the light, the older leaves fold down toward the water. */
static int add_palm(int n, float x, float y, float z, float h, uint32_t key, int level) {
    int heading = (key >> 7) % 12;
    float dx = leaf_x[heading] * h * .14f, dz = leaf_z[heading] * h * .14f;
    Corner root = {x, y - .52f, z}, bend = {x + .75f * dx, y + h * .48f, z + .75f * dz};
    Corner top = {x + dx, y + h, z + dz};
    if (!level) {
        n = stem(n, root, bend, .19f, (Color){.54f, .30f, .16f});
        root = bend;
    }
    n = stem(n, root, top, .15f, (Color){.69f, .45f, .24f});
    for (int i = 0; i < (level ? 6 : 12); ++i) {
        int j = (heading + i * 2 + i / 6) % 12;
        float u = leaf_x[j], v = leaf_z[j], w = h * (i < 6 ? .41f : .29f);
        float arch = h * (i < 6 ? .075f : .145f);
        Corner a = {top.x + (.44f * u - .19f * v) * w, top.y + arch, top.z + (.44f * v + .19f * u) * w};
        Corner b = {top.x + (.56f * u + .19f * v) * w, top.y + arch, top.z + (.56f * v - .19f * u) * w};
        Corner tip = {top.x + w * u, top.y + arch - w * (.54f + .11f * (i % 3)), top.z + w * v};
        Color c = mix((Color){.16f, .39f, .17f}, (Color){.72f, .83f, .24f},
                      (i < 6 ? .24f : .64f) + .21f * u - .13f * v);
        n = leaf(n, a, b, top, c, (Color){.11f, .25f, .12f});
        n = leaf(n, a, b, tip, c, shade(c, .56f));
    }
    return n;
}

/* The central stalk doubles as the winch anchor. Roots and fork positions
 * persist across the first two grids, even viewed along the line of the arms. */
static int cactus(int n, float x, float y, float z, float h, uint32_t key, int level) {
    float w = .057f * h;
    Color skin = mix((Color){.14f, .35f, .29f}, (Color){.39f, .58f, .28f}, (key & 15) / 15.f);
    n = stem(n, (Corner){x, y - .37f, z}, (Corner){x, y + h, z}, w, skin);
    if (level > 1) return n;
    for (int i = -1; i <= 1; i += 2) {
        float dx = i * .20f * h, dz = dx * (key & 8 ? .65f : -.65f);
        float b = y + h * (.41f + i * .09f);
        Corner arm = {x + dx, b + w, z + dz}, tip = {arm.x, b + .34f * h, arm.z};
        n = mesh_quad(scratch, n, SCRATCH_MAX, x, b, z, arm.x, b + .41f * w, arm.z, arm.x, b + 2 * w,
                      arm.z, x, b + 1.32f * w, z, skin.r, skin.g, skin.b, 1);
        n = stem(n, arm, tip, w * .76f, shade(skin, 1.14f));
    }
    if (!level && (key & 16)) n = pyramid(scratch, n, x, y + h, z, w, w, (Color){1, .29f, .13f});
    return n;
}

/* A sunlit shoulder and a short shaded underside give each lobe volume.
 * Use the same form at knee height for the scrub beneath the trees. */
static int crown(int n, float x, float y, float z, float w, float h, Color c, int sides, int turn) {
    Corner a = {0};
    Corner cap = {x + .16f * w, y + h, z - .08f * w}, base = {x, y - .74f * h, z};
    for (int i = 0; i <= sides; ++i) {
        int k = (turn + i * 12 / sides) % 12;
        float u = leaf_x[k], v = leaf_z[k];
        float reach = w * (.96f + .075f * (k % 3));
        Corner b = {x + u * reach, y + h * (.25f - .19f * u + .18f * v), z + v * reach};
        if (i) {
            Color edge = shade(c, .82f + .14f * u - .085f * v);
            n = leaf(n, a, b, cap, edge, mix(c, (Color){1, .91f, .49f}, .32f));
            n = leaf(n, a, b, base, edge, shade(c, .32f));
        }
        a = b;
    }
    return n;
}

/* Ribbons of turning aspen follow the same moisture contours as the
 * pasture. Leave green stands between them and scatter a few evergreens. */
static bool aspen_stand(float wet, uint32_t key) {
    return (wet >= .74f && (key & 3)) ||
           (((wet > .45f && wet < .514f) || (wet > .63f && wet < .664f)) && (key & 4));
}

static Color aspen_color(float wet, uint32_t key) {
    float t = (key >> 9 & 31) / 31.f;
    if (wet < .52f || wet > .83f)
        return mix((Color){.64f, .061f, .07f}, (Color){1, .40f, .09f}, t);
    return mix((Color){.98f, .43f, .048f}, (Color){1, .88f, .20f}, t);
}

static int aspen(int n, float x, float y, float z, float h, Color c, uint32_t key, int level) {
    int k = key % 12;
    float u = leaf_x[k] * h, v = leaf_z[k] * h;
    n = stem(n, (Corner){x, y - .55f, z}, (Corner){x, y + .69f * h, z}, .021f * h,
             (Color){.94f, .83f, .65f});
    if (!level) {
        for (int mark = 1; mark < 4; ++mark) {
            float w = .018f * h, b = y + mark * .092f * h;
            n = mesh_tri(scratch, n, SCRATCH_MAX, x - w, b, z - .01f, x + w, b + .10f, z - .01f,
                         x - w, b + .14f, z - .01f, .21f, .14f, .10f, 1);
        }
        n = crown(n, x - u * .181f, y + .57f * h, z - v * .181f, .204f * h, .177f * h,
                  shade(c, .81f), 5, k + 2);
        n = crown(n, x + u * .163f, y + .69f * h, z + v * .163f, .187f * h, .17f * h,
                  shade(c, 1.08f), 5, k);
    }
    if (level) return crown(n, x, y + .70f * h, z, .28f * h, .34f * h, c, 6, k);
    /* Offset the upper ring from the skirt. A broad band between the two
     * catches warm light across the face of the canopy. */
    Corner prev = {0}, upper = {0};
    Corner top = {x - u * .05f, y + h, z - v * .05f}, base = {x, y + .44f * h, z};
    Color light = mix(c, (Color){1, .89f, .32f}, .35f);
    for (int i = 0; i <= 5; ++i) {
        int j = (k + i * 12 / 5) % 12, m = (j + 1) % 12;
        float r = h * (.218f + .018f * (j % 3));
        Corner a = {x + leaf_x[j] * r, y + h * .673f, z + leaf_z[j] * r};
        Corner b = {x + .69f * leaf_x[m] * r, y + h * (.87f - .04f * leaf_x[m]),
                    z + .69f * leaf_z[m] * r};
        if (i) {
            Color mid = shade(c, .87f + .17f * leaf_x[j] - .11f * leaf_z[j]);
            n = leaf(n, prev, a, base, mid, shade(c, .37f));
            n = leaf(n, prev, a, b, mid, light);
            n = leaf(n, upper, b, prev, light, mid);
            n = leaf(n, upper, b, top, light, shade(light, 1.21f));
        }
        prev = a;
        upper = b;
    }
    return n;
}

static Color needles(bool frost, uint32_t key) {
    float t = (key & 255) / 255.f;
    if (frost) return mix((Color){.055f, .18f, .22f}, (Color){.17f, .36f, .39f}, t);
    return mix((Color){.026f, .21f, .185f}, (Color){.29f, .48f, .18f}, t);
}

/* Staggered skirts: alternate long, low branches with short raised ones.
 * The undersides of the next skirt interrupt the gradient up each bough.
 * Snow accumulates on the exposed tips, leaving the core in blue shade. */
static int fir(int n, float x, float y, float z, float h, float w, uint32_t key, int level, bool frost) {
    Color c = needles(frost, key);
    n = stem(n, (Corner){x, y - .61f, z}, (Corner){x, y + .44f * h, z}, .018f * h,
             (Color){.37f, .23f, .155f});
    for (int tier = 0; tier < 4; ++tier) {
        if (level && tier == 1) continue;
        int sides = level ? 4 : 6;
        float r = w * (1 - .18f * tier);
        float b = y + (.135f + .153f * tier) * h;
        Corner top = {x, b + .41f * h, z}, a = {0};
        Color sun = mix(c, frost ? (Color){.88f, .96f, 1} : (Color){.77f, .84f, .25f},
                        (frost ? .51f : .034f) * (1 + .31f * tier));
        for (int i = 0; i <= sides; i++) {
            int k = (key % 12 + tier * 5 + i * 12 / sides) % 12;
            float u = leaf_x[k], v = leaf_z[k];
            float low = !(i & 1) || level;
            float reach = r * (.74f + low * .07f + .044f * (k % 3));
            Corner p = {x + u * reach, b + r * ((1 - low) * .24f + .10f * v), z + v * reach};
            if (i) {
                float lit = .87f + .21f * u - .13f * v;
                Color edge = shade(sun, (.74f + tier * .094f + .17f * low) * lit);
                Color core = tier < 3 ? shade(c, .30f) : shade(sun, 1.18f);
                n = leaf(n, a, p, top, edge, core);
                if (!level) {
                    float depth = .41f + .12f * (k % 3);
                    Corner tip = {x + 1.31f * (p.x - x), p.y - .14f * r, z + 1.31f * (p.z - z)};
                    Corner l = {x + r * (.49f * u - .31f * v), b + depth * r,
                                z + r * (.49f * v + .31f * u)};
                    Corner q = {x + r * (.49f * u + .31f * v), b + .51f * r,
                                z + r * (.49f * v - .31f * u)};
                    n = leaf(n, l, q, tip, shade(c, .61f + tier * .09f), shade(sun, lit * 1.33f));
                }
            }
            a = p;
        }
    }
    return n;
}

/* A pair of interlocking silhouettes, also used for the coarse hillside
 * clumps. The larger, distant roots extend into the sloping triangle. */
static int treetop(int n, float x, float y, float z, float h, float w, Color c) {
    Corner top = {x, y + h, z};
    n = leaf(n, (Corner){x - w, y - 1, z}, (Corner){x + w, y - 1, z}, top, shade(c, .52f), c);
    return leaf(n, (Corner){x, y - 1, z - w}, (Corner){x, y - 1, z + w}, top, shade(c, .64f),
                shade(c, 1.21f));
}

static int add_tree(int n, float x, WorldSample a, float z, float h, uint32_t key, int level,
                    bool palm) {
    int climate = biome_world();
    float y = a.height;
    if (y < 0) return n;
    if (palm || (climate < 0 && world_redrock(x, z) > .45f))
        return add_palm(n, x, y, z, h + 2.2f, key, level);
    if (climate == BIOME_REDROCK) return cactus(n, x, y, z, .54f * h, key, level);
    bool frost = climate == BIOME_FROST;
    bool broad = climate == BIOME_PINE
                     ? aspen_stand(a.moisture, key)
                     : climate < 0 && y < 122 && ((key >> 18) & 7) < (y < 58 ? 5u : 3u);
    float w = h * (broad ? .33f : .323f);
    if (frost) {
        h *= 1.32f - .76f * sat((y - 120) / 150);
        w = h * .217f;
    } else if (broad) {
        h *= 1.12f;
    } else if (climate == BIOME_PINE) {
        h *= a.moisture >= .52f ? 1.6f : 1.22f;
    }
    if (level > 1) {
        Color c = broad ? aspen_color(a.moisture, key) : needles(frost, key);
        if (frost) c = mix(c, (Color){.86f, .94f, 1}, .46f);
        n = treetop(n, x, y, z, h, w * 1.32f, c);
        x += (key & 16 ? 1.43f : -1.43f) * w;
        z += (key & 32 ? .81f : -.81f) * w;
        if (x < grid[0][0].x || x >= grid[0][6].x || z < grid[0][0].z || z >= grid[6][0].z)
            return n;
        y = terrain_plane(x, z, 2).y;
        if (y < .7f) return n;
        return treetop(n, x, y, z, h * .81f, w, shade(c, .87f));
    }
    if (broad) return aspen(n, x, y, z, h, aspen_color(a.moisture, key), key, level);
    return fir(n, x, y, z, h, w, key, level, frost);
}
