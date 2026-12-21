#include "convoy.h"
#include "net_protocol.h"
#include "trip.h"
#include <assert.h>
#include <stdio.h>

/* Separate trucks, logbooks and trip state. Guests upload a single pose.
 * Only the host broadcasts to everyone. Delay both directions and drop
 * every seventh transmission, with additional outages during certain jobs. */
enum { LAG = 3 };
typedef struct {
    uint8_t data[TRAIL_FRAME_SIZE];
    size_t size;
} Packet;
typedef struct {
    TrailGroup radio;
    Trip trip;
    Logbook book;
    Truck truck;
    Convoy hitch;
    Packet queue[LAG];
    bool staging, fixed, mute, deaf;
} Player;
static Player crew[NET_PLAYERS + 1];
static Player *const host = &crew[1];
static int slot, hz;
static const TrailRoom room = {71, 38};

static void join(int who, uint32_t id) {
    Player *p = &crew[who];
    *p = (Player){.staging = who != 1};
    trail_group_start(&p->radio, room, who, id);
    p->hitch.id = id;
}

static void leave(int who) {
    trail_group_leave(&host->radio, who);
    trip_depart_slot(&host->trip, who);
    crew[who] = (Player){0};
}

static NetPose snapshot_of(const Player *p) {
    NetPose pose = convoy_pose(&p->hitch, &p->truck, false, p->fixed, p->staging);
    pose.trip = p->trip.state;
    pose.trip.actions = p->trip.input;
    return pose;
}

static void send_pose(Player *p) {
    NetPose pose = snapshot_of(p);
    Packet *packet = &p->queue[slot];
    packet->size = trail_group_send(&p->radio, packet->data, &pose, p->trip.credits);
    if (packet->size) assert(packet->data[3] == TRAIL_VERSION);
    if (p->mute || !(p->radio.slot[p->radio.self].sent % 7)) packet->size = 0;
}

static void frame(void) {
    float dt = 1.f / hz;
    unsigned members = 1u << 1;
    NetPose samples[NET_PLAYERS + 1];
    const NetPose *peers[NET_PLAYERS + 1] = {0};
    trail_group_step(&host->radio, dt);
    for (int i = 2; i <= NET_PLAYERS; i++) {
        Player *g = &crew[i];
        if (!g->radio.self) continue;
        trail_group_step(&g->radio, dt);
        const Packet *up = &g->queue[slot], *down = &host->queue[slot];
        TrailLink *link = &host->radio.slot[i];
        uint32_t previous = link->guest;
        if (up->size) assert(trail_group_receive(&host->radio, i, up->data, up->size));
        if (previous != link->guest) trip_depart_slot(&host->trip, i);
        if (link->guest) members |= 1u << i;
        if (trail_contact(link, &samples[i])) peers[i] = &samples[i];
        // Frames in flight at a join may lack the new guest's echo.
        if (down->size && !g->deaf) trail_group_receive(&g->radio, 1, down->data, down->size);
        send_pose(g);
    }
    if (members != (1u << 1))
        send_pose(host);
    else
        host->queue[slot].size = 0;
    slot = (slot + 1) % LAG;

    Truck *t = &host->truck;
    bool ready = !host->fixed && !t->tipped && !t->airborne && !t->floating;
    Driver lead = {t->x, t->z, hypotf(t->speed, t->slide), ready, t->kit, host->trip.input};
    if (trip_host_group(&host->trip, lead, peers, members, dt) && !active_trip(&host->trip.state))
        host->book.badges |= 1u << (host->trip.state.job - 1);
    for (int i = 1; i <= NET_PLAYERS; i++) {
        Player *p = &crew[i];
        if (!p->radio.self) continue;
        NetPose update;
        if (i != 1 && trail_contact(&p->radio.slot[1], &update)) {
            p->staging = false;
            trip_follow(&p->trip, update.trip);
            p->book.badges |= update.trip.awards;
        }
        p->truck.kit = p->book.kit | (has_cargo(&p->trip.state, i) ? KIT_CARGO : 0);
    }
}

static void run(float seconds) {
    for (int n = (int)(hz * seconds); n > 0; n--)
        frame();
}

static void start(int job) {
    trip_start(&host->trip, job, -3600);
    run(.75f);
    for (int i = 2; i <= NET_PLAYERS; i++) {
        if (!crew[i].radio.self) continue;
        Journey j = crew[i].trip.state;
        assert(j.job == job && j.region == -1 && j.serial == host->trip.state.serial);
    }
}

static void arrive(Player *p, float dx, float dz) {
    Site goal = objective(&p->trip.state);
    park(&p->truck, goal.x + dx, goal.z + dz, 0);
    convoy_reset(&p->hitch);
}

