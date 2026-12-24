// Run with make test and DEVKITPRO set. Use the real libctru declarations,
// transport and codec. Only the radio and clock are simulated.
#include "../source/net.c"
#include "rig.h"
#include "transfer.h"
#include "lamps.h"
#include "rewards.h"
#include "terrain.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum Fault {
    NONE,
    INIT,
    CREATE,
    ADVERTISE,
    SCAN,
    NO_ROOMS,
    OLD,
    FULL,
    JOIN,
    STATUS,
    LOST,
    RX,
    DROP_ONE,
    TX,
    LEAVE_DURING_SEND,
    SILENT,
    WAITING
};

enum { HOST = 1, LAST = 4, EXTRA = 5, SEED = 98765, QUEUE = 16 };

typedef struct {
    u16 source;
    size_t size;
    u8 data[(UDS_DATAFRAME_MAXSIZE + 3) & ~3];
} Frame;

typedef struct {
    // Each console owns a separate copy of the transport's static state.
    u8 transport[sizeof radio];
    const char *message;
    enum Fault fault;
    bool initialized, bound, connected, changed;
    unsigned pending, sends, pulls;
    Frame inbox[QUEUE], last;
} Console;

static Console consoles[EXTRA + 1];
static int current = HOST;
static Console *device = &consoles[HOST];
static udsNetworkStruct advertised;

static void use(int number) {
    if (number == current) return;
    memcpy(device->transport, &radio, sizeof radio);
    device->message = offline;
    current = number;
    device = &consoles[current];
    memcpy(&radio, device->transport, sizeof radio);
    offline = device->message ? device->message : "Solo";
}

static void membership(int slot, bool connected) {
    consoles[slot].connected = connected;
    for (int i = HOST; i <= LAST; ++i)
        consoles[i].changed = true;
}

static unsigned population(void) {
    unsigned count = 0;
    for (int i = HOST; i <= LAST; ++i)
        count += consoles[i].connected;
    return count;
}

static void enqueue(int slot, const Frame *frame) {
    Console *to = &consoles[slot];
    assert(to->bound && to->pending < QUEUE);
    to->inbox[to->pending++] = *frame;
}

u64 svcGetSystemTick(void) {
    static u64 tick = 100;
    return ++tick;
}

Result udsInit(size_t bytes, const char *name) {
    assert(!device->initialized && bytes == 0x3000 && name && strlen(name) <= 10);
    if (device->fault == INIT) return -1;
    device->initialized = true;
    return 0;
}

void udsExit(void) {
    assert(device->initialized && !device->bound && !device->connected);
    device->initialized = false;
    device->pending = device->sends = device->pulls = 0;
    device->changed = false;
}

void udsGenerateDefaultNetworkStruct(udsNetworkStruct *n, u32 id, u8 version, u8 limit) {
    assert(device->initialized && id && version == TRAIL_WORLD_VERSION && limit == LAST);
    *n = (udsNetworkStruct){.max_nodes = limit, .id8 = version, .wlancommID = id};
}

static void check_bind(const void *key, size_t bytes, udsBindContext *ctx, u8 channel, u32 capacity) {
    assert(device->initialized && !device->bound && ctx);
    assert(key && bytes == sizeof "Slow Trail local drive v8" &&
           !strcmp(key, "Slow Trail local drive v8"));
    assert(channel == 1 && capacity == UDS_DEFAULT_RECVBUFSIZE);
}

Result udsCreateNetwork(const udsNetworkStruct *n, const void *key, size_t bytes, udsBindContext *ctx,
                        u8 channel, u32 capacity) {
    check_bind(key, bytes, ctx, channel, capacity);
    assert(current == HOST && !population() && n->max_nodes == LAST);
    if (device->fault == CREATE) return -1;
    advertised = *n;
    device->bound = true;
    membership(current, true);
    return 0;
}

Result udsSetApplicationData(const void *data, size_t bytes) {
    TrailRoom room;
    assert(current == HOST && device->connected && trail_read_beacon(&room, data, bytes));
    assert(room.seed == SEED && room.id);
    advertised.appdata_size = bytes;
    memcpy(advertised.appdata, data, bytes);
    return device->fault == ADVERTISE ? -1 : 0;
}

