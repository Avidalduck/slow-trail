#pragma once
#include "drive.h"
#include "landmarks.h"
#include "net.h"

/* Right the truck in place. Only try nearby offsets if it cannot stand
 * there. Pass self 0 and NULL peers in solo. Failure leaves it untouched. */
bool right_truck(Truck *t, int self, const NetPose *peers[NET_PLAYERS + 1], const Site *wreck);

// Road placement for cabin travel and saves obstructed by changed terrain.
bool recover(Truck *t);

// Park near a chosen driver. With target zero, select a road parking
// position reserved for this slot, even on simultaneous cabin trips.
bool rally_park(Truck *t, int self, const NetPose *peers[NET_PLAYERS + 1], int target,
                const Site *wreck);
