#pragma once
#include <math.h>
#include "journey.h"
#include "net.h"
#include "landmarks.h"
#include "rig.h"
#include "save.h"

typedef struct {
    Journey state;
    float held;
    uint8_t input;
    // Host only. Each guest's badges persist across jobs until that guest leaves.
    uint8_t credits[NET_PLAYERS + 1];
} Trip;
typedef struct {
    float x, z, speed;
    bool upright;
    uint8_t kit, input;
} Driver;

extern const char *const jobs[JOB_COUNT];
extern const char *const places[SITE_COUNT];
const char *place_title(int kind);
// Original badge menu IDs are stable. The dealership uses rig IDs directly.
enum { STOCK_RIGS = 3 };
extern const char *const parts[6];
int badge_count(const Logbook *book);
int cost(int item);
bool fit(Logbook *book, int item);
void trip_start(Trip *trip, int job, float z);
void trip_store(const Trip *trip, Logbook *book, uint32_t seed);
void trip_store_slot(const Trip *trip, Logbook *book, uint32_t seed, int slot);
void trip_resume(Trip *trip, const Logbook *book, uint32_t seed);
void trip_depart_slot(Trip *trip, int slot);
void trip_depart(Trip *trip);
bool trip_follow(Trip *trip, Journey update);
bool trip_tick(Trip *trip, Driver lead, const Driver *peer, float dt);
bool trip_host(Trip *t, Driver lead, const NetPose *peer, bool paired, float dt);
// A member's bit (1u << slot) survives a radio gap, even while peers[slot] is NULL.
bool trip_host_group(Trip *t, Driver lead, const NetPose *peers[NET_PLAYERS + 1], unsigned members,
                     float dt);
Site objective(const Journey *j);
bool can_pull(Site wreck, Driver d);
bool has_cargo(const Journey *j, int who);
void trip_hint(const Journey *j, Driver d, int who, char *out, size_t size);
static inline bool active_trip(const Journey *j) {
    return j->job && j->stage != JOB_DONE;
}
static inline int district(float z) {
    return (int)floorf((z + 350) / 3600);
}
