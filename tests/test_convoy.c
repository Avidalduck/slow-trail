#include "convoy.h"
#include "model.h"
#include "net_protocol.h"
#include "rig.h"
#include "world.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

/* Two players share the same loaded terrain. Everything one driver learns
 * about the other crosses the actual packet encoder and decoder. */
typedef struct {
    Truck truck;
    Convoy hitch;
    TrailLink link;
    bool paused, queued;
    uint8_t packet[TRAIL_PACKET_SIZE];
} Driver;

static const float pi = 3.14159265f;
static const Controls gas = {.throttle = 1}, winch = {.winch = true}, coast = {0};

static void start(Driver *d, bool guest, float x, float z, float yaw) {
    *d = (Driver){0};
    trail_start(&d->link, (TrailRoom){world_seed(), 51}, guest ? 27 : 0);
    d->hitch.id = guest ? d->link.guest : d->link.room.id;
    d->truck.drag = true;
    park(&d->truck, x, z, yaw);
    assert(!world_obstacle(x, z));
}

static void drive(Driver *d, Controls input, float dt) {
    NetPose p;
    if (!d->paused)
        convoy_step(&d->hitch, &d->truck, input, trail_contact(&d->link, &p) ? &p : NULL, !d->link.host,
                    dt);
    assert(isfinite(d->truck.x + d->truck.y + d->truck.z + d->truck.speed + d->truck.slide));
    trail_step(&d->link, dt);
}

/* Deliver a frame late and discard every seventh packet. */
static void exchange(Driver *from, Driver *to) {
    if (from->queued) assert(trail_receive(&to->link, from->packet, sizeof from->packet));
    NetPose pose = convoy_pose(&from->hitch, &from->truck, false, from->paused, false);
    from->queued = trail_send(&from->link, from->packet, &pose) && from->link.sent % 7 != 0;
}

static void tick(Driver *a, Controls pa, Driver *b, Controls pb, int hz) {
    drive(a, pa, 1.f / hz);
    drive(b, pb, 1.f / hz);
    exchange(a, b);
    exchange(b, a);
}

enum Impact { REAR, SIDE, HEAD_ON, PAUSED, MISS };

static void impact(int hz, bool guest, enum Impact type, bool drag) {
    Driver a, b;
    bool head = type == HEAD_ON;
    start(&a, guest, type == MISS ? 2.5f : 0, head ? -18 : -8, 0);
    start(&b, !guest, 0, head ? 18 : 0, head ? pi : type == SIDE ? .5f * pi : 0);
    b.truck.drag = drag;
    b.paused = type == PAUSED;
    bool contacted = false;
    for (int i = 0; i < 3 * hz; i++) {
        tick(&a, gas, &b, head ? gas : coast, hz);
        contacted |= a.hitch.touching || b.hitch.touching;
        if (type != MISS) assert(b.truck.z - a.truck.z > 1.5f);
        /* A single impact must not bounce harder as old packets arrive. */
        if (head) assert(a.truck.speed > -9 && b.truck.speed > -9);
    }
    assert(contacted == (type != MISS));
    if (type == MISS) assert(a.truck.z > b.truck.z + 5 && fabsf(b.truck.z) < .1f);
    if (type == REAR || type == SIDE) assert(b.truck.z > .5f);
    if (type == PAUSED) assert(b.truck.z == 0 && a.truck.z < -3);
}

/* Compare the exact frame sent with the decoded target, before smoothing.
 * Quantization should move no point on a wheel by more than 2 mm. */
static void check_mesh(const Truck *sent, const NetPose *target) {
    static Vtx local[MODEL_CAP], remote[MODEL_CAP];
    Truck peer;
    convoy_truck(&peer, target);
    assert(peer.rig == sent->rig && peer.kit == sent->kit && peer.locks == sent->locks);
    assert(peer.parts == sent->parts && peer.brake == sent->brake && peer.lights == sent->lights);
    for (int i = 0; i < 4; ++i)
        assert(fabsf(remainderf(peer.phase[i] - sent->phase[i], 2 * pi)) < .000051f);
    for (int slot = 1; slot <= NET_PLAYERS; ++slot) {
        int n = truck_model(local, sent, slot, false);
        assert(n > 0 && truck_model(remote, &peer, slot, false) == n);
        for (int i = 0; i < n; i++) {
            float dx = local[i].x - remote[i].x, dy = local[i].y - remote[i].y,
                  dz = local[i].z - remote[i].z;
            assert(dx * dx + dy * dy + dz * dz < .002f * .002f);
            /* Dirt is local. Paint, lamps and accessories travel with the truck. */
            if (sent->grime <= .02f)
                assert(local[i].r == remote[i].r && local[i].g == remote[i].g &&
                       local[i].b == remote[i].b);
        }
    }
}

/* Force different slip at all four wheels, near the spring stops and at
 * wrap boundaries. Include every configuration on one live link. */