static void complete(int who, int mask) {
    for (int i = 1; i <= NET_PLAYERS; i++) {
        if (!crew[i].radio.self) continue;
        Journey j = crew[i].trip.state;
        assert(j.stage == JOB_DONE && j.actor == who);
        assert(crew[i].book.badges == mask);
        if (i != 1) assert(host->trip.credits[i] == mask && j.awards == mask);
    }
}

static void supply(int carrier) {
    Player *guest = &crew[carrier];
    start(JOB_SUPPLY);
    arrive(guest, 0, 0);
    run(2.8f); // Loading plus a round trip to see the updated kit.
    assert(has_cargo(&host->trip.state, carrier) && has_cargo(&guest->trip.state, carrier));
    assert((host->radio.slot[carrier].target.kit & KIT_CARGO) && !(host->truck.kit & KIT_CARGO));
    arrive(host, 5, -10);
    run(2);
    assert(has_cargo(&host->trip.state, carrier)); // Escort cannot unload the other truck.
    arrive(guest, -5, -10);
    run(2.8f);
    complete(carrier, 1);
    assert(!(guest->truck.kit & KIT_CARGO) && !(host->radio.slot[carrier].target.kit & KIT_CARGO));
}

static void rescue(int rescuer) {
    Player *guest = &crew[rescuer];
    start(JOB_RESCUE);
    arrive(guest, -12, 0);
    guest->trip.input = ACTION_PULL;
    run(2);
    assert(guest->trip.state.progress && guest->trip.state.actor == rescuer);
    guest->trip.input = 0;
    run(.75f);
    assert(!host->trip.state.progress && !guest->trip.state.progress);
    guest->trip.input = ACTION_PULL;
    run(2);
    assert(active_trip(&host->trip.state));
    run(1.5f);
    complete(rescuer, 3);
    assert(!guest->trip.input);
}

static void survey(int count) {
    Player *guest = &crew[count];
    start(JOB_SURVEY);
    arrive(guest, 0, 0);
    guest->truck.airborne = true;
    run(.5f);
    guest->truck.airborne = false;
    guest->truck.floating = true;
    run(.5f);
    guest->truck.floating = false;
    guest->fixed = true;
    run(.5f);
    assert(!host->trip.state.stage && !guest->trip.state.stage);
    guest->fixed = false;
    run(.75f);
    for (int stage = 1; stage < 4; stage++) {
        assert(host->trip.state.stage == stage && guest->trip.state.stage == stage);
        arrive(&crew[1 + (3 - stage) % count], stage == 1 ? -12 : stage == 3 ? 8 : 0, 0);
        run(.75f);
    }
    complete(1, 7);
}

static void photo(int photographer) {
    Player *guest = &crew[photographer];
    start(JOB_PHOTO);
    guest->fixed = guest->mute = true;
    guest->trip.input = ACTION_PHOTO;
    run(.6f);
    assert(active_trip(&host->trip.state) && guest->trip.input == ACTION_PHOTO);
    guest->mute = false;
    host->mute = true;
    run(.6f);
    assert(host->trip.state.stage == JOB_DONE && guest->book.badges == 7);
    // Lose every completion snapshot, then replay while the old photo is
    // still being sent. The reward must arrive but the photo cannot count twice.
    trip_start(&host->trip, JOB_PHOTO, -3600);
    run(.4f);
    assert(active_trip(&host->trip.state) && guest->trip.input == ACTION_PHOTO);
    host->mute = false;
    run(.75f);
    assert(guest->book.badges == 15 && !guest->trip.input && active_trip(&host->trip.state));
    guest->trip.input = ACTION_PHOTO;
    run(.75f);
    complete(photographer, 15);
    assert(!guest->trip.input);
    guest->fixed = false;
}

static void summit(int count) {
    Player *guest = &crew[count];
    start(JOB_ASCENT);
    for (int i = 1; i < count; i++)
        arrive(&crew[i], 12, 7 * (i - 2));
    run(1.5f);
    assert(!host->trip.state.progress && active_trip(&host->trip.state));
    arrive(guest, 5, 7);
    guest->truck.slide = 1.25f;
    run(1.5f);
    assert(!host->trip.state.progress && active_trip(&host->trip.state));
    guest->mute = true;
    guest->truck.slide = 0;
    run(3);
    TrailLink *link = &host->radio.slot[count];
    assert(!link->visible && link->guest && active_trip(&host->trip.state));
    guest->mute = false;
    run(2);
    complete(1, 31);
    for (int i = 1; i <= count; i++)
        assert(fit(&crew[i].book, 5));
}