Result udsScanBeacons(void *buf, size_t size, udsNetworkScanInfo **results, size_t *count, u32 id,
                      u8 version, const u8 *mac, bool connected) {
    assert(device->initialized && !device->bound && buf && size >= 0x4000);
    assert(id == advertised.wlancommID && version == TRAIL_WORLD_VERSION && !mac && !connected);
    if (device->fault == SCAN) return -1;
    if (device->fault == NO_ROOMS || !consoles[HOST].connected) return 0;

    // A damaged beacon, a valid v5 beacon, an incompatible player limit and
    // a full room precede the actual network. None may be selected.
    static const u8 old[] = {83, 84, 82, 5, 205, 129, 1, 0, 12, 0, 0, 0, 178, 44, 105, 65};
    *count = device->fault == OLD ? 3 : device->fault == FULL ? 4 : 5;
    *results = calloc(*count, sizeof **results);
    assert(*results);
    for (size_t i = 0; i < *count; ++i) {
        udsNetworkStruct *n = &(*results)[i].network;
        *n = advertised;
        n->total_nodes = 1;
        if (i == 0) n->appdata[0] ^= 1;
        if (i == 1) memcpy(n->appdata, old, sizeof old);
        if (i == 2) n->max_nodes = 2;
        if (i == 3) n->total_nodes = LAST;
        if (i == 4) n->total_nodes = population();
    }
    return 0;
}

Result udsConnectNetwork(const udsNetworkStruct *n, const void *key, size_t bytes, udsBindContext *ctx,
                         u16 source, udsConnectionType type, u8 channel, u32 capacity) {
    check_bind(key, bytes, ctx, channel, capacity);
    assert(source == UDS_HOST_NETWORKNODEID && type == UDSCONTYPE_Client);
    assert(n->total_nodes == population() && n->total_nodes < LAST && n->max_nodes == LAST);
    assert(!memcmp(n->appdata, advertised.appdata, advertised.appdata_size));
    if (device->fault == JOIN) return -1;
    // UDS assigns the lowest free node ID and leaves other IDs unchanged.
    int first = 2;
    while (consoles[first].connected)
        ++first;
    assert(current == first);
    device->bound = true;
    membership(current, true);
    return 0;
}

Result udsDestroyNetwork(void) {
    assert(device->bound && device->connected && current == HOST);
    membership(current, false);
    return 0;
}

Result udsDisconnectNetwork(void) {
    assert(device->bound && current != HOST);
    membership(current, false);
    return 0;
}

Result udsUnbind(udsBindContext *ctx) {
    assert(ctx && device->bound && !device->connected);
    device->bound = false;
    return 0;
}

Result udsGetConnectionStatus(udsConnectionStatus *s) {
    assert(device->bound);
    if (device->fault == STATUS) return -1;
    *s = (udsConnectionStatus){.status = 3};
    if (device->fault == LOST || !device->connected || !consoles[HOST].connected) return 0;
    s->status = current == HOST ? 6 : 9;
    s->cur_NetworkNodeID = device->fault == WAITING ? 0 : current;
    s->total_nodes = population();
    s->max_nodes = LAST;
    for (int i = HOST; i <= LAST; ++i)
        if (consoles[i].connected) s->node_bitmask |= 1u << (i - 1);
    return 0;
}

bool udsWaitConnectionStatusEvent(bool next, bool wait) {
    assert(device->bound && !next && !wait);
    bool changed = device->changed;
    device->changed = false;
    return changed;
}

Result udsPullPacket(const udsBindContext *ctx, void *dst, size_t cap, size_t *bytes, u16 *source) {
    assert(device->bound && ctx && cap == UDS_DATAFRAME_MAXSIZE && !((uintptr_t)dst & 3));
    // Like libctru, touch the entire word-rounded IPC buffer for short data.
    memset(dst, 0, (cap + 3) & ~(size_t)3);
    ++device->pulls;
    if (device->fault == RX) return -1;
    *bytes = *source = 0;
    if (device->pending) {
        Frame *f = device->inbox;
        assert(f->size <= cap);
        *bytes = f->size;
        *source = f->source;
        memcpy(dst, f->data, *bytes);
        --device->pending;
        memmove(f, f + 1, device->pending * sizeof *f);
    }
    return 0;
}

