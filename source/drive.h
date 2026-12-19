#pragma once
#include <stdbool.h>
typedef struct {
    float x, y, z, yaw, speed;
    float pitch, roll, wheel;
    float steer, heave, pitch_v, roll_v, grade, depth, spin, distance;
    float anchor_x, anchor_z;
    /* Per-wheel spring travel. 0 front-left, 1 front-right, 2 rear-left, 3 rear-right.
     * Local +X is left and local +Z is the nose, matching the mesh. */
    float spring[4], spring_v[4];
    bool low, winching, brake, tipped, lights;
} Truck;
typedef struct {
    float steer, throttle;
    bool brake, winch;
} Controls;
typedef enum { NORMAL, SUBMERGED, BLOCKED, NO_ANCHOR } DriveResult;
void park(Truck *t, float x, float z, float yaw);
void recover(Truck *t);
DriveResult drive_step(Truck *t, Controls pad, float dt);