static void reconnect(int carrier) {
    Player *guest = &crew[carrier];
    start(JOB_SUPPLY);
    arrive(guest, 0, 0);
    run(1.2f);
    assert(has_cargo(&host->trip.state, carrier) && guest->truck.kit == (KIT_RACK | KIT_CARGO));
    // Save genuinely newer frames from both directions for the old session.
    uint8_t old_guest[TRAIL_PACKET_SIZE], old_host[TRAIL_FRAME_SIZE];
    NetPose a = snapshot_of(host), b = snapshot_of(guest);
    a.warp++;
    b.warp++;
    assert(trail_group_send(&host->radio, old_host, &a, host->trip.credits) == sizeof old_host);
    assert(trail_group_send(&guest->radio, old_guest, &b, NULL) == sizeof old_guest);
    leave(carrier);
    assert(!trail_group_receive(&host->radio, carrier, old_guest, sizeof old_guest));
    join(carrier, 99);
    assert(!trail_group_receive(&guest->radio, 1, old_host, sizeof old_host));
    run(1);
    assert(host->radio.slot[carrier].guest == 99 && guest->trip.state.job == JOB_SUPPLY);
    assert(!guest->book.badges && !guest->trip.state.stage && !guest->truck.kit);
    arrive(host, 0, 0);
    run(1.2f);
    assert(has_cargo(&guest->trip.state, 1) && (guest->radio.slot[1].target.kit & KIT_CARGO));
    arrive(host, 5, -10);
    run(1.2f);
    assert(guest->trip.state.stage == JOB_DONE && guest->book.badges == 1 && host->book.badges == 31);
    for (int i = 2; i < carrier; i++)
        assert(crew[i].trip.state.awards == 31 && host->trip.credits[i] == 31);
}

static void late_joins(void) {
    join(1, room.id);
    join(2, 42);
    supply(2);
    start(JOB_RESCUE);
    join(3, 43);
    run(1);
    assert(!crew[3].book.badges);
    arrive(&crew[3], -12, 0);
    crew[3].trip.input = ACTION_PULL;
    run(3.6f);
    join(4, 44);
    run(1);
    assert(crew[2].book.badges == 3 && crew[3].book.badges == 2 && !crew[4].book.badges);

    // A one-way outage for P3 must not block P4's photo. Replace P2
    // before P3 hears the result. Check every personalized reward.
    start(JOB_PHOTO);
    crew[3].deaf = true;
    crew[4].fixed = true;
    crew[4].trip.input = ACTION_PHOTO;
    run(1);
    assert(host->trip.state.actor == 4 && crew[2].book.badges == 11 && crew[3].book.badges == 2);
    leave(2);
    join(2, 92);
    trip_start(&host->trip, JOB_SUPPLY, -3600);
    crew[3].deaf = crew[4].fixed = false;
    run(1);
    assert(!crew[2].book.badges && crew[3].book.badges == 10 && crew[4].book.badges == 8);

    arrive(&crew[4], 0, 0);
    run(2.5f);
    assert(has_cargo(&host->trip.state, 4));
    leave(2);
    leave(3);
    run(1);
    assert(has_cargo(&host->trip.state, 4) && host->trip.credits[4] == 8);
    arrive(&crew[4], 0, -9);
    run(2.5f);
    assert(host->trip.state.stage == JOB_DONE && crew[4].book.badges == 9);

    // A late join invalidates a partial group hold. A silent member
    // still blocks check-in. Actual departure lets solo play resume.
    start(JOB_ASCENT);
    arrive(host, 12, 0);
    arrive(&crew[4], 12, 7);
    run(.65f);
    assert(host->trip.state.progress);
    join(2, 102);
    run(1.5f);
    assert(!host->trip.state.progress && active_trip(&host->trip.state));
    arrive(&crew[2], 12, -7);
    run(.65f);
    assert(host->trip.state.progress);
    crew[2].mute = true;
    run(1.5f);
    assert(!host->trip.state.progress && active_trip(&host->trip.state));
    leave(2);
    leave(4);
    run(1.2f);
    assert(host->trip.state.stage == JOB_DONE && host->book.badges == 27);
    for (int s = 2; s <= NET_PLAYERS; s++)
        assert(!host->trip.credits[s]);
}

int main(void) {
    world_init(room.seed, true);
    world_warm(0, -3600);
    for (hz = 15; hz <= 60; hz *= 2) {
        for (int count = 2; count <= NET_PLAYERS; count++) {
            join(1, room.id);
            for (int i = 2; i <= count; i++)
                join(i, 40 + i);
            supply(count);
            rescue(count);
            survey(count);
            photo(count);
            summit(count);
            reconnect(count);
            for (int i = 2; i <= count; i++)
                leave(i);
        }
        late_joins();
    }
    world_free();
    puts("2-4 players at 15/30/60 Hz, all jobs, loss, late joins, replacement and solo return passed");
}
