#pragma once
#include "drive.h"
#include "net.h"
#include "rig.h"

/* Predicted positions and repeat-impact suppression belong to one pair. */
typedef struct {
    float x, y, z, tension;
    uint32_t id;
    uint8_t warp;
    bool touching;
} ConvoyContact;

/* Each driver advances only their own truck. Snapshots carry intent as
 * well as motion, so a stationary truck can be pushed or winched. */
typedef struct {
    ConvoyContact previous[NET_PLAYERS + 1];
    uint32_t id, target_id; // Local session ID and the latched recipient's ID.
    uint8_t warp, target_warp, power, tracked;
    uint8_t candidate, target, puller; // Free, outgoing and incoming peers. Zero means none.
    uint8_t line[NET_PLAYERS + 1];     // Accepted target by puller, including other pairs.
    bool key_down, hitch, towing, towed, touching, paused;
} Convoy;

void convoy_reset(Convoy *c);
void convoy_pause(Convoy *c);
NetPose convoy_pose(const Convoy *c, const Truck *t, bool ping, bool fixed, bool staging);
void convoy_truck(Truck *out, const NetPose *pose);
/* Set c->id to the local session ID. Index fresh contact poses by player
 * number (1..NET_PLAYERS), leaving self and absent players NULL. */
DriveResult convoy_step_group(Convoy *c, Truck *t, Controls pad, const NetPose *peers[NET_PLAYERS + 1],
                              int self, float dt);
DriveResult convoy_step(Convoy *c, Truck *t, Controls pad, const NetPose *peer, bool guest, float dt);