Result udsSendTo(u16 dest, u8 channel, u8 flags, const void *src, size_t bytes) {
    assert(device->connected && device->bound && channel == 1 && flags == UDS_SENDFLAG_Default);
    assert(!((uintptr_t)src & 3) && bytes <= UDS_DATAFRAME_MAXSIZE);
    if (current == HOST) {
        assert(population() > 1 && dest == UDS_BROADCAST_NETWORKNODEID &&
               (bytes == TRAIL_FRAME_SIZE || bytes == TRAIL_STYLE_SIZE));
    } else {
        assert(dest == UDS_HOST_NETWORKNODEID &&
               (bytes == TRAIL_PACKET_SIZE || bytes == TRAIL_STYLE_SIZE));
    }
    ++device->sends;
    device->last.source = current;
    device->last.size = bytes;
    memcpy(device->last.data, src, (bytes + 3) & ~(size_t)3);
    if (device->fault == LEAVE_DURING_SEND) {
        assert(current == HOST && consoles[2].connected);
        membership(2, false);
        return -1;
    }
    if (device->fault == DROP_ONE) return (Result)0xc86113f0u;
    if (device->fault == TX) return -1;
    if (device->fault == SILENT) return 0;
    if (current == HOST) {
        for (int i = 2; i <= LAST; ++i)
            if (consoles[i].connected) enqueue(i, &device->last);
    } else {
        enqueue(HOST, &device->last);
    }
    return 0;
}

static const NetPose truck = {
    .x = 1,
    .y = 2,
    .z = 3,
    .yaw = 1,
    .speed = 4,
    .pitch = -0.65f,
    .roll = 2.8f,
    .slide = -0.5f,
    .flags = NET_GAS | NET_LIGHTS,
    .warp = 13,
    .day = .75f,
    .steer = 1,
    .spin = -2.15f,
    .spring = {-.205f, .265f, 0, -.093f},
    .rig = RIG_SCOUT,
    .kit = KIT_LIFT | KIT_TYRES,
    .locks = 2,
    .phase = {1.24f, -2.8f, .124f, 2.7f},
    .trip = {.region = 3000, .serial = 17, .job = JOB_RESCUE, .stage = 1, .actions = ACTION_PULL}};
static const NetPose staging = {.flags = NET_STAGING};
static NetPose local[LAST + 1];
static uint8_t credits[LAST + 1];

static void wheels(const NetPose *other) {
    assert(other->steer == truck.steer);
    assert(fabsf(other->spin - truck.spin) < .00005f);
    assert(other->rig == truck.rig && other->kit == truck.kit && other->locks == truck.locks);
    assert(fabsf(other->pitch - truck.pitch) < .00005f && fabsf(other->roll - truck.roll) < .00005f);
    for (int i = 0; i < 4; ++i) {
        assert(fabsf(other->spring[i] - truck.spring[i]) < .00101f);
        assert(fabsf(other->phase[i] - truck.phase[i]) < .000051f);
    }
}

static void hidden(int slot) {
    NetPose other;
    assert(!net_remote(slot, &other) && !net_contact(slot, &other));
}

static void closed(void) {
    assert(!net_active() && !net_is_host() && net_slot() == 1);
    assert(!device->initialized && !device->bound && !device->connected);
    for (int i = HOST; i <= LAST; ++i) {
        assert(!net_id(i));
        hidden(i);
    }
    net_close(); // Repeated cleanup must be safe, including on partial failures.
}

static void finish(void) {
    for (int i = EXTRA; i >= HOST; --i) {
        use(i);
        net_close();
        closed();
        device->fault = NONE;
    }
}

static unsigned climate;
static void host_room(void) {
    use(HOST);
    climate = (climate + 1) % 3;
    assert(!net_host(SEED, 3));
    assert(net_host(SEED, climate) && net_world() == (int)climate && net_is_host() &&
           net_slot() == HOST);
    uint32_t seed = 7;
    assert(!net_host(999, 0) && !net_join(&seed) && seed == 7);
    memset(credits, 0, sizeof credits);
    for (int i = HOST; i <= LAST; ++i) {
        local[i] = truck;
        local[i].x += 10 * i;
        local[i].warp += i;
    }
    net_tick(6.0f, &local[HOST], credits);
    assert(net_is_host() && !device->sends);
    hidden(2);
}

static void join_room(int slot) {
    use(slot);
    uint32_t seed = 0;
    assert(net_join(&seed) && net_world() == (int)climate && seed == SEED && net_active() &&
           !net_is_host());
    hidden(HOST);
}

static void tick(int slot, float dt) {
    use(slot);
    net_tick(dt, &local[slot], slot == HOST ? credits : NULL);
    assert(net_active() && net_slot() == slot);
}

// Run all connected game loops. Guests only communicate through the host.
static void drive(int frames, float dt) {
    for (int frame = 0; frame < frames; ++frame) {
        for (int i = LAST; i > HOST; --i)
            if (consoles[i].connected) tick(i, dt);
        tick(HOST, dt);
    }
}

