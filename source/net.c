// Nintendo 3DS local wireless transport. One host and up to three guests.
// https://github.com/devkitPro/libctru/blob/master/libctru/include/3ds/services/uds.h
#include "net_protocol.h"

#include <3ds.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

// Shared application identifiers for discovery, not private credentials.
static const uint32_t wlan_id = UINT32_C(0x534c5452);
static const char passphrase[] = "Slow Trail local drive v8";
enum { DATA_CHANNEL = 1, SCAN_SIZE = 0x4000, MAX_PULLS = 8, UDS_OFFLINE = 3 };
_Static_assert(TRAIL_FRAME_SIZE <= UDS_DATAFRAME_MAXSIZE && TRAIL_FRAME_SIZE % 4 == 0 &&
                   TRAIL_PACKET_SIZE % 4 == 0,
               "Invalid UDS snapshot size");

static struct {
    bool initialized, bound, host;
    udsBindContext bind;
    TrailRoom room;
    TrailGroup group;
    uint32_t nonce;
    unsigned connected;
    float status_in, waiting;
    char status[24];
} radio;
static const char *offline = "Solo";

bool net_active(void) {
    return radio.bound;
}
bool net_is_host(void) {
    return radio.bound && radio.host;
}
int net_slot(void) {
    return radio.group.self ? radio.group.self : 1;
}
uint32_t net_id(int slot) {
    if (!radio.bound || slot < 1 || slot > NET_PLAYERS) return 0;
    return radio.group.slot[slot].guest;
}
void net_pay(int slot, uint32_t total) {
    if (!net_is_host() || slot < 2 || !net_id(slot)) return;
    TrailGroup *g = &radio.group;
    if (g->pay[slot] != total) g->slot[1].send_in = 0;
    g->pay[slot] = total;
}
unsigned net_members(void) {
    unsigned mask = 1u << 1;
    for (int i = 2; i <= NET_PLAYERS; i++)
        if (net_id(i)) mask |= 1u << i;
    return mask;
}
const char *net_status(void) {
    if (!radio.bound) return offline;
    if (!radio.host && !radio.group.slot[1].visible) return "Syncing";
    snprintf(radio.status, sizeof radio.status, "P%d   %d/4", net_slot(),
             __builtin_popcount(net_members()));
    return radio.status;
}

bool net_remote(int slot, NetPose *out) {
    if (!out || !net_id(slot) || slot == net_slot()) return false;
    const TrailLink *p = &radio.group.slot[slot];
    if (!p->visible || p->shown.flags & NET_STAGING) return false;
    *out = p->shown;
    out->livery = p->livery;
    return true;
}
bool net_contact(int slot, NetPose *out) {
    if (!net_id(slot) || slot == net_slot() || !trail_contact(&radio.group.slot[slot], out))
        return false;
    if ((out->flags & NET_TOW) && (out->tow == slot || out->tow_id != net_id(out->tow))) {
        out->flags &= ~NET_TOW;
        out->tow = out->tow_id = out->tow_warp = 0;
    }
    return true;
}

void net_close(void) {
    if (radio.bound) {
        if (radio.host)
            udsDestroyNetwork();
        else
            udsDisconnectNetwork();
        udsUnbind(&radio.bind);
    }
    if (radio.initialized) udsExit();
    memset(&radio, 0, sizeof radio);
    offline = "Solo";
}

static bool fail(const char *reason) {
    net_close();
    offline = reason;
    return false;
}

static bool open_radio(void) {
    if (radio.bound) return false;
    // Use a game alias instead of advertising the console user's name.
    if (R_FAILED(udsInit(0x3000, "SlowTrail"))) return fail("Check wireless");
    radio.initialized = true;
    return true;
}

static uint32_t new_id(void) {
    // Distinguish new sessions even when two drivers use the same world.
    uint64_t tick = svcGetSystemTick();
    uint32_t id = (uint32_t)tick ^ (uint32_t)(tick >> 32);
    return id ? id : 1u;
}

/* The top two room ID bits travel in every checked header. They select
 * the host landscape without stealing any bits from old 32-bit seeds. */
int net_world(void) {
    return (int)(radio.room.id >> 30);
}
bool net_host(uint32_t seed, unsigned world) {
    if (world >= 3) return false;
    if (!open_radio()) return false;
    udsNetworkStruct network;
    udsGenerateDefaultNetworkStruct(&network, wlan_id, TRAIL_WORLD_VERSION, NET_PLAYERS);
    Result r = udsCreateNetwork(&network, passphrase, sizeof passphrase, &radio.bind, DATA_CHANNEL,
                                UDS_DEFAULT_RECVBUFSIZE);
    if (R_FAILED(r)) return fail("Host failed");

    uint32_t nonce = new_id() & 0x3fffffffu;
    TrailRoom room = {seed, (world << 30) | (nonce ? nonce : 1u)};
    radio.room = room;
    radio.host = true;
    trail_group_start(&radio.group, room, 1, room.id);
    radio.bound = true;
    _Alignas(4) uint8_t beacon[TRAIL_BEACON_SIZE];
    trail_beacon(beacon, room);
    if (R_FAILED(udsSetApplicationData(beacon, sizeof beacon))) return fail("Beacon failed");
    return true;
}

