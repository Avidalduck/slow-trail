#pragma once
#include "drive.h"
#include "landmarks.h"
#include "net.h"

/* Right the truck in place. Only try nearby offsets if it cannot stand
 * there. Pass self 0 and NULL peers in solo. Failure leaves it untouched. */
bool right_truck(Truck *t, int self, const NetPose *peers[NET_PLAYERS + 1], const Site *wreck);

/* Second press while still parked. Only commit a spot with an exit. */
bool unstick_truck(Truck *t, int self, const NetPose *peers[NET_PLAYERS + 1], const Site *wreck);

/* A changed world can put a rock face under an old save. Keep the
 * original pose if stable. The wider fallback only applies on load. */
bool resume_stable(Truck *t, bool below);
bool resume_nearby(Truck *t, bool below);

// Road placement for cabin travel and saves obstructed by changed terrain.
bool recover(Truck *t);

/* The index belongs to the current world's saved list. Use seat 0 for solo. */
bool rally_cabin(Truck *t, int index, int self, const NetPose *peers[NET_PLAYERS + 1],
                 const Site *wreck);

// Park near a chosen driver. With target zero, select a road parking
// position reserved for this slot, even on simultaneous cabin trips.
bool rally_park(Truck *t, int self, const NetPose *peers[NET_PLAYERS + 1], int target,
                const Site *wreck);