static void startup_failures(void) {
    uint32_t seed = 7;
    assert(!net_join(NULL));
    for (enum Fault f = INIT; f <= ADVERTISE; ++f) {
        device->fault = f;
        assert(!net_host(SEED, 0) && strcmp(net_status(), "Solo"));
        closed();
    }
    device->fault = NONE;
    host_room();
    use(2);
    for (enum Fault f = SCAN; f <= JOIN; ++f) {
        device->fault = f;
        assert(!net_join(&seed) && seed == 7 && strcmp(net_status(), "Solo"));
        if (f == FULL) assert(!strcmp(net_status(), "Room full"));
        closed();
    }
    finish();
}

static void two_drivers(void) {
    host_room();
    join_room(2);
    net_tick(.02f, &staging, NULL);
    assert(net_slot() == 2 && device->sends == 1);
    uint32_t guest = net_id(2);
    Frame valid = device->last;
    assert(guest && consoles[HOST].pending == 1);

    // A valid packet arriving under a bogus source ID must not claim a slot.
    // Leave the good packet queued beyond this tick's fixed receive budget.
    use(HOST);
    device->pending = 0;
    Frame bad = valid;
    const u16 wrong[] = {0, 1, 3, 4, 5, 16, 32, UDS_BROADCAST_NETWORKNODEID};
    for (unsigned i = 0; i < sizeof wrong / sizeof *wrong; ++i) {
        bad.source = wrong[i];
        enqueue(HOST, &bad);
    }
    enqueue(HOST, &valid);
    unsigned before = device->pulls;
    tick(HOST, .01f);
    assert(device->pulls - before == 8 && !net_id(2) && !net_id(3) && !net_id(4));
    tick(HOST, .1f);
    assert(net_id(2) == guest && device->sends == 1);
    hidden(2); // Staging guests receive the host pose before their vehicle spawns.

    tick(2, .1f);
    NetPose other;
    assert(net_remote(HOST, &other) && other.x == local[HOST].x && other.day == truck.day);
    assert(other.trip.serial == 17 && !other.trip.awards && other.trip.actions == ACTION_PULL);
    wheels(&other);
    assert(net_contact(HOST, &other) && other.z == truck.z && other.flags == truck.flags);
    wheels(&other);
    credits[2] = 1;
    tick(HOST, .1f);
    assert(net_remote(2, &other) && other.x == local[2].x && other.trip.actions == ACTION_PULL);
    assert(net_contact(2, &other) && other.warp == local[2].warp && other.slide == truck.slide);
    assert(!net_contact(2, NULL) && !net_remote(2, NULL));
    wheels(&other);

    // Stale markers freeze before fading. A replay cannot refresh the clock.
    Frame replay = device->last;
    tick(2, .1f);
    assert(net_remote(HOST, &other) && other.trip.awards == 1);
    enqueue(2, &replay);
    tick(2, .26f);
    assert(net_remote(HOST, &other) && other.flags == NET_LIGHTS && !net_contact(HOST, &other));
    assert(other.trip.awards == 1 && !other.trip.actions);
    tick(2, 1.6f);
    hidden(HOST);
    enqueue(2, &replay);
    net_tick(3.5f, &truck, NULL);
    closed();
    tick(HOST, .1f);
    assert(net_is_host() && !net_id(2));
    finish();
}

static void transport_faults(void) {
    host_room();
    const enum Fault faults[] = {STATUS, LOST, RX, TX, DROP_ONE};
    for (unsigned i = 0; i < sizeof faults / sizeof *faults; ++i) {
        join_room(2);
        device->fault = faults[i];
        net_tick(.1f, &truck, NULL);
        if (faults[i] == DROP_ONE) {
            assert(net_active() && !consoles[HOST].pending);
            device->fault = NONE;
            tick(2, .1f);
            assert(device->sends == 2);
            net_close();
        }
        closed();
        device->fault = NONE;
    }
    join_room(2);
    device->fault = WAITING;
    net_tick(4.f, &staging, NULL);
    assert(net_active() && !device->sends);
    net_tick(1.1f, &staging, NULL);
    closed();
    device->fault = NONE;
    join_room(2);
    device->fault = WAITING;
    net_tick(.2f, &staging, NULL);
    assert(net_active() && !device->sends);
    device->fault = NONE;
    tick(2, .3f);
    assert(device->sends == 1);
    finish();
}

