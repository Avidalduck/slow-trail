// Nintendo 3DS local wireless transport. One UDS room, one other driver.
// https://github.com/devkitPro/libctru/blob/master/libctru/include/3ds/services/uds.h
#include "net_protocol.h"

#include <3ds.h>
#include <stdlib.h>

// Shared application identifiers for discovery, not private credentials.
static const uint32_t wlan_id = UINT32_C(0x534c5452);
static const char passphrase[] = "Slow Trail local drive v5";
enum { DATA_CHANNEL = 1, SCAN_SIZE = 0x4000, MAX_PULLS = 8, UDS_OFFLINE = 3 };
_Static_assert(TRAIL_PACKET_SIZE <= UDS_DATAFRAME_MAXSIZE, "Snapshot exceeds UDS frame");

static struct {
    bool initialized, bound, paired;
    udsBindContext bind;
    TrailLink link;
    float status_in;
} radio;
static const char *offline = "Solo";

bool net_active(void) {
    return radio.bound;
}
bool net_is_host(void) {
    return radio.bound && radio.link.host;
}

uint32_t net_partner_id(void) {
    return net_is_host() ? radio.link.guest : 0;
}

const char *net_status(void) {
    if (!radio.bound) return offline;
    if (radio.link.visible) return radio.link.host ? "Host + guest" : "With host";
    return radio.link.host ? "Hosting" : "Syncing";
}

bool net_remote(NetPose *out) {
    if (!radio.bound || !radio.link.visible || !out || (radio.link.shown.flags & NET_STAGING))
        return false;
    *out = radio.link.shown;
    return true;
}

bool net_contact(NetPose *out) {
    return radio.bound && radio.paired && trail_contact(&radio.link, out);
}

void net_close(void) {
    if (radio.bound) {
        if (radio.link.host)
            udsDestroyNetwork();
        else
            udsDisconnectNetwork();
        udsUnbind(&radio.bind);
    }
    if (radio.initialized) udsExit();
    radio.bound = radio.initialized = radio.paired = false;
    radio.status_in = 0.0f;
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

bool net_host(uint32_t seed) {
    if (!open_radio()) return false;
    udsNetworkStruct network;
    udsGenerateDefaultNetworkStruct(&network, wlan_id, TRAIL_VERSION, 2);
    Result r = udsCreateNetwork(&network, passphrase, sizeof passphrase, &radio.bind, DATA_CHANNEL,
                                UDS_DEFAULT_RECVBUFSIZE);
    if (R_FAILED(r)) return fail("Host failed");

    TrailRoom room = {seed, new_id()};
    trail_start(&radio.link, room, 0);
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
    Result r = udsScanBeacons(scratch, SCAN_SIZE, &results, &count, wlan_id, TRAIL_VERSION, NULL, false);
    free(scratch);

    const char *error = R_FAILED(r) ? "Scan failed" : "No host found";
    for (size_t i = 0; R_SUCCEEDED(r) && i < count; ++i) {
        const udsNetworkStruct *n = &results[i].network;
        TrailRoom room;
        if (n->max_nodes != 2 || !trail_read_beacon(&room, n->appdata, n->appdata_size)) continue;
        if (n->total_nodes >= 2) {
            error = "Room full";
            continue;
        }
        r = udsConnectNetwork(n, passphrase, sizeof passphrase, &radio.bind, UDS_HOST_NETWORKNODEID,
                              UDSCONTYPE_Client, DATA_CHANNEL, UDS_DEFAULT_RECVBUFSIZE);
        if (R_FAILED(r)) {
            error = "Join failed";
            break;
        }
        trail_start(&radio.link, room, new_id());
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
    radio.paired = status.total_nodes == 2;
    if (radio.link.host && !radio.paired) trail_guest_left(&radio.link);
    radio.status_in = 0.25f;
    return true;
}

void net_tick(float dt, const NetPose *local) {
    if (!radio.bound) return;
    uint32_t partner = net_partner_id();
    trail_step(&radio.link, dt);
    radio.status_in -= dt;
    if (radio.status_in <= 0.0f || udsWaitConnectionStatusEvent(false, false)) {
        if (!refresh_peers()) return;
    }

    // Drain old frames even when a guest has left. Keep a hard per-frame
    // limit. libctru rounds the IPC buffer up to a whole number of words.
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
        if (radio.paired && source == (radio.link.host ? 2 : UDS_HOST_NETWORKNODEID))
            trail_receive(&radio.link, rx, size);
    }
    if (trail_expired(&radio.link)) {
        fail("Host timed out");
        return;
    }

    // The local snapshot predates this receive loop. Let the game reclaim
    // the previous guest's cargo and reset their awards before replying.
    if (partner != net_partner_id() && local && (local->trip.awards || local->trip.actor == 2)) return;
    _Alignas(4) uint8_t tx[TRAIL_PACKET_SIZE];
    if (local && radio.paired && trail_send(&radio.link, tx, local)) {
        Result r =
            udsSendTo(UDS_BROADCAST_NETWORKNODEID, DATA_CHANNEL, UDS_SENDFLAG_Default, tx, sizeof tx);
        // UDS_CHECK_SENDTO_FATALERROR's nonfatal "frame dropped" result.
        if (R_FAILED(r) && (uint32_t)r != UINT32_C(0xc86113f0)) {
            if (radio.link.host && (!refresh_peers() || !radio.paired)) return;
            fail("Send failed");
        }
    }
}
