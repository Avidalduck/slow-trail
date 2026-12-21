#include "convoy.h"
#include "net_protocol.h"
#include "world.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

enum { N = NET_PLAYERS };
static const float pi = 3.14159265f;
static const Controls winch = {.winch = true}, gas = {.throttle = 1}, coast = {0};

/* Each driver owns one truck and sees the rest only through the relay.
 * Delay each hop by a frame, then try either side polling in the same
 * frame as the sender. Drop every seventh transmission in all cases. */
typedef struct {
    TrailGroup radio;
    Truck t;
    Convoy c;
    Controls pad;
    bool paused, silent;
    uint8_t packet[TRAIL_FRAME_SIZE];
    size_t queued;
} Driver;
static Driver fleet[N + 1];
static enum { BOTH_DELAYED, GUEST_FIRST, HOST_FIRST } schedule;

static void start(int slot, float x, float z, float yaw) {
    static uint32_t guest_id = 7002;
    Driver *d = &fleet[slot];
    *d = (Driver){0};
    d->c.id = slot == 1 ? 7001 : guest_id++;
    trail_group_start(&d->radio, (TrailRoom){world_seed(), 7001}, slot, d->c.id);
    assert(!world_obstacle(x, z));
    d->t.drag = true;
    park(&d->t, x, z, yaw);
}

static void send_pose(int i) {
    Driver *d = &fleet[i];
    NetPose pose = convoy_pose(&d->c, &d->t, false, d->paused, false);
    d->queued = trail_group_send(&d->radio, d->packet, &pose, NULL);
    if (d->silent || d->radio.slot[i].sent % 7 == 0) d->queued = 0;
}

static void tick(int hz) {
    float dt = 1.f / hz;
    for (int i = 1; i <= N; i++) {
        Driver *d = &fleet[i];
        NetPose poses[N + 1];
        const NetPose *peers[N + 1] = {0};
        for (int j = 1; j <= N; ++j)
            if (i != j && trail_contact(&d->radio.slot[j], &poses[j])) peers[j] = &poses[j];
        if (d->paused)
            convoy_pause(&d->c);
        else
            convoy_step_group(&d->c, &d->t, d->pad, peers, i, dt);
        assert(isfinite(d->t.x + d->t.y + d->t.z + d->t.speed + d->t.slide));
        assert(!(d->c.towed && d->c.towing));
        trail_group_step(&d->radio, dt);
    }
    Driver *host = &fleet[1];
    for (int i = 2; i <= N; i++) {
        Driver *guest = &fleet[i];
        if (schedule == GUEST_FIRST) send_pose(i);
        if (guest->queued) assert(trail_group_receive(&host->radio, i, guest->packet, guest->queued));
    }
    if (schedule == HOST_FIRST) send_pose(1);
    for (int i = 2; i <= N; i++) {
        if (host->queued) trail_group_receive(&fleet[i].radio, 1, host->packet, host->queued);
        if (schedule != GUEST_FIRST) send_pose(i);
    }
    if (schedule != HOST_FIRST) send_pose(1);
}

static void second(int hz) {
    for (int i = 0; i < hz; i++)
        tick(hz);
}

/* The simulator must advance one frame even with three remote peers. */
static void once(void) {
    for (int count = 1; count <= N; count++) {
        Convoy c = {.id = 1};
        Truck actual = {0};
        park(&actual, 0, -12, 0);
        Truck expected = actual;
        NetPose poses[N + 1];
        const NetPose *peers[N + 1] = {0};
        for (int i = 2; i <= count; i++) {
            poses[i] = (NetPose){.x = 100 * i, .id = i};
            peers[i] = &poses[i];
        }
        for (int i = 0; i < 60; i++) {
            float dt = 1.f / (15 << (i % 3));
            DriveResult result = drive_step(&expected, gas, dt);
            assert(convoy_step_group(&c, &actual, gas, peers, 1, dt) == result);
            assert(expected.x == actual.x && expected.z == actual.z && expected.speed == actual.speed);
            assert(expected.distance == actual.distance && expected.spin == actual.spin);
        }
    }
}

/* A pair reels in an overturned guest. The second pair is inside winch
 * range the whole time, remains untouched, then starts its own rescue. */
static void independent(int hz) {
    start(1, 0, -18, 0);
    start(2, 0, 18, pi);
    start(3, 0, 6, 0);
    start(4, 0, -6, 0);
    fleet[4].t.tipped = true;
    fleet[4].t.roll = pi;
    second(hz);
    assert(fleet[4].t.tipped && fleet[1].c.candidate == 4 && fleet[2].c.candidate == 3);
    fleet[1].pad = winch;
    second(hz);
    for (int j = 2; j <= 3; ++j)
        assert(!fleet[j].c.towed && !fleet[j].t.towed && fleet[j].t.z == (j == 2 ? 18 : 6));
    fleet[2].pad = winch;
    fleet[3].pad.brake = true;
    second(hz);
    assert(fleet[3].t.z == 6 && fleet[3].c.puller == 2);
    fleet[3].pad = coast;
    second(hz);
    for (int j = 1; j <= N; ++j)
        assert(fleet[j].c.line[1] == 4 && fleet[j].c.line[2] == 3);
    assert(fleet[1].t.brake && fleet[2].t.brake && !fleet[4].t.tipped);
    fleet[1].pad = coast;
    second(hz);
    assert(!fleet[1].c.target && !fleet[4].c.puller && fleet[4].t.z < -11);
    assert(fleet[2].c.target == 3 && fleet[3].c.puller == 2 && fleet[3].t.z > 11);
    fleet[2].paused = true;
    second(hz);
    assert(!fleet[2].c.towing && !fleet[3].c.towed);
    fleet[2].paused = false;
    second(hz);
    assert(!fleet[2].c.towing && !fleet[2].t.winching && !fleet[3].c.towed);
}

