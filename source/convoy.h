#pragma once
#include "drive.h"
#include "net.h"

#define HITCH_REACH 23.f
/* Each driver advances only their own truck. Snapshots carry intent as
 * well as motion, so a stationary truck can be pushed or winched. */
typedef struct {
    NetPose previous;
    bool tracked, key_down, hitch, towing, towed, touching;
    uint8_t warp, power;
    float release, tension;
} Convoy;

void convoy_reset(Convoy *c);
NetPose convoy_pose(const Convoy *c, const Truck *t, bool ping, bool fixed, bool staging);
void convoy_truck(Truck *out, const NetPose *pose);
DriveResult convoy_step(Convoy *c, Truck *t, Controls pad, const NetPose *peer, bool guest, float dt);