// Check identity, physics and display from *each* driver's point of view.
static void check_room(unsigned mask) {
    uint32_t ids[LAST + 1] = {0};
    use(HOST);
    for (int i = HOST; i <= LAST; ++i)
        ids[i] = net_id(i);
    for (int viewer = HOST; viewer <= LAST; ++viewer) {
        if (!(mask & (1u << viewer))) continue;
        use(viewer);
        assert(net_active() && net_slot() == viewer && net_members() == mask);
        hidden(0);
        hidden(-1);
        hidden(EXTRA);
        for (int slot = HOST; slot <= LAST; ++slot) {
            bool present = (mask & (1u << slot)) != 0;
            assert(net_id(slot) == ids[slot] && !!ids[slot] == present);
            if (!present || slot == viewer || (local[slot].flags & NET_STAGING)) {
                hidden(slot);
                continue;
            }
            NetPose p;
            assert(net_remote(slot, &p) && p.id == ids[slot] && p.id != ids[viewer]);
            assert(p.x == local[slot].x && p.warp == local[slot].warp);
            assert(p.flags == local[slot].flags && p.trip.serial == truck.trip.serial);
            assert(p.parts == local[slot].parts && p.brake == local[slot].brake);
            if (slot == HOST) {
                assert(p.trip.actor == local[HOST].trip.actor && p.trip.awards == credits[viewer]);
                assert(p.day == local[HOST].day);
            }
            assert(net_contact(slot, &p) && p.id == ids[slot] && p.warp == local[slot].warp);
            assert(p.flags == local[slot].flags);
            if (p.flags & NET_TOW) {
                assert(p.tow == local[slot].tow && p.tow_id == ids[p.tow]);
                assert(p.tow_warp == local[p.tow].warp);
            }
        }
    }
}

enum { ALL = (1 << (LAST + 1)) - 2 };

static void four_drivers(void) {
    host_room();
    for (int i = 2; i <= LAST; ++i)
        join_room(i);
    use(EXTRA);
    uint32_t seed = 7;
    assert(!net_join(&seed) && seed == 7 && !strcmp(net_status(), "Room full"));
    closed();

    // The first uplinks arrive in a different order than UDS assigned IDs.
    NetPose third = local[3];
    local[3] = staging;
    local[4].parts = PART_LIGHT | PART_PAINT | PART_SNORKEL;
    local[4].brake = true;
    tick(4, .1f);
    tick(2, .1f);
    tick(3, .1f);
    tick(HOST, .1f);
    assert(device->sends == 1);
    drive(2, .1f);
    check_room(ALL);

    local[3] = third;
    local[HOST].trip.actor = 4;
    credits[2] = 1;
    credits[3] = 2;
    credits[4] = 4;
    local[2].flags |= NET_TOW;
    local[2].tow = 4;
    local[2].tow_id = net_id(4);
    local[2].tow_warp = local[4].warp;
    drive(3, .1f);
    check_room(ALL);
}

static void paints_and_headlights(void) {
    four_drivers();
    for (int i = 1; i <= LAST; i++)
        local[i].livery = 1u << (i - 1);
    local[4].livery |= 1u << ALL_TRADES | 1u << NATURALIST;
    for (int mask = 0; mask < 16; ++mask) {
        for (int i = 1; i <= LAST; i++) {
            local[i].flags &= ~NET_LIGHTS;
            if (mask & (1 << (i - 1))) local[i].flags |= NET_LIGHTS;
        }
        drive(mask ? 4 : 21, .1f);
        for (int viewer = 1; viewer <= LAST; viewer++) {
            use(viewer);
            NetPose received[LAST + 1];
            const NetPose *shown[LAST + 1] = {0};
            for (int i = 1; i <= LAST; i++) {
                if (i == viewer) continue;
                assert(net_remote(i, &received[i]));
                assert(received[i].livery == local[i].livery);
                assert(received[i].flags == local[i].flags);
                shown[i] = &received[i];
            }
            Truck self = {.x = local[viewer].x, .lights = !!(local[viewer].flags & NET_LIGHTS)};
            Beam lights[NET_PLAYERS];
            int count = convoy_beams(lights, &self, shown, 1024, -1024);
            assert(count == __builtin_popcount(mask));
            unsigned drivers = 0;
            for (int j = 0; j < count; j++) {
                int i = (int)(lights[j].x + 1024) / 10;
                assert(i >= 1 && i <= LAST);
                drivers |= 1u << (i - 1);
            }
            assert(drivers == (unsigned)mask);
        }
    }

    // Old styles cannot recolor a replacement driver or refresh a stale pose.
    use(HOST);
    uint8_t packet[TRAIL_STYLE_SIZE];
    TrailGroup guest = radio.group;
    guest.self = 2;
    guest.style_in = 0;
    assert(trail_style_send(&guest, packet, 1u << FOLKLORE));
    TrailGroup isolated = radio.group;
    float age = isolated.slot[2].age;
    assert(trail_group_receive(&isolated, 2, packet, sizeof packet));
    assert(isolated.slot[2].livery == (1u << FOLKLORE) && isolated.slot[2].age == age);
    assert(!trail_group_receive(&isolated, 3, packet, sizeof packet));
    packet[17] ^= 1;
    assert(!trail_group_receive(&isolated, 2, packet, sizeof packet));
    packet[17] ^= 1;
    trail_group_leave(&isolated, 2);
    assert(!isolated.slot[2].livery);
    isolated.slot[2].guest = guest.slot[2].guest + 1;
    isolated.slot[2].visible = true;
    assert(!trail_group_receive(&isolated, 2, packet, sizeof packet));
    guest.style_in = 0;
    assert(trail_style_send(&guest, packet, PAINTS));
    assert(!trail_group_receive(&radio.group, 2, packet, sizeof packet));
    trail_group_step(&isolated, 3.3f);
    assert(!isolated.slot[3].livery);

    for (int i = 1; i <= LAST; i++)
        local[i].livery = 0;
    drive(24, .1f);
    for (int i = 1; i <= LAST; i++) {
        use(i);
        NetPose p;
        for (int j = 1; j <= LAST; j++)
            if (i != j) assert(net_remote(j, &p) && !p.livery);
    }
    finish();
    puts("16 headlight combinations from all four seats, shared finishes, removal and stale styles "
         "passed");
}