/* All three pullers choose the same victim. The losers keep Y held even
 * after the winner releases. No extra lines may appear. */
static void contest(int hz, int victim) {
    const float positions[][2] = {{0, -11}, {0, 11}, {7, 0}};
    int winner = victim == 1 ? 2 : 1;
    start(victim, 0, 0, 0);
    for (int j = 1, k = 0; j <= N; ++j)
        if (j != victim) {
            start(j, positions[k][0], positions[k][1], 0);
            k++;
        }
    second(hz);
    for (int j = 1; j <= N; ++j)
        if (j != victim) {
            assert(fleet[j].c.candidate == victim);
            fleet[j].pad = winch;
        }
    second(hz);
    assert(fleet[victim].c.puller == winner);
    for (int j = 1; j <= N; ++j) {
        assert(fleet[j].c.towing == (j == winner));
        assert(fleet[j].c.towed == (j == victim));
        assert(fleet[j].c.line[winner] == victim);
    }
    fleet[winner].pad = coast;
    second(hz);
    for (int j = 1; j <= N; ++j)
        assert(!fleet[j].c.towing && !fleet[j].c.towed && !fleet[j].t.winching);
}

/* A guest pushes another guest as the host pushes the fourth truck.
 * Keep a pair in each half of the road and compare against fixed targets. */
static void impacts(int hz, bool fixed) {
    start(1, 0, -18, 0);
    start(2, 0, 18, pi);
    start(3, 0, 10, pi);
    start(4, 0, -10, 0);
    fleet[3].paused = fleet[4].paused = fixed;
    second(hz);
    fleet[1].pad = fleet[2].pad = gas;
    bool a = false, b = false;
    for (int i = 0; i < 2 * hz; ++i) {
        tick(hz);
        a |= fleet[1].c.touching;
        b |= fleet[2].c.touching;
        assert(fleet[4].t.z - fleet[1].t.z > 1.5f && fleet[2].t.z - fleet[3].t.z > 1.5f);
    }
    assert(a && b);
    if (fixed)
        assert(fleet[3].t.z == 10 && fleet[4].t.z == -10);
    else
        assert(fleet[3].t.z < 9.5f && fleet[4].t.z > -9.5f);
}

/* Head-on across a crest. Vary the missing packet's timing and run the
 * same approach over both the direct and the relayed route. */
static void head_on(int hz, int a, int shift, float speed) {
    start(3 - a, 0, -80, 0);
    start(a, 0, -18, 0);
    start(3, 0, 18, pi);
    start(4, 0, 80, 0);
    for (int i = 0; i < hz + shift; ++i)
        tick(hz);
    fleet[a].t.speed = fleet[3].t.speed = speed;
    fleet[a].pad = fleet[3].pad = gas;
    bool touched = false;
    for (int i = 0; i < 3 * hz; ++i) {
        tick(hz);
        touched |= fleet[a].c.touching || fleet[3].c.touching;
        assert(fleet[3].t.z - fleet[a].t.z > 1.5f);
        assert(fleet[a].t.speed > -9 && fleet[3].t.speed > -9);
    }
    assert(touched);
}

static void pileup(int hz, float speed) {
    start(1, 0, -18, 0);
    start(2, 0, -4, 0);
    start(3, 0, 4, pi);
    start(4, 0, 18, pi);
    second(hz);
    fleet[1].t.speed = fleet[4].t.speed = speed;
    fleet[1].pad = fleet[4].pad = gas;
    bool touched[N + 1] = {0};
    for (int i = 0; i < 3 * hz; ++i) {
        tick(hz);
        for (int j = 1; j <= N; ++j) {
            touched[j] |= fleet[j].c.touching;
            if (j < N) assert(fleet[j + 1].t.z - fleet[j].t.z > 1.5f);
        }
    }
    for (int j = 1; j <= N; ++j)
        assert(touched[j]);
}

/* Lose a target while another cable is active. When radio contact returns,
 * only a new Y press may start a tow. Repeat with a replacement in the
 * same slot on the opposite side of the puller, with no empty frame. */