static void equipment(void) {
    Driver driver, viewer;
    start(&driver, true, 0, 0, .812f);
    start(&viewer, false, 0, 12, 0);
    Truck *t = &driver.truck;
    t->lights = true;
    t->pitch = .575f;
    t->roll = -2.135f;
    t->spin = 5.142f;
    for (int i = 0; i < 4; i++) {
        t->spring[i] = i & 1 ? -.205f : .265f;
        t->phase[i] = pi - i * 2.09f;
    }
    for (int rig = 0; rig < RIG_COUNT; rig++) {
        t->rig = rig;
        for (int kit = 0; kit < 16; kit++) {
            t->kit = kit;
            t->parts = kit & 7;
            t->brake = kit & KIT_CARGO;
            t->steer = kit & KIT_TYRES ? .01f : -.74623f;
            for (int locks = 0; locks <= 2; locks++) {
                t->locks = locks;
                trail_step(&driver.link, 1.f / 15);
                NetPose pose = convoy_pose(&driver.hitch, t, false, true, false);
                assert(trail_send(&driver.link, driver.packet, &pose));
                assert(trail_receive(&viewer.link, driver.packet, sizeof driver.packet));
                check_mesh(t, &viewer.link.target);
                check_mesh(t, &viewer.link.shown);
            }
        }
    }
}

/* A packed mesh can start immediately after another player's last
 * vertex. Allow space for the whole cable or for foam and droplets. */
static void full_mesh(void) {
    static Vtx v[MODEL_CAP + 1];
    v[MODEL_CAP].x = 45678;
    Truck far = {.z = 20};
    for (int i = 1; i <= NET_PLAYERS; i++)
        for (int r = 0; r < RIG_COUNT; r++)
            for (int p = 0; p < 8; p++) {
                Truck t = {.rig = r,
                           .parts = p,
                           .kit = 15,
                           .brake = true,
                           .lights = true,
                           .locks = 2,
                           .grime = 1,
                           .coat = 1};
                park(&t, 0, 0, 0);
                int n = truck_model(v, &t, i, true);
                assert(n + 6 + 18 * 6 + 30 * 3 <= MODEL_CAP);
                assert(tow_model(v, n, &t, &far) == n + 8 * 2 * 6);
                assert(v[MODEL_CAP].x == 45678);
            }
}

/* Watch a parked steering change, then drive one side over a rock. Check
 * the 60 Hz display between the 15 Hz snapshots, including dropped ones. */
static void wheels(float x, float z, int direction) {
    enum { FRAMES = 270 };
    Driver driver, viewer;
    start(&driver, direction < 0, x - .84f * direction, z - 5 * direction, 0);
    start(&viewer, direction > 0, x, z + 18, 0);
    driver.truck.low = true;
    float spin = 0, radians = 0, travel[2] = {0};
    int rolling = 0;
    for (int i = 0; i < FRAMES; i++) {
        Truck before = driver.truck;
        bool arriving = driver.queued;
        Controls input = coast;
        if (i < 60) input.steer = direction;
        if (i >= 90) input.throttle = .8f * direction;
        if (direction * (before.z - z) > 2.5f) input.steer = -.6f * direction;
        tick(&driver, input, &viewer, coast, 60);
        if (arriving) check_mesh(&before, &viewer.link.target);
        if (i < 15) continue;
        assert(viewer.link.visible);
        Truck shown;
        convoy_truck(&shown, &viewer.link.shown);
        if (i == 59) assert(direction * shown.steer > .95f && fabsf(shown.spin) < .01f);
        if (i == FRAMES - 1) assert(direction * shown.steer < -.5f && direction * shown.speed > 2);
        float turn = direction * remainderf(shown.spin - spin, 2 * pi);
        assert(turn > -.01f && turn < .4f);
        radians += turn;
        if (turn > .01f) rolling++;
        spin = shown.spin;
        for (int j = 0; j < 4; j += 2)
            travel[j / 2] = fmaxf(travel[j / 2], fabsf(shown.spring[j] - shown.spring[j + 1]));
    }
    /* A phase wrap must never cost a whole revolution. */
    assert(fabsf(radians * .42f - driver.truck.distance) < .4f);
    assert(rolling > 125 && travel[0] > .1f && travel[1] > .1f);
}

static void cable(const Truck *a, const Truck *b) {
    static Vtx v[MODEL_CAP + 1];
    v[MODEL_CAP].x = 12345;
    int start = truck_model(v, b, 2, false);
    int end = tow_model(v, start, a, b);
    assert(end > start && end % 3 == 0 && end < MODEL_CAP && v[MODEL_CAP].x == 12345);
    float near_a = 100, near_b = 100;
    for (int i = start; i < end; i++) {
        float x = v[i].x + world_origin_x(), z = v[i].z + world_origin_z();
        assert(isfinite(x + z + v[i].y) && v[i].a == 1);
        near_a = fminf(near_a, hypotf(x - a->x, z - a->z));
        near_b = fminf(near_b, hypotf(x - b->x, z - b->z));
    }
    assert(near_a < 2.1f && near_b < 2.1f);
}

