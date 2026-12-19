// Run on the host with libctru headers installed, without a radio:
// cc -std=c11 -Itests/mock -Isource -isystem "$DEVKITPRO/libctru/include" tests/test_uds.c source/net.c
// source/net_protocol.c -lm -o test_uds
#include <3ds.h>
#include "net_protocol.h"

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
    FULL,
    JOIN,
    STATUS,
    LOST,
    RX,
    DROP_ONE,
    TX,
    LEAVE_DURING_SEND
};

static const TrailRoom room = {98765, 12};
static const NetPose truck = {1,     2,      3,    1,      4,
                              false, -0.65f, 2.8f, -0.5f,  NET_TOW | NET_GAS | NET_LIGHTS,
                              13,    .75f,   1,    -2.15f, {-.205f, .265f, 0, -.093f}};

static void wheels(const NetPose *other) {
    assert(other->steer == truck.steer);
    assert(fabsf(other->spin - truck.spin) < .00005f);
    for (int i = 0; i < 4; ++i)
        assert(fabsf(other->spring[i] - truck.spring[i]) < .00101f);
}

static struct {
    enum Fault fault;
    bool initialized, bound, hosted, joined, paired, changed;
    unsigned pending, sends, pulls;
    u16 sender;
    u8 in[TRAIL_PACKET_SIZE], out[TRAIL_PACKET_SIZE];
    TrailRoom advertised;
} sim;

u64 svcGetSystemTick(void) {
    static u64 next;
    return ++next;
}

Result udsInit(size_t bytes, const char *name) {
    assert(!sim.initialized && bytes == 0x3000 && name && strlen(name) <= 10);
    if (sim.fault == INIT) return -1;
    sim.initialized = true;
    return 0;
}

void udsExit(void) {
    assert(sim.initialized && !sim.bound && !sim.hosted && !sim.joined);
    sim.initialized = false;
    sim.pending = sim.sends = sim.pulls = 0;
    sim.paired = sim.changed = false;
}

void udsGenerateDefaultNetworkStruct(udsNetworkStruct *n, u32 id, u8 version, u8 limit) {
    assert(sim.initialized && id && version == TRAIL_VERSION && limit == 2);
    *n = (udsNetworkStruct){.max_nodes = limit};
}

Result udsCreateNetwork(const udsNetworkStruct *n, const void *key, size_t bytes, udsBindContext *ctx,
                        u8 channel, u32 capacity) {
    assert(sim.initialized && !sim.bound && n->max_nodes == 2 && key && bytes > 0);
    assert(channel == 1 && capacity == UDS_DEFAULT_RECVBUFSIZE && ctx);
    if (sim.fault == CREATE) return -1;
    sim.bound = sim.hosted = true;
    return 0;
}

Result udsSetApplicationData(const void *data, size_t bytes) {
    assert(sim.hosted && trail_read_beacon(&sim.advertised, data, bytes));
    return sim.fault == ADVERTISE ? -1 : 0;
}

Result udsScanBeacons(void *buf, size_t size, udsNetworkScanInfo **results, size_t *count, u32 id,
                      u8 version, const u8 *mac, bool connected) {
    assert(sim.initialized && !sim.bound && buf && size >= 0x4000);
    assert(id && version == TRAIL_VERSION && !mac && !connected);
    if (sim.fault == SCAN) return -1;
    if (sim.fault == NO_ROOMS) return 0;
    // A bad beacon, a valid but full room and optionally a valid open room.
    *count = sim.fault == FULL ? 2 : 3;
    *results = calloc(*count, sizeof **results);
    assert(*results);
    for (size_t i = 0; i < *count; ++i) {
        udsNetworkStruct *n = &(*results)[i].network;
        n->max_nodes = 2;
        n->total_nodes = i == 1 ? 2 : 1;
        n->appdata_size = TRAIL_BEACON_SIZE;
        if (i) trail_beacon(n->appdata, room);
    }
    return 0;
}

