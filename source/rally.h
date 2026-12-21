#pragma once
#include "drive.h"
#include "landmarks.h"
#include "net.h"

// Recover in the current district. A failed search leaves the truck untouched.
bool recover(Truck *t);

// Park near a chosen driver. With target zero, select a road parking
// position reserved for this slot, even on simultaneous cabin trips or resets.
bool rally_park(Truck *t, int self, const NetPose *peers[NET_PLAYERS + 1], int target,
                const Site *wreck);