static void replacement(int hz) {
    start(1, 0, -18, 0);
    start(2, 0, 6, 0);
    start(3, 0, -8, 0);
    start(4, 0, 16, 0);
    Driver *a = &fleet[2], *b = &fleet[4];
    second(hz);
    fleet[1].pad = a->pad = winch;
    second(hz);
    assert(a->c.target == 4 && b->c.puller == 2);
    b->silent = true;
    for (int i = 0; i < hz / 2; ++i)
        tick(hz);
    assert(a->radio.slot[4].visible && !a->c.towing && !a->t.winching);
    b->silent = false;
    second(hz);
    assert(!a->c.towing && !b->c.towed);
    a->pad = coast;
    tick(hz);
    a->pad = winch;
    second(hz);
    assert(a->c.target == 4 && b->c.puller == 2);
    uint32_t old = b->c.id;
    trail_group_leave(&fleet[1].radio, 4);
    start(4, 0, -3, 0);
    NetPose join = convoy_pose(&b->c, &b->t, false, false, false);
    size_t n = trail_group_send(&b->radio, b->packet, &join, NULL);
    assert(trail_group_receive(&fleet[1].radio, 4, b->packet, n));
    for (int i = 0; i < hz; ++i) {
        tick(hz);
        assert(!b->c.towed && !a->c.touching && !a->t.winching);
    }
    assert(a->radio.slot[4].target.id == b->c.id && b->c.id != old);
    assert(!a->c.towing && a->t.z == 6 && b->t.z == -3);
    assert(fleet[1].c.target == 3 && fleet[3].c.puller == 1);
}

/* Exact range, equal distances, moving candidates and old pre-warp claims. */
static void latch(void) {
    Truck t = {.drag = true};
    park(&t, 0, 0, 0);
    Convoy c = {.id = 2};
    NetPose a = {.id = 1, .z = -23, .y = t.y}, b = {.id = 3, .z = 23, .y = t.y};
    NetPose d = {.id = 4, .z = -7, .y = t.y, .flags = NET_STAGING};
    const NetPose *peers[N + 1] = {NULL, &a, NULL, &b, &d};
    float dt = 1.f / 30;
    convoy_step_group(&c, &t, coast, peers, 2, dt);
    assert(c.candidate == 1);
    d.flags = NET_FIXED;
    convoy_step_group(&c, &t, winch, peers, 2, dt);
    assert(c.target == 1);
    d.flags = 0;
    a.z = -24;
    convoy_step_group(&c, &t, winch, peers, 2, dt);
    assert(c.target == 1);
    a.z = -26;
    convoy_step_group(&c, &t, winch, peers, 2, dt);
    assert(!c.target && !t.winching);
    convoy_step_group(&c, &t, coast, peers, 2, dt);
    assert(c.candidate == 4);
    convoy_step_group(&c, &t, winch, peers, 2, dt);
    assert(c.target == 4);
    d.z = 8;
    d.warp++;
    convoy_step_group(&c, &t, winch, peers, 2, dt);
    assert(!c.target && !c.touching && !t.winching);
    d.flags = NET_TOW;
    d.tow = 2;
    d.tow_id = c.id;
    d.tow_warp = c.warp;
    convoy_reset(&c);
    convoy_step_group(&c, &t, coast, peers, 2, dt);
    assert(!c.towed && !t.towed);
    d.tow_warp = c.warp;
    convoy_step_group(&c, &t, coast, peers, 2, dt);
    assert(c.puller == 4);
    convoy_pause(&c);
    uint8_t warp = c.warp;
    convoy_pause(&c);
    assert(c.warp == warp && !c.towed && !c.tracked);
    convoy_step_group(&c, &t, coast, peers, 2, dt);
    assert(!c.towed && !t.towed);
}

/* The first impact in one axis must not suppress a fast hit on another
 * axis. Crossing above the same location clears both trucks. */
static void corner(void) {
    Truck t = {0};
    park(&t, 0, 0, 0);
    Convoy c = {.id = 3};
    NetPose a = {.id = 1, .z = -3.6f, .y = t.y, .speed = 12};
    NetPose b = {.id = 2, .x = -2.9f, .y = t.y, .yaw = .5f * pi, .speed = 12};
    NetPose d = {.id = 4, .y = t.y + 6, .speed = 20};
    const NetPose *peers[N + 1] = {NULL, &a, &b, NULL, &d};
    convoy_step_group(&c, &t, coast, peers, 3, 1.f / 60);
    assert(c.previous[1].touching && c.previous[2].touching && !c.previous[4].touching);
    assert(t.speed > 6 && t.slide > 6);
}

int main(void) {
    world_init(71, true);
    world_warm(0, 0);
    once();
    latch();
    corner();
    for (int hz = 15; hz <= 60; hz *= 2) {
        schedule = BOTH_DELAYED;
        independent(hz);
        replacement(hz);
        for (int i = 1; i <= N; ++i)
            contest(hz, i);
        impacts(hz, false);
        impacts(hz, true);
        for (schedule = BOTH_DELAYED; schedule <= HOST_FIRST; ++schedule)
            for (int speed = 0; speed <= 34; speed += 17) {
                pileup(hz, speed);
                for (int shift = 0; shift < 7; ++shift)
                    for (int a = 1; a <= 2; ++a)
                        head_on(hz, a, shift, speed);
            }
    }
    world_free();
    puts("Four-player relay, 378 head-ons, 27 pileups, independent rescues and slot changes passed");
}
