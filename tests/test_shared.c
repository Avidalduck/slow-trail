#include "convoy.h"
#include "net_protocol.h"
#include "trip.h"
#include <assert.h>
#include <stdio.h>

/* Two independent copies of the trip, kit and logbook. The only information
 * the players exchange is a stream of delayed, lossy v5 snapshots. */
enum { LAG = 3 };
typedef struct {
    uint8_t data[TRAIL_PACKET_SIZE];
    bool ready;
} Packet;
typedef struct {
    TrailLink link;
    Trip trip;
    Logbook book;
    Truck truck;
    Convoy hitch;
    Packet queue[LAG];
    bool staging, fixed, mute;
} Player;
static Player host, guest;
static int slot, hz;
static const TrailRoom room = {71, 38};

static NetPose snapshot_of(const Player *p) {
    NetPose pose = convoy_pose(&p->hitch, &p->truck, false, p->fixed, p->staging);
    pose.trip = p->trip.state;
    pose.trip.actions = p->trip.input;
    return pose;
}

static void send_pose(Player *p) {
    NetPose pose = snapshot_of(p);
    Packet *packet = &p->queue[slot];
    packet->ready = trail_send(&p->link, packet->data, &pose) && !p->mute && p->link.sent % 7;
    if (packet->ready) assert(packet->data[3] == 5);
}

static void receive_pose(Player *p, const Player *from) {
    const Packet *packet = &from->queue[slot];
    trail_step(&p->link, 1.f / hz);
    if (packet->ready) assert(trail_receive(&p->link, packet->data, sizeof packet->data));
}

static void frame(void) {
    uint32_t partner = host.link.guest;
    receive_pose(&host, &guest);
    receive_pose(&guest, &host);
    if (host.link.guest != partner) trip_depart(&host.trip);
    send_pose(&host);
    send_pose(&guest);
    slot = (slot + 1) % LAG;

    NetPose p;
    Truck *t = &host.truck;
    bool ready = !host.fixed && !t->tipped && !t->airborne && !t->floating;
    Driver lead = {t->x, t->z, t->speed, ready, t->kit, host.trip.input};
    if (trip_host(&host.trip, lead, trail_contact(&host.link, &p) ? &p : NULL, host.link.guest != 0,
                  1.f / hz) && !active_trip(&host.trip.state))
        host.book.badges |= 1u << (host.trip.state.job - 1);
    if (trail_contact(&guest.link, &p)) {
        guest.staging = false;
        trip_follow(&guest.trip, p.trip);
        guest.book.badges |= p.trip.awards;
    }
    host.truck.kit = host.book.kit | (has_cargo(&host.trip.state, 1) ? KIT_CARGO : 0);
    guest.truck.kit = guest.book.kit | (has_cargo(&guest.trip.state, 2) ? KIT_CARGO : 0);
}

static void run(float seconds) {
    for (int n = (int)(hz * seconds); n > 0; n--) frame();
}

static void start(int job) {
    trip_start(&host.trip, job, -3600);
    run(.75f);
    assert(guest.trip.state.job == job && guest.trip.state.region == -1);
    assert(guest.trip.state.serial == host.trip.state.serial);
}

static void arrive(Player *p, float dx, float dz) {
    Site goal = objective(&p->trip.state);
    park(&p->truck, goal.x + dx, goal.z + dz, 0);
    convoy_reset(&p->hitch);
}

static void complete(int who, int mask) {
    assert(host.trip.state.stage == JOB_DONE && guest.trip.state.stage == JOB_DONE);
    assert(host.trip.state.actor == who && guest.trip.state.actor == who);
    assert(host.book.badges == mask && guest.book.badges == mask);
}

static void supply(void) {
    start(JOB_SUPPLY);
    arrive(&guest, 0, 0);
    run(2.8f); // Loading plus a round trip to see the guest's updated kit.
    assert(has_cargo(&host.trip.state, 2) && has_cargo(&guest.trip.state, 2));
    assert((host.link.target.kit & KIT_CARGO) && !(host.truck.kit & KIT_CARGO));
    arrive(&host, 5, -10);
    run(2);
    assert(has_cargo(&host.trip.state, 2)); // Escort cannot unload the other truck.
    arrive(&guest, -5, -10);
    run(2.8f);
    complete(2, 1);
    assert(!(guest.truck.kit & KIT_CARGO) && !(host.link.target.kit & KIT_CARGO));
}

static void rescue(void) {
    start(JOB_RESCUE);
    arrive(&guest, -12, 0);
    guest.trip.input = ACTION_PULL;
    run(2);
    assert(guest.trip.state.progress && guest.trip.state.actor == 2);
    guest.trip.input = 0;
    run(.75f);
    assert(!host.trip.state.progress && !guest.trip.state.progress);
    guest.trip.input = ACTION_PULL;
    run(2);
    assert(active_trip(&host.trip.state));
    run(1.5f);
    complete(2, 3);
    assert(!guest.trip.input);
}

