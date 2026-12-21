#pragma once
#include <stdbool.h>
#include <stdint.h>
/* y is the upright ride datum. The chassis rotates about its mass centre. */
#define TRUCK_PIVOT .94f
typedef struct {
    float x, y, z, yaw, speed;
    float pitch, roll, wheel;
    float steer, heave, pitch_v, roll_v, grade, depth, spin, distance;
    float slide, bank, rock, airtime, grip;
    float load[4], tyre_lift[4];
    float anchor_x, anchor_y, anchor_z;
    /* Per-wheel spring travel. 0 front-left, 1 front-right, 2 rear-left, 3 rear-right.
     * Local +X is left and local +Z is the nose, matching the mesh. */
    float spring[4], spring_v[4];
    /* End-of-step articulation. Exclude this geometric correction from
     * the next damper velocity, which uses the integrated spring state. */
    float projection[4];
    bool low, winching, brake, tipped, lights, airborne;
    bool drag, floating, towed, recovery_brake;
    uint8_t rig, kit, locks, surface; /* 0 limited slip, 1 rear locked, 2 both locked */
    float wetness, snow;
    /* slip 0..1, delivered torque in N m, additional wheel angle in radians */
    float slip[4], torque[4], phase[4];
    float friction[4], resistance; /* contact coefficients and rolling drag in m/s^2 */
    float mud[4], sink[4];         /* soft soil engagement 0..1 and tyre depression in metres */
    /* Session dirt. coat 1 is mud, 2 is sand. parts holds PART_LIGHT and friends. */
    float grime;
    uint8_t coat, parts;
    uint16_t livery; /* Local paint, wheel and stripe selections. */
} Truck;
typedef struct {
    float steer, throttle;
    bool brake, winch;
} Controls;
typedef enum { NORMAL, BLOCKED, NO_ANCHOR } DriveResult;
/* Refresh the hard stops after a collision moves a solved pose. */
void drive_ground(Truck *t);
void park_on_layer(Truck *t, float x, float z, float yaw, bool below);
void park(Truck *t, float x, float z, float yaw);
/* Test an upright placement on a parked copy. Keep its settled springs on success. */
bool settle_recovery(Truck *t, bool offset);
DriveResult drive_step(Truck *t, Controls pad, float dt);
