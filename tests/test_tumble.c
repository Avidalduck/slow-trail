/* Inspect the same tracked poses used for rendering and photography. */
#include "../source/world.c"
#include <assert.h>
#include <stdio.h>

static Animal *place(int kind) {
    float r = world_animal_flying(kind) ? 2.8f
              : kind == MARMOT          ? .45f
              : kind == MEADOW_RABBIT   ? 1.f
                                        : 2.1f;
    herd_count = 1;
    herd[0] = (Animal){.kind = kind, .z = -r, .home_z = -r};
    return herd;
}

static void misses(void) {
    float y = world_height(0, 0);
    Animal *a = place(VALLEY_DEER);
    world_animal_contact(.04f, 0, 0, y, -1.9f, 0, 0, 0);
    world_animal_contact(.04f, 0, 0, y, -1.9f, 0, -11, 0);
    world_animal_contact(.04f, 0, 1.75f, y, -1.9f, 0, 22, 0);
    world_animal_contact(.04f, 0, .1f, y + 5, -1.9f, 0, 22, 0);
    world_animal_contact(.04f, 0, .1f, y - 5, -1.9f, 0, 22, 0);
    assert(!a->fall.remaining);
    world_animal_contact(.04f, 0, .1f, y, 1.9f, 0, -4, 0);
    assert(a->fall.remaining && a->vz < 0);
    a = place(SONGBIRD);
    world_animal_contact(.04f, 0, 0, y, -1.95f, 0, 22, 0);
    assert(!a->fall.remaining);
    a = place(VALLEY_DEER);
    world_animal_contact(.1f, 0, 2.6f, y, 0, 1.5707963f, 31, 0);
    assert(a->fall.remaining); /* nose already passed between ticks */
}

typedef struct {
    float spin, lift, distance, joint;
} Peak;
static Peak strike(int kind, float speed, int hz) {
    static Vtx mesh[ANIMAL_CAP + 1];
    Animal *a = place(kind);
    float dt = 1.f / hz;
    Sighting q = {.a = a};
    q.face = animal_world(a, 0, &q.x, &q.y, &q.z);
    assert(fabsf(q.x) + fabsf(q.z) < .001f);
    world_animal_contact(dt, 0, .18f, q.y, -1.85f, 0, speed, 0);
    assert(a->fall.remaining > 0);
    Peak peak = {.spin = fabsf(a->fall.spin)};
    for (int i = 0; i < 2 * hz; i++) {
        world_wildlife_step(dt, 0);
        q.face = animal_world(a, i * dt, &q.x, &q.y, &q.z);
        float left = a->fall.remaining;
        world_animal_contact(dt, i * dt, q.x, q.y, q.z - 1.8f, 0, 28, 0);
        assert(a->fall.remaining == left);
        if (left > 0) {
            peak.lift = fmaxf(peak.lift, a->fall.lift);
            peak.joint = fmaxf(peak.joint, fabsf(a->fall.joint));
            peak.distance = fmaxf(peak.distance, hypotf(a->x, a->z));
        }
        mesh[ANIMAL_CAP].x = 77;
        int n = pose_sighting(mesh, &q, i * dt);
        assert(n > 0 && n <= ANIMAL_CAP && mesh[ANIMAL_CAP].x == 77);
        for (int j = 0; j < n; j++)
            assert(isfinite(mesh[j].x + mesh[j].y + mesh[j].z));
    }
    assert(a->fall.remaining == 0 && a->immunity > 0 && a->linger > 0 && peak.joint > 0);
    return peak;
}

static void pass_wildlife(void) {
    biome_set(BIOME_FROST);
    for (unsigned i = 0; i < 4; i++) {
        world_init(71 + i * 179389, true);
        float z = 1380, x = world_pass(z).x;
        world_warm(x, z);
        int nearby = 0;
        for (int j = 0; j < herd_count; j++) {
            Animal *a = &herd[j];
            if (hypotf(a->x - x, a->z - z) < PHOTO_FAR) nearby++;
        }
        assert(nearby > 0);
        world_free();
    }
}
int main(void) {
    biome_set(BIOME_PINE);
    world_init(71, true);
    world_warm(0, 0);
    misses();
    for (int hz = 15; hz <= 60; hz *= 2) {
        Peak low = strike(VALLEY_DEER, 2, hz), high = strike(VALLEY_DEER, 24, hz);
        assert(high.spin > low.spin && high.lift > low.lift && high.distance > low.distance);
    }
    for (int k = 0; k < ANIMAL_KINDS; k++)
        strike(k, 11, 30);
    world_free();
    pass_wildlife();
    puts("Wildlife contact, swept hits, relative speed, articulated recovery and alpine sightings "
         "passed");
}