static void rescue(int hz, bool guest, float x, float z, float roll) {
    Driver a, b;
    start(&a, guest, x, z + 12, pi);
    start(&b, !guest, x, z, 0);
    assert(world_rock_lift(x, z) > .7f);
    b.truck.roll = roll;
    b.truck.tipped = roll != 0;
    for (int i = 0; i < hz; i++)
        tick(&a, coast, &b, coast, hz);
    assert(b.truck.tipped == (roll != 0));
    cable(&a.truck, &b.truck);
    for (int i = 0; i < 4 * hz; i++) {
        tick(&a, winch, &b, coast, hz);
        if (i == hz) assert(a.hitch.towing && b.hitch.towed && b.truck.towed && !a.truck.winching);
    }
    for (int i = 0; i < hz; i++)
        tick(&a, coast, &b, coast, hz);
    assert(!a.hitch.towing && !b.hitch.towed && !b.truck.towed && !b.truck.tipped);
    assert(b.truck.z > z + 5 && b.truck.z < a.truck.z - 3);
}

/* Both drivers press Y at once. The host on shore must reel the guest in,
 * even when the guest has automatic braking enabled. */
static void river(void) {
    Driver host, guest;
    float x = world_river_x(0);
    world_warm(x, 0);
    start(&host, false, x - 22, 0, .5f * pi);
    start(&guest, true, x, 0, -.5f * pi);
    for (int i = 0; i < 30; i++)
        tick(&host, coast, &guest, coast, 30);
    assert(guest.truck.floating && !host.truck.floating);
    for (int i = 0; i < 180; i++) {
        tick(&host, winch, &guest, winch, 30);
        if (i > 15) assert(host.hitch.towing && guest.hitch.towed && !guest.hitch.towing);
    }
    assert(!guest.truck.floating && guest.truck.x < x - 15 && guest.truck.x > host.truck.x + 3);
}

static void release(void) {
    Driver a, b;
    start(&a, false, 0, 0, 0);
    start(&b, true, 0, 14, 0);
    for (int i = 0; i < 30; i++)
        tick(&a, coast, &b, coast, 30);
    for (int i = 0; i < 15; i++)
        tick(&a, winch, &b, coast, 30);
    assert(a.hitch.towing && b.hitch.towed);
    /* Fast travel must break the line, not sweep the guest through us. */
    park(&b.truck, 0, -14, 0);
    convoy_reset(&b.hitch);
    for (int i = 0; i < 15; i++)
        tick(&a, winch, &b, coast, 30);
    assert(!a.hitch.towing && !a.truck.winching && !a.hitch.touching);
    assert(fabsf(a.truck.z) < .1f && fabsf(b.truck.z + 14) < .1f);
    tick(&a, coast, &b, coast, 30);
    for (int i = 0; i < 15; i++)
        tick(&a, winch, &b, coast, 30);
    assert(a.hitch.towing && b.hitch.towed);
    /* Freeze both packet streams. Contact expires before the map marker.
     * Holding Y through a dropout must not switch to a nearby tree. */
    for (int i = 0; i < 15; i++) {
        drive(&a, winch, 1.f / 30);
        drive(&b, coast, 1.f / 30);
    }
    assert(a.link.visible && b.link.visible && !a.hitch.towing && !b.hitch.towed);
    trail_guest_left(&a.link);
    drive(&a, winch, 1.f / 30);
    assert(!a.truck.winching && !a.hitch.tracked);
    drive(&a, coast, 1.f / 30);
    drive(&a, winch, 1.f / 30);
    assert(a.truck.winching);
}

static void long_winch(void) {
    Driver a, b;
    for (int rack = 0; rack < 2; ++rack) {
        start(&a, false, 0, -14, 0);
        start(&b, true, 0, 14, 0);
        if (rack) a.truck.kit = KIT_RACK;
        for (int i = 0; i < 30; i++)
            tick(&a, coast, &b, coast, 30);
        for (int i = 0; i < 15; i++)
            tick(&a, winch, &b, coast, 30);
        assert(a.hitch.towing == rack && b.hitch.towed == rack);
    }
}
int main(void) {
    world_init(71, true);
    world_warm(0, 0);
    equipment();
    full_mesh();
    for (int hz = 15; hz <= 60; hz *= 2)
        for (int guest = 0; guest < 2; guest++)
            for (int type = REAR; type <= MISS; type++)
                for (int drag = 0; drag < 2; drag++)
                    impact(hz, guest, type, drag);
    release();
    long_winch();
    river();
    /* Valley and alpine boulders from test_rocks, including a rebased mesh. */
    const float rocks[][2] = {{57.072144f, 31.997681f}, {-724.063110f, 1144.769897f}};
    for (int i = 0; i < 2; i++) {
        float x = rocks[i][0], z = rocks[i][1];
        world_warm(x, z);
        if (i == 0) {
            wheels(x, z, 1);
            wheels(x, z, -1);
        }
        for (int hz = 15; hz <= 60; hz *= 2)
            for (int guest = 0; guest < 2; guest++)
                for (int turns = 0; turns <= 2; turns++)
                    rescue(hz, guest, x, z, turns * .5f * pi);
    }
    world_free();
    puts("60 paired collision and clearance checks, 144 truck setups, peer wheels, 36 boulder rescues, "
         "river tow and "
         "release passed");
}