Result udsConnectNetwork(const udsNetworkStruct *n, const void *key, size_t bytes, udsBindContext *ctx,
                         u16 source, udsConnectionType type, u8 channel, u32 capacity) {
    assert(sim.initialized && !sim.bound && n->total_nodes == 1 && key && bytes);
    assert(ctx && source == UDS_HOST_NETWORKNODEID && type == UDSCONTYPE_Client);
    assert(channel == 1 && capacity == UDS_DEFAULT_RECVBUFSIZE);
    if (sim.fault == JOIN) return -1;
    sim.bound = sim.joined = sim.paired = true;
    return 0;
}

Result udsDestroyNetwork(void) {
    assert(sim.bound && sim.hosted && !sim.joined);
    sim.hosted = false;
    return 0;
}

Result udsDisconnectNetwork(void) {
    assert(sim.bound && sim.joined && !sim.hosted);
    sim.joined = false;
    return 0;
}

Result udsUnbind(udsBindContext *ctx) {
    assert(ctx && sim.bound && !sim.hosted && !sim.joined);
    sim.bound = false;
    return 0;
}

Result udsGetConnectionStatus(udsConnectionStatus *s) {
    assert(sim.bound);
    if (sim.fault == STATUS) return -1;
    s->status = sim.fault == LOST ? 3u : (sim.hosted ? 6u : 9u);
    s->total_nodes = sim.paired ? 2 : 1;
    return 0;
}

bool udsWaitConnectionStatusEvent(bool next, bool wait) {
    assert(sim.bound && !next && !wait);
    bool changed = sim.changed;
    sim.changed = false;
    return changed;
}

Result udsPullPacket(const udsBindContext *ctx, void *dst, size_t cap, size_t *bytes, u16 *source) {
    assert(sim.bound && ctx && cap == UDS_DATAFRAME_MAXSIZE);
    // Like the SDK, touch the full word-aligned buffer even for short data.
    memset(dst, 0, (cap + 3) & ~(size_t)3);
    ++sim.pulls;
    if (sim.fault == RX) return -1;
    *bytes = 0;
    if (sim.pending) {
        --sim.pending;
        *source = sim.sender;
        *bytes = sizeof sim.in;
        memcpy(dst, sim.in, *bytes);
    }
    return 0;
}

Result udsSendTo(u16 dest, u8 channel, u8 flags, const void *src, size_t bytes) {
    assert(sim.bound && sim.paired && dest == UDS_BROADCAST_NETWORKNODEID);
    assert(channel == 1 && flags == UDS_SENDFLAG_Default && bytes == sizeof sim.out);
    ++sim.sends;
    memcpy(sim.out, src, bytes);
    if (sim.fault == LEAVE_DURING_SEND) {
        sim.paired = false;
        return -1;
    }
    if (sim.fault == DROP_ONE) return (Result)0xc86113f0u;
    return sim.fault == TX ? -1 : 0;
}

static void closed(void) {
    NetPose previous;
    assert(!net_active() && !net_is_host() && !net_remote(&previous));
    assert(!net_contact(&previous));
    assert(!sim.initialized && !sim.bound && !sim.hosted && !sim.joined);
    net_close(); // Repeated cleanup must be safe, including on partial failures.
}

static void startup_failures(void) {
    uint32_t seed = 7;
    assert(!net_join(NULL));
    for (enum Fault f = INIT; f <= JOIN; ++f) {
        sim.fault = f;
        if (f <= ADVERTISE)
            assert(!net_host(123));
        else
            assert(!net_join(&seed) && seed == 7);
        assert(strcmp(net_status(), "Solo") != 0);
        closed();
    }
    sim.fault = NONE;
}

