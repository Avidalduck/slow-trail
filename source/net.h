#pragma once

#include "journey.h"
#include <stdbool.h>
#include <stdint.h>

enum { NET_PLAYERS = 4 }; // UDS slots 1..4. Zero means no truck.

// Each snapshot repeats the current request or reply. Both consoles
// contribute a fresh number before either tank can change.
enum { SHARE_IDLE, SHARE_OFFER, SHARE_READY, SHARE_COMMIT, SHARE_RECEIPT, SHARE_REFUSE };
typedef struct {
    uint32_t id, serial, ticket; // Other driver's join ID, donor request, recipient reservation.
    uint16_t amount;             // Centilitres.
    uint8_t peer, warp, state;   // Other driver's slot and warp, and this driver's action.
} NetTransfer;

enum {
    NET_TOW = 1,          // Reeling the other truck in.
    NET_FIXED = 2,        // Paused or in a menu. Solid but stationary.
    NET_STAGING = 4,      // Waiting for the host's first pose before spawning.
    NET_WRECK = 8,        // Resting or tumbling on the chassis.
    NET_GAS = 16,         // Driver is applying forward drive, even if stopped.
    NET_REVERSE = 32,     // Driver is applying reverse drive.
    NET_LIGHTS = 64,      // Headlamp switch.
    NET_UNGROUNDED = 128, // Jumping or floating. Cannot check in at a trail stop.
};

typedef struct {
    float x, y, z, yaw, speed;    // Metres, radians and metres per second.
    bool ping;                    // A single true frame is enough for a short ping.
    float pitch, roll;            // Body angles in radians, including while airborne.
    float slide;                  // Lateral velocity, positive towards the left.
    uint8_t flags, warp;          // Increment warp on discrete position changes.
    float day;                    // Fraction of a day in [0, 1). The host owns the clock.
    float steer, spin, spring[4]; // Steering [-1,1], wheel radians and suspension travel in metres.
    uint8_t rig, kit, locks;
    float phase[4];      // Extra angle at each wheel from slip and cornering, in radians.
    uint32_t id, tow_id; // Per-join identities. A hitch cannot transfer to a replacement.
    uint8_t tow, tow_warp, parts;
    bool brake;
    uint16_t livery;      // Optional display update, separate from pose packets.
    Journey trip;         // Host state or a guest echo with local actions.
    uint16_t fuel, cans;  // Tank and combined can contents in centilitres.
    uint8_t can_count;    // All fitted cans, including empties.
    uint8_t pour, source; // Animation progress (zero when idle), own can / donor / pump.
    NetTransfer transfer;
    uint32_t pay; // Host's cumulative payout to this guest for this join.
} NetPose;

// Start from the menu. Join scans once, choosing the first open compatible
// host. It writes the host's seed only after a successful connection.
bool net_host(uint32_t seed, unsigned world);
int net_world(void);
bool net_join(uint32_t *seed_out);
void net_close(void);

void net_pay(int slot, uint32_t total); // Host sets the total for a connected guest before ticking.
// Tick every frame, even in menus. Credits are indexed by slot on the host.
void net_tick(float dt, const NetPose *local, const uint8_t *credits);
bool net_remote(int slot, NetPose *out);  // Smoothed display snapshot.
bool net_contact(int slot, NetPose *out); // Recent snapshot for contact and trip actions.
bool net_active(void);
bool net_is_host(void);
int net_slot(void);         // 1 in solo or as host.
uint32_t net_id(int slot);  // Zero if there is no established session in this slot.
unsigned net_members(void); // Bit 1 << slot, includes self and staging drivers.
const char *net_status(void);