static void damaged_broadcast(void) {
    four_drivers();
    tick(2, .1f);
    Frame replay = consoles[HOST].last;
    local[HOST].day = .25f;
    local[4].x += 50;
    tick(4, .1f);
    tick(HOST, .1f);
    Frame fresh = device->last;
    use(2);
    assert(device->pending == 1);
    device->pending = 0;
    Frame bad = fresh;
    bad.source = 3;
    enqueue(2, &bad);
    bad = fresh;
    --bad.size;
    enqueue(2, &bad);
    bad = fresh;
    bad.data[3 * TRAIL_PACKET_SIZE + 20] ^= 1; // A single damaged bit in P4's position.
    enqueue(2, &bad);
    tick(2, .01f);
    NetPose p;
    assert(net_remote(HOST, &p) && p.day == truck.day);
    assert(net_remote(4, &p) && p.x != local[4].x);
    // A damaged frame must not consume its sequence number, and the old
    // broadcast arriving last must not rewind a single slot.
    enqueue(2, &fresh);
    enqueue(2, &replay);
    tick(2, .01f);
    assert(net_remote(HOST, &p) && p.day == local[HOST].day);
    assert(net_remote(4, &p) && p.x == local[4].x);
    finish();
}

static void sustained_drive(bool extended) {
    four_drivers();
    // Independent 30, 20, 24 and 60 Hz game loops. Each radio loses every
    // thirteenth send. Run test_uds --long to wrap each 16-bit sequence twice.
    const int seconds = extended ? 150 * 60 : 60;
    const int period[] = {0, 4, 6, 5, 2};
    unsigned start[LAST + 1], heard = 0;
    for (int i = HOST; i <= LAST; ++i)
        start[i] = consoles[i].sends;
    for (int t = 1; t <= 120 * seconds; ++t) {
        for (int i = HOST; i <= LAST; ++i) {
            if (t % period[i]) continue;
            float dt = period[i] / 120.f;
            local[i].x += 4 * dt;
            local[i].ping = i == 3 && t == 1200;
            consoles[i].fault = consoles[i].sends % 13 == (unsigned)i ? DROP_ONE : NONE;
            tick(i, dt);
            assert(net_members() == ALL);
            for (int slot = HOST; slot <= LAST; ++slot) {
                if (slot == i) continue;
                NetPose p;
                assert(net_remote(slot, &p) && fabsf(p.x - local[slot].x) < 2.f);
                if (slot == 3 && p.ping) heard |= 1u << i;
                if (t > 1400) assert(!p.ping);
            }
        }
    }
    assert(heard == (ALL & ~(1u << 3)));
    for (int i = HOST; i <= LAST; ++i) {
        int sent = consoles[i].sends - start[i];
        assert(abs(sent - 15 * seconds) <= (extended ? 3 : 1));
    }
    finish();
}

