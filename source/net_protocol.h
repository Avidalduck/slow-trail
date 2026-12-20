#pragma once

#include "net.h"
#include <stddef.h>

enum { TRAIL_VERSION = 5, TRAIL_BEACON_SIZE = 16, TRAIL_PACKET_SIZE = 84 };

typedef struct {
    uint32_t seed, id;
} TrailRoom;

typedef struct {
    TrailRoom room;
    uint32_t guest, departed;
    uint16_t sent, received;
    uint8_t sent_flags, sent_warp;
    Journey sent_trip;
    bool host, visible, received_once;
    float age, send_in, ping_left;
    NetPose target, shown;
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