static void host(void) {
    NetPose other;
    TrailLink guest;
    assert(net_host(123) && net_is_host() && sim.advertised.seed == 123);
    uint32_t seed = 0;
    assert(!net_host(999) && !net_join(&seed));
    net_tick(6.0f, &truck);
    assert(net_is_host() && !sim.sends && !net_remote(&other));

    trail_start(&guest, sim.advertised, 110);
    assert(trail_send(&guest, sim.in, &truck));
    sim.paired = sim.changed = true;
    sim.sender = 1; // Wrong source, even with a correct payload.
    sim.pending = 100;
    unsigned before = sim.pulls;
    net_tick(0.01f, &truck);
    assert(!net_remote(&other) && sim.pulls - before == 8);
    sim.pending = 1;
    sim.sender = 2;
    net_tick(0.1f, &truck);
    assert(net_remote(&other) && other.x == truck.x && sim.sends == 1);
    wheels(&other);
    assert(net_contact(&other) && other.warp == 13 && other.flags == truck.flags);
    wheels(&other);
    assert(!net_contact(NULL) && other.slide == truck.slide);
    assert(fabsf(other.pitch - truck.pitch) < 0.00005f && fabsf(other.roll - truck.roll) < 0.00005f);
    assert(trail_receive(&guest, sim.out, sizeof sim.out));

    sim.paired = false;
    sim.changed = true;
    sim.pending = 1;
    net_tick(0.01f, &truck);
    assert(net_is_host() && !net_remote(&other) && !net_contact(&other));
    sim.paired = sim.changed = true;
    sim.pending = 1; // Queued packet from departed guest.
    net_tick(0.01f, &truck);
    assert(!net_remote(&other));
    trail_start(&guest, sim.advertised, 111);
    NetPose staging = {.flags = NET_STAGING};
    assert(trail_send(&guest, sim.in, &staging));
    sim.pending = 1;
    net_tick(0.1f, &truck);
    assert(!net_remote(&other) && !net_contact(&other));
    assert(trail_receive(&guest, sim.out, sizeof sim.out));
    assert(trail_send(&guest, sim.in, &truck));
    sim.pending = 1;
    net_tick(0.1f, &truck);
    assert(net_remote(&other));
    sim.fault = LEAVE_DURING_SEND;
    net_tick(0.1f, &truck);
    assert(net_is_host() && !net_remote(&other) && !net_contact(&other));
    sim.fault = NONE;
    net_close();
    closed();
}

static void join(void) {
    uint32_t seed = 0;
    NetPose other;
    TrailLink server;
    assert(net_join(&seed) && seed == room.seed && net_active() && !net_is_host());
    net_tick(0.02f, &truck);
    assert(sim.sends == 1 && !net_remote(&other));
    trail_start(&server, room, 0);
    assert(trail_receive(&server, sim.out, sizeof sim.out));
    assert(trail_send(&server, sim.in, &truck));
    sim.pending = 1;
    sim.sender = UDS_HOST_NETWORKNODEID;
    net_tick(0.02f, &truck);
    assert(net_remote(&other) && other.z == truck.z && other.day == truck.day);
    assert(fabsf(other.pitch - truck.pitch) < 0.00005f && fabsf(other.roll - truck.roll) < 0.00005f);
    wheels(&other);
    assert(net_contact(&other) && other.flags == truck.flags && other.day == truck.day);
    wheels(&other);
    net_tick(.26f, &truck);
    assert(net_remote(&other) && other.flags == NET_LIGHTS && !net_contact(&other));
    wheels(&other);
    net_tick(1.6f, &truck);
    assert(net_active() && !net_remote(&other));
    net_tick(3.5f, &truck);
    closed();
    const enum Fault faults[] = {STATUS, LOST, RX, TX, DROP_ONE};
    for (size_t i = 0; i < sizeof faults / sizeof *faults; ++i) {
        assert(net_join(&seed));
        sim.fault = faults[i];
        net_tick(0.1f, &truck);
        if (sim.fault == DROP_ONE) {
            assert(net_active());
            sim.fault = NONE;
            net_tick(0.1f, &truck);
            assert(sim.sends == 2);
            net_close();
        }
        sim.fault = NONE;
        closed();
    }
}

int main(void) {
    startup_failures();
    host();
    join();
    puts("UDS transport simulation passed");
    return 0;
}