bool net_join(uint32_t *seed_out) {
    if (!seed_out || !open_radio()) return false;
    void *scratch = calloc(1, SCAN_SIZE);
    if (!scratch) return fail("Scan memory");
    udsNetworkScanInfo *results = NULL;
    size_t count = 0;
    Result r =
        udsScanBeacons(scratch, SCAN_SIZE, &results, &count, wlan_id, TRAIL_WORLD_VERSION, NULL, false);
    free(scratch);

    const char *error = R_FAILED(r) ? "Scan failed" : "No host found";
    for (size_t i = 0; R_SUCCEEDED(r) && i < count; ++i) {
        const udsNetworkStruct *n = &results[i].network;
        TrailRoom room;
        if (n->max_nodes != NET_PLAYERS || !trail_read_beacon(&room, n->appdata, n->appdata_size))
            continue;
        if ((room.id >> 30) >= 3) continue;
        if (n->total_nodes >= NET_PLAYERS) {
            error = "Room full";
            continue;
        }
        r = udsConnectNetwork(n, passphrase, sizeof passphrase, &radio.bind, UDS_HOST_NETWORKNODEID,
                              UDSCONTYPE_Client, DATA_CHANNEL, UDS_DEFAULT_RECVBUFSIZE);
        if (R_FAILED(r)) {
            error = "Join failed";
            break;
        }
        radio.room = room;
        radio.nonce = new_id();
        radio.bound = true;
        *seed_out = room.seed;
        break;
    }
    free(results);
    return radio.bound || fail(error);
}

static bool refresh_peers(void) {
    udsConnectionStatus status;
    if (R_FAILED(udsGetConnectionStatus(&status)) || status.status == UDS_OFFLINE)
        return fail("Link lost");
    // UDS reuses the lowest free node. Count alone cannot tell P2 and P4 apart.
    radio.connected = (unsigned)status.node_bitmask << 1;
    if (radio.host) {
        for (int i = 2; i <= NET_PLAYERS; ++i)
            if (!(radio.connected & (1u << i))) trail_group_leave(&radio.group, i);
    } else if (!radio.group.self && status.cur_NetworkNodeID >= 2 &&
               status.cur_NetworkNodeID <= NET_PLAYERS) {
        trail_group_start(&radio.group, radio.room, status.cur_NetworkNodeID, radio.nonce);
    }
    radio.status_in = 0.25f;
    return true;
}

void net_tick(float dt, const NetPose *local, const uint8_t *credits) {
    if (!radio.bound) return;
    TrailGroup *g = &radio.group;
    uint32_t previous[NET_PLAYERS + 1];
    for (int i = 2; i <= NET_PLAYERS; i++)
        previous[i] = net_id(i);
    radio.status_in -= dt;
    if (radio.status_in <= 0 || udsWaitConnectionStatusEvent(false, false))
        if (!refresh_peers()) return;
    if (!g->self) {
        radio.waiting += dt;
        if (radio.waiting >= 5) fail("Join timed out");
        return;
    }
    trail_group_step(g, dt);

    // Drain old frames even after a departure. Round IPC buffers to words.
    _Alignas(4) uint8_t rx[(UDS_DATAFRAME_MAXSIZE + 3u) & ~3u];
    for (unsigned i = 0; i < MAX_PULLS; ++i) {
        size_t size = 0;
        uint16_t source = 0;
        Result r = udsPullPacket(&radio.bind, rx, UDS_DATAFRAME_MAXSIZE, &size, &source);
        if (R_FAILED(r)) {
            fail("Receive failed");
            return;
        }
        if (!size) break;
        if (source > 0 && source <= NET_PLAYERS && (radio.connected & (1u << source)))
            trail_group_receive(g, source, rx, size);
    }
    if (!radio.host && trail_expired(&g->slot[1])) {
        fail("Host timed out");
        return;
    }
    if (!local || !(radio.connected & ~(1u << g->self))) return;
    if (radio.host) {
        unsigned guests = net_members() & ~(1u << 1);
        if (!guests) return;
        // The game's local pose and credits predate this receive loop.
        // Reclaim cargo or credit before publishing a replacement's first frame.
        for (int i = 2; i <= NET_PLAYERS; ++i)
            if (previous[i] != net_id(i) && (local->trip.actor == i || (credits && credits[i]))) return;
    }
    _Alignas(4) uint8_t tx[TRAIL_FRAME_SIZE];
    size_t bytes = trail_group_send(g, tx, local, credits);
    if (bytes) {
        uint16_t dest = radio.host ? UDS_BROADCAST_NETWORKNODEID : UDS_HOST_NETWORKNODEID;
        Result r = udsSendTo(dest, DATA_CHANNEL, UDS_SENDFLAG_Default, tx, bytes);
        // A dropped frame is recoverable. A racing leave should not end the room.
        if (R_FAILED(r) && (uint32_t)r != UINT32_C(0xc86113f0)) {
            unsigned before = radio.connected;
            if (radio.host && (!refresh_peers() || before != radio.connected)) return;
            fail("Send failed");
        } else if (R_SUCCEEDED(r) && trail_style_send(g, tx, local->livery)) {
            // Motion takes priority. Dropped finishes refresh on the next heartbeat.
            udsSendTo(dest, DATA_CHANNEL, UDS_SENDFLAG_Default, tx, TRAIL_STYLE_SIZE);
        }
    }
}