static void loss_and_recovery(void) {
    four_drivers();
    use(HOST);
    uint32_t guest = net_id(3);
    consoles[3].fault = SILENT;
    drive(4, .1f);
    // The host still transmits regularly. Repeatedly bundling slot 3's last
    // packet must not keep that guest in collisions or repeat their action.
    for (int i = HOST; i <= LAST; ++i) {
        if (i == 3) continue;
        use(i);
        NetPose p;
        assert(net_remote(3, &p) && !net_contact(3, &p));
        assert(!p.trip.actions && p.flags == NET_LIGHTS);
        assert(net_contact(i == HOST ? 4 : HOST, &p));
    }
    drive(14, .1f);
    for (int i = HOST; i <= LAST; ++i) {
        use(i);
        hidden(3);
        assert(net_id(3) == guest);
    }
    consoles[3].fault = NONE;
    drive(3, .1f);
    check_room(ALL);

    // A busy send queue may drop a frame in either direction. The next
    // intact host frame carries both trip changes and all per-slot awards.
    consoles[HOST].fault = consoles[2].fault = DROP_ONE;
    credits[4] |= 8;
    local[HOST].day = .125f;
    drive(1, .1f);
    consoles[HOST].fault = consoles[2].fault = NONE;
    drive(3, .1f);
    check_room(ALL);
    finish();
}

static void sparse_rejoin(void) {
    four_drivers();
    uint32_t departed = net_id(3);
    Frame old_reply = consoles[HOST].last;
    tick(3, .1f);
    Frame late = device->last;
    net_close(); // The final uplink is still queued at the host.
    closed();

    use(HOST);
    unsigned before = device->sends;
    local[HOST].trip.actor = 3;
    tick(HOST, .1f);
    assert(!net_id(3) && device->sends == before);
    hidden(3);
    credits[3] = local[HOST].trip.actor = 0;
    drive(3, .1f);
    check_room(ALL & ~(1u << 3));

    join_room(3);
    enqueue(3, &old_reply);
    net_tick(.1f, &staging, NULL);
    hidden(HOST);
    uint32_t next = net_id(3);
    assert(next && next != departed);
    Frame fresh = device->last;
    use(HOST);
    assert(device->pending == 1);
    device->pending = 0;
    enqueue(HOST, &late);
    tick(HOST, .1f);
    assert(!net_id(3)); // Node 3 is in the UDS mask again, but the old nonce is retired.
    enqueue(HOST, &fresh);
    tick(HOST, .1f);
    hidden(3);
    assert(net_id(3) == next);
    local[3].x = 220;
    drive(3, .1f);
    check_room(ALL);
    finish();
}

static void fast_rejoin(void) {
    four_drivers();
    uint32_t departed = net_id(3);
    consoles[3].fault = SILENT;
    tick(3, .1f);
    Frame late = device->last;
    device->fault = NONE;
    net_close();
    join_room(3);
    net_tick(.1f, &staging, NULL);
    uint32_t next = net_id(3);
    assert(next && next != departed);

    // Leave and rejoin between polls. The UDS mask and count are unchanged.
    // The current game tick still attributes cargo and rewards to old P3.
    use(HOST);
    unsigned before = device->sends;
    local[HOST].trip.actor = 3;
    tick(HOST, 1.6f);
    assert(net_id(3) == next && device->sends == before);
    hidden(3);
    credits[3] = local[HOST].trip.actor = 0;
    tick(HOST, .01f);
    tick(3, .1f);
    NetPose p;
    assert(net_remote(HOST, &p) && !p.trip.awards && !p.trip.actor);
    drive(3, .1f);
    check_room(ALL);

    // Even a higher sequence number cannot resurrect the departed session.
    enqueue(HOST, &late);
    tick(HOST, 1.6f);
    assert(net_id(3) == next);
    hidden(3);
    finish();
}

static void racing_leave(void) {
    four_drivers();
    consoles[HOST].fault = LEAVE_DURING_SEND;
    tick(HOST, .1f);
    assert(net_is_host() && !net_id(2));
    device->fault = NONE;
    credits[2] = 0;
    use(2);
    net_tick(.1f, &truck, NULL);
    closed();
    drive(3, .1f);
    check_room(ALL & ~(1u << 2));

    // Check both a status event and the fallback poll after a missed event.
    use(HOST);
    net_close();
    consoles[4].changed = false;
    for (int i = 3; i <= LAST; ++i) {
        use(i);
        net_tick(i == 4 ? .26f : .1f, &truck, NULL);
        closed();
    }
    finish();
}

