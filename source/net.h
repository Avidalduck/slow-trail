#pragma once

#include <stdbool.h>
#include <stdint.h>

enum {
    NET_TOW = 1,      // Reeling the other truck in.
    NET_FIXED = 2,    // Paused or in a menu. Solid but stationary.
    NET_STAGING = 4,  // Waiting for the host's first pose before spawning.
    NET_WRECK = 8,    // Resting or tumbling on the chassis.
    NET_GAS = 16,     // Driver is applying forward drive, even if stopped.
    NET_REVERSE = 32, // Driver is applying reverse drive.
    NET_LIGHTS = 64   // Headlamp switch.
};

typedef struct {
    float x, y, z, yaw, speed;    // Metres, radians and metres per second.
    bool ping;                    // A single true frame is enough for a short ping.
    float pitch, roll;            // Body angles in radians, including while airborne.
    float slide;                  // Lateral velocity, positive towards the left.
    uint8_t flags, warp;          // Increment warp on discrete position changes.
    float day;                    // Fraction of a day in [0, 1). The host owns the clock.
    float steer, spin, spring[4]; // Steering [-1,1], wheel radians and suspension travel in metres.
} NetPose;

// Start from the menu. Join scans once, choosing the first open compatible
// host. It writes the host's seed only after a successful connection.
bool net_host(uint32_t seed);
bool net_join(uint32_t *seed_out);
void net_close(void);

// Tick every frame (also while paused). Remote returns false while waiting,
// when the other truck goes stale or after a disconnect.
void net_tick(float dt, const NetPose *local);
bool net_remote(NetPose *out);
// Use the latest fresh pose for collision and towing, not the lagging render pose.
bool net_contact(NetPose *out);
bool net_active(void);
bool net_is_host(void);
const char *net_status(void);
