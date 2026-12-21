#pragma once
#include "drive.h"
#include "net.h"
#include <math.h>

/* Use the same roll, pitch and yaw and render-origin rebasing as the mesh.
 * Tilt the beam a little below the hood and flatten its vertical spread. */
typedef struct {
    float x, y, z;
    float forward[3], side[3], up[3];
} Beam;
static inline Beam lamp_beam(float x, float y, float z, float yaw, float pitch, float roll) {
    float sy = sinf(yaw), cy = cosf(yaw), sr = sinf(roll), cr = cosf(roll);
    float sp = sinf(pitch - .04f), cp = cosf(pitch - .04f);
    return (Beam){x,
                  y + .87f,
                  z,
                  {cp * sy - sp * sr * cy, sp * cr, cp * cy + sp * sr * sy},
                  {cr * cy, sr, -cr * sy},
                  {1.6f * (-sp * sy - cp * sr * cy), 1.6f * cp * cr, 1.6f * (-sp * cy + cp * sr * sy)}};
}
static inline int convoy_beams(Beam beams[NET_PLAYERS], const Truck *local, const NetPose *const peer[],
                               float ox, float oz) {
    int count = 0;
    if (local->lights)
        beams[count++] =
            lamp_beam(local->x - ox, local->y, local->z - oz, local->yaw, local->pitch, local->roll);
    for (int i = 1; i <= NET_PLAYERS && count < NET_PLAYERS; i++) {
        const NetPose *p = peer[i];
        if (!p || (p->flags & (NET_LIGHTS | NET_STAGING)) != NET_LIGHTS) continue;
        float dx = p->x - local->x, dz = p->z - local->z;
        if (dx * dx + dz * dz >= 125 * 125) continue;
        beams[count++] = lamp_beam(p->x - ox, p->y, p->z - oz, p->yaw, p->pitch, p->roll);
    }
    return count;
}