static void tow_rejoin(void) {
    four_drivers();
    use(4);
    net_close();
    credits[4] = local[HOST].trip.actor = 0;
    drive(2, .1f);
    join_room(4);
    drive(3, .1f);

    // P2's stale hitch request names the same slot and warp count as the
    // replacement. No console may apply the old driver's tow to the new one.
    for (int i = HOST; i <= LAST; ++i) {
        if (i == 2) continue;
        use(i);
        assert(net_id(4) && net_id(4) != local[2].tow_id);
        NetPose p;
        assert(net_contact(2, &p) && !(p.flags & NET_TOW) && !p.tow && !p.tow_id);
    }
    local[2].tow_id = net_id(4);
    drive(3, .1f);
    check_room(ALL);

    // Reaching two players again need not mean the surviving guest is P2.
    for (int i = 2; i <= 3; ++i) {
        use(i);
        net_close();
        credits[i] = 0;
    }
    drive(3, .1f);
    check_room((1u << HOST) | (1u << 4));
    finish();
}

// Two pairs use the same real transport concurrently, including a
// guest-to-guest handoff with only one litre of space left in P4.
static void fuel_stop(void) {
    host_room();
    for (int i = 2; i <= LAST; ++i)
        join_room(i);
    for (int i = HOST; i <= LAST; ++i)
        local[i] = (NetPose){.x = i * 2,
                             .flags = i <= 2 ? NET_FIXED : 0,
                             .rig = RIG_RALLY,
                             .cans = i <= 2 ? 1000 : 0,
                             .can_count = i <= 2,
                             .fuel = i == 4 ? 3900 : 0};
    drive(15, .05f);
    Transfer state[LAST + 1] = {0};
    int sent = 0, received = 0;
    for (int n = 0; n < 80; n++) {
        for (int i = LAST; i >= HOST; i--) {
            use(i);
            NetPose seen[LAST + 1];
            const NetPose *nearby[LAST + 1] = {0};
            for (int j = HOST; j <= LAST; j++)
                if (net_contact(j, &seen[j])) nearby[j] = &seen[j];
            local[i].id = net_id(i);
            if (!n && i <= 2) assert(transfer_start(&state[i], &local[i], i, i + 2, nearby[i + 2]));
            if (n == 1 && i == HOST) {
                device->fault = DROP_ONE;
                for (int j = 2; j <= LAST; j++)
                    net_pay(j, j * 100);
            }
            TransferEvent event = transfer_step(&state[i], .05f, &local[i], i, nearby);
            if (event.kind == TRANSFER_SENT) {
                assert(i <= 2 && event.peer == i + 2);
                sent++;
            } else if (event.kind == TRANSFER_RECEIVED) {
                assert(i > 2 && event.peer == i - 2);
                local[i].source = event.peer;
                local[i].pour = 150;
                received++;
            } else
                assert(event.kind == TRANSFER_NONE);
            tick(i, .05f);
            if (n == 1 && i == HOST) device->fault = NONE;
        }
    }
    assert(sent == 2 && received == 2 && local[1].cans == 0 && local[2].cans == 900);
    assert(local[3].fuel == 1000 && local[4].fuel == 4000);
    for (int i = HOST; i <= LAST; i++) {
        assert(!transfer_busy(&state[i]));
        use(i);
        NetPose p;
        for (int j = 3; j <= 4; j++)
            if (i != j) {
                assert(net_remote(j, &p) && p.pour == 150 && p.source == j - 2);
                assert(p.fuel == local[j].fuel && p.rig == RIG_RALLY);
            }
        if (i != HOST) assert(net_contact(HOST, &p) && p.pay == (unsigned)i * 100);
    }
    finish();
    puts("Simultaneous P1 to P3 and P2 to P4 pours, partial tank and separate payments passed");
}

int main(int argc, char **argv) {
    bool extended = argc == 2 && !strcmp(argv[1], "--long");
    if (argc != 1 && !extended) {
        fputs("Usage: test_uds [--long]\n", stderr);
        return 2;
    }
    startup_failures();
    two_drivers();
    transport_faults();
    paints_and_headlights();
    damaged_broadcast();
    sustained_drive(extended);
    loss_and_recovery();
    sparse_rejoin();
    fast_rejoin();
    racing_leave();
    tow_rejoin();
    fuel_stop();
    if (extended) puts("150 simulated minutes with two sequence wraps per console passed");
    puts("Four-console UDS relay, expiry, queue loss, sparse slots and rejoining passed");
    return 0;
}
