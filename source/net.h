#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    float x, y, z, yaw, speed; // Metres, radians and metres per second.
    bool ping;                 // A single true frame is enough for a short ping.
    float pitch, roll;         // Body angles in radians, including while airborne.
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
bool net_active(void);
bool net_is_host(void);
const char *net_status(void);