static void survey(void) {
    start(JOB_SURVEY);
    arrive(&guest, 0, 0);
    guest.truck.airborne = true;
    run(.5f);
    guest.truck.airborne = false;
    guest.truck.floating = true;
    run(.5f);
    guest.truck.floating = false;
    guest.fixed = true;
    run(.5f);
    assert(!host.trip.state.stage && !guest.trip.state.stage);
    guest.fixed = false;
    run(.75f);
    for (int stage = 1; stage < 4; stage++) {
        assert(host.trip.state.stage == stage && guest.trip.state.stage == stage);
        arrive(stage & 1 ? &host : &guest, stage == 1 ? -12 : stage == 3 ? 8 : 0, 0);
        run(.75f);
    }
    complete(1, 7);
}

static void photo(void) {
    start(JOB_PHOTO);
    guest.fixed = guest.mute = true;
    guest.trip.input = ACTION_PHOTO;
    run(.6f);
    assert(active_trip(&host.trip.state) && guest.trip.input == ACTION_PHOTO);
    guest.mute = false;
    host.mute = true;
    run(.6f);
    assert(host.trip.state.stage == JOB_DONE && guest.book.badges == 7);
    // Lose every completion snapshot, then replay while the old photo is
    // still being sent. The reward must arrive but the photo cannot count twice.
    trip_start(&host.trip, JOB_PHOTO, -3600);
    run(.4f);
    assert(active_trip(&host.trip.state) && guest.trip.input == ACTION_PHOTO);
    host.mute = false;
    run(.75f);
    assert(guest.book.badges == 15 && !guest.trip.input && active_trip(&host.trip.state));
    guest.trip.input = ACTION_PHOTO;
    run(.75f);
    complete(2, 15);
    assert(!guest.trip.input);
    guest.fixed = false;
}

static void summit(void) {
    start(JOB_ASCENT);
    arrive(&host, 12, 0);
    run(1.5f);
    assert(!host.trip.state.progress && active_trip(&host.trip.state));
    guest.mute = true;
    arrive(&guest, 12, 7);
    run(3);
    assert(!host.link.visible && host.link.guest && active_trip(&host.trip.state));
    guest.mute = false;
    run(2);
    complete(1, 31);
    assert(fit(&host.book, 5) && fit(&guest.book, 5));
}

static void reconnect(void) {
    start(JOB_SUPPLY);
    arrive(&guest, 0, 0);
    run(1.2f);
    assert(has_cargo(&host.trip.state, 2) && guest.truck.kit == (KIT_RACK | KIT_CARGO));
    // Save genuinely newer packets from both directions for the old session.
    uint8_t old_guest[TRAIL_PACKET_SIZE], old_host[TRAIL_PACKET_SIZE];
    NetPose a = snapshot_of(&host), b = snapshot_of(&guest);
    a.warp++;
    b.warp++;
    assert(trail_send(&host.link, old_host, &a) && trail_send(&guest.link, old_guest, &b));
    trail_guest_left(&host.link);
    trip_depart(&host.trip);
    assert(!trail_receive(&host.link, old_guest, sizeof old_guest));
    guest = (Player){.staging = true};
    trail_start(&guest.link, room, 99);
    for (int i = 0; i < LAG; i++) host.queue[i].ready = false;
    assert(!trail_receive(&guest.link, old_host, sizeof old_host));
    run(1);
    assert(host.link.guest == 99 && guest.trip.state.job == JOB_SUPPLY);
    assert(!guest.book.badges && !guest.trip.state.stage && !guest.truck.kit);
    arrive(&host, 0, 0);
    run(1.2f);
    assert(has_cargo(&guest.trip.state, 1) && (guest.link.target.kit & KIT_CARGO));
    arrive(&host, 5, -10);
    run(1.2f);
    assert(guest.trip.state.stage == JOB_DONE && guest.book.badges == 1 && host.book.badges == 31);
}

int main(void) {
    world_init(room.seed, true);
    world_warm(0, -3600);
    for (hz = 15; hz <= 60; hz *= 2) {
        host = (Player){0};
        guest = (Player){.staging = true};
        trail_start(&host.link, room, 0);
        trail_start(&guest.link, room, 41);
        supply();
        rescue();
        survey();
        photo();
        summit();
        reconnect();
    }
    world_free();
    puts("Shared trips at 15, 30 and 60 Hz, packet loss, photo replay and guest replacement passed");
}
