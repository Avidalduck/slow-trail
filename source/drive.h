#pragma once
#include <stdbool.h>
typedef struct {
    float x, y, z, yaw, speed;
    float pitch, roll, wheel;
    float steer, heave, pitch_v, roll_v, grade, depth, spin, distance;
    float anchor_x, anchor_z;
    bool low, winching, brake;
} Truck;
typedef struct {
    float steer, throttle;
    bool brake, winch;
} Controls;
typedef enum { NORMAL, SUBMERGED, BLOCKED, NO_ANCHOR } DriveResult;
void park(Truck *t, float x, float z, float yaw);
void recover(Truck *t);
DriveResult drive_step(Truck *t, Controls pad, float dt);
