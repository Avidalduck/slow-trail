#pragma once

#include "net.h"
#include <stddef.h>

enum {
    TRAIL_VERSION = 7,
    TRAIL_WORLD_VERSION = 12, /* UDS discovery must also exclude older convoy builds. */
    TRAIL_BEACON_SIZE = 16,
    TRAIL_PACKET_SIZE = 116,
    TRAIL_STYLE_SIZE = 12 + NET_PLAYERS * 6 + 4,
    TRAIL_FRAME_SIZE = NET_PLAYERS * TRAIL_PACKET_SIZE + 12 + (NET_PLAYERS - 1) * 4
};

typedef struct {
    uint32_t seed, id;
} TrailRoom;

typedef struct {
    TrailRoom room;
    uint32_t guest, departed;
    uint16_t sent, received;
    uint8_t sent_flags, sent_warp, sent_tow, sent_transfer;
    bool pouring;
    Journey sent_trip;
    bool host, visible, received_once;
    float age, send_in, ping_left;
    NetPose target, shown;
    uint16_t livery;
    float style_left;
} TrailLink;

void trail_beacon(uint8_t *dst, TrailRoom room);
bool trail_read_beacon(TrailRoom *out, const uint8_t *data, size_t size);

// Zero guest ID means we are hosting. A guest uses a fresh nonzero ID on
// every join. The host echoes that ID so old replies cannot cross joins.
void trail_start(TrailLink *link, TrailRoom room, uint32_t guest);
void trail_guest_left(TrailLink *link);
void trail_step(TrailLink *link, float dt);
bool trail_expired(const TrailLink *link);
bool trail_contact(const TrailLink *link, NetPose *out);
bool trail_send(TrailLink *link, uint8_t *dst, const NetPose *local);
bool trail_receive(TrailLink *link, const uint8_t *data, size_t size);

// One uplink per guest. The host broadcasts a single time-stamped group
// snapshot. Slots index UDS node IDs, including holes after disconnects.
typedef struct {
    TrailLink slot[NET_PLAYERS + 1];
    uint8_t latest[NET_PLAYERS + 1][TRAIL_PACKET_SIZE];
    uint32_t pay[NET_PLAYERS + 1];
    int self;
    float style_in;
    int clear_repeats;
} TrailGroup;
void trail_group_start(TrailGroup *g, TrailRoom room, int self, uint32_t id);
void trail_group_leave(TrailGroup *g, int slot);
void trail_group_step(TrailGroup *g, float dt);
bool trail_group_receive(TrailGroup *g, int source, const uint8_t *data, size_t size);
size_t trail_group_send(TrailGroup *g, uint8_t *data, const NetPose *local, const uint8_t *credits);
bool trail_style_send(TrailGroup *g, uint8_t *data, uint16_t local);
