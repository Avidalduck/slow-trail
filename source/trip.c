#include "trip.h"
#include <stdio.h>

const char *const jobs[] = {"Free drive",         "Supply run",        "Roadside rescue",
                            "Backcountry survey", "Wildlife portrait", "Summit convoy"};
const char *const places[SITE_COUNT] = {[SITE_MINE] = "Old mine", [SITE_TOWER] = "Fire lookout",
                                        [SITE_FALLS] = "Falls",   [SITE_CAVE] = "Cave",
                                        [SITE_BRIDGE] = "Bridge", [SITE_CAMP] = "Wild camp"};
const char *place_title(int kind) {
    static const char *const desert[] = {"Cliff pueblo", "Sun beacon", "Wind spires",
                                         "Red portal",   "Stone span", "Caravan camp"};
    static const char *const frost[] = {"Ice depot", "Wind turbine", "Icefall",
                                        "Snow shed", "Steel span",   "Polar camp"};
    return biome_world() == BIOME_REDROCK ? desert[kind]
           : biome_world() == BIOME_FROST ? frost[kind]
                                          : places[kind];
}
const char *const parts[] = {"Trail wagon", "Scout",           "Hauler",
                             "37 in tyres", "Suspension lift", "Recovery rack"};
static const int route[] = {SITE_BRIDGE, SITE_FALLS, SITE_CAVE, SITE_CAMP};
int badge_count(const Logbook *book) {
    return __builtin_popcount(book->badges);
}
int cost(int item) {
    static const int needed[] = {0, 1, 4, 2, 3, 5};
    return needed[item];
}
bool fit(Logbook *book, int item) {
    if (item < 0 || item >= 6 || badge_count(book) < cost(item)) return false;
    if (item < STOCK_RIGS)
        book->rig = item;
    else
        book->kit ^= 1u << (item - STOCK_RIGS);
    return true;
}
void trip_start(Trip *t, int job, float z) {
    t->state = (Journey){
        .serial = t->state.serial + 1, .job = job, .region = district(z), .awards = t->state.awards};
    t->held = 0;
    t->input = 0;
}
void trip_store_slot(const Trip *t, Logbook *b, uint32_t seed, int slot) {
    const Journey *j = &t->state;
    b->seed = seed;
    b->region = j->region;
    b->job = active_trip(j) ? j->job : JOB_NONE;
    b->stage = b->job ? j->stage : 0;
    if (b->job == JOB_SUPPLY) b->stage = has_cargo(j, slot);
}
void trip_store(const Trip *t, Logbook *b, uint32_t seed) {
    trip_store_slot(t, b, seed, 1);
}
void trip_resume(Trip *t, const Logbook *b, uint32_t seed) {
    *t = (Trip){0};
    if (b->seed == seed && b->job) {
        t->state = (Journey){.job = b->job, .region = b->region, .serial = 1, .stage = b->stage};
        if (b->stage && b->job == JOB_SUPPLY) t->state.actor = 1;
    }
}
void trip_depart_slot(Trip *t, int slot) {
    if (slot < 2 || slot > NET_PLAYERS) return;
    Journey *j = &t->state;
    t->credits[slot] = 0;
    if (slot == 2) j->awards = 0;
    // A summit check-in belongs to the whole group. Other holds and the
    // crate belong to a single driver, independent of who joins or leaves.
    if (j->actor == slot || (active_trip(j) && j->job == JOB_ASCENT)) {
        j->actor = j->progress = 0;
        t->held = 0;
        if (active_trip(j) && j->job == JOB_SUPPLY) j->stage = 0;
    }
}
void trip_depart(Trip *t) {
    for (int slot = 2; slot <= NET_PLAYERS; slot++)
        trip_depart_slot(t, slot);
}
/* A photo is a latched event, not a single packet. No event is allowed
 * to outlive the contract that owns it, even after an immediate replay. */
bool trip_follow(Trip *t, Journey update) {
    bool changed = t->state.serial != update.serial || t->state.stage != update.stage ||
                   t->state.job != update.job || t->state.region != update.region;
    if (changed) t->input = 0;
    t->state = update;
    t->state.actions = 0;
    return changed;
}
bool has_cargo(const Journey *j, int who) {
    return j->job == JOB_SUPPLY && j->stage == 1 && j->actor == who && who >= 1 && who <= NET_PLAYERS;
}
Site objective(const Journey *j) {
    float z = 3600.f * j->region;
    if (!active_trip(j)) return (Site){0};
    switch (j->job) {
    case JOB_SUPPLY:
        if (j->stage) return site_at(SITE_MINE, j->region);
        z += 24;
        return (Site){world_trail(z).x, z};
    case JOB_RESCUE:
        z += 82;
        return (Site){world_trail(z).x + 6, z};
    case JOB_SURVEY:
        return site_at(route[j->stage % 4], j->region);
    case JOB_ASCENT:
        return site_at(SITE_TOWER, j->region);
    default:
        return (Site){0};
    }
}
static float range(Site end, Driver d) {
    return hypotf(end.x - d.x, end.z - d.z);
}
bool can_pull(Site wreck, Driver d) {
    float dist = range(wreck, d);
    return d.upright && dist >= 4 && dist <= winch_range(d.kit);
}
static bool in_position(const Journey *j, Site goal, Driver d) {
    if (!d.upright) return false;
    if (j->job == JOB_PHOTO) return d.input & ACTION_PHOTO;
    if (j->job == JOB_SURVEY) {
        static const float radius[] = {8, 20, 10, 13};
        return range(goal, d) < radius[j->stage % 4];
    }
    if (fabsf(d.speed) > .6f) return false;
    if (j->job == JOB_RESCUE) return (d.input & ACTION_PULL) && can_pull(goal, d);
    if (j->job == JOB_ASCENT) return range(goal, d) < 19;
    return range(goal, d) < (j->stage ? 16 : 11);
}
static bool advance(Trip *t, const Driver drivers[NET_PLAYERS + 1], unsigned members, float dt) {
    Journey *j = &t->state;
    if (!active_trip(j)) return false;
    Site end = objective(j);
    unsigned ready = 0;
    for (int slot = 1; slot <= NET_PLAYERS; slot++) {
        if ((members & (1u << slot)) && in_position(j, end, drivers[slot])) ready |= 1u << slot;
    }
    bool loaded = j->job == JOB_SUPPLY && j->stage == 1;
    // An existing hold wins. For a simultaneous start, prefer the lowest
    // slot. A missing carrier keeps the crate but cannot unload it.
    int who = 0;
    if (j->job == JOB_ASCENT)
        who = ready == members ? 1 : 0;
    else if (j->actor <= NET_PLAYERS && (ready & (1u << j->actor)))
        who = j->actor;
    else if (!loaded && ready)
        who = __builtin_ctz(ready);
    if (!who || who != j->actor) {
        t->held = 0;
        j->progress = 0;
        if (!loaded) j->actor = who;
    }
    if (!who) return false;
    bool rack = drivers[who].kit & KIT_RACK;
    float wait = j->job == JOB_RESCUE   ? 2.8f
                 : j->job == JOB_SUPPLY ? (rack ? .45f : 1.5f)
                 : j->job == JOB_ASCENT ? 1
                                        : 0;
    t->held += fminf(.1f, fmaxf(dt, 0));
    if (t->held < wait) {
        j->progress = (uint8_t)(255 * t->held / wait);
        return false;
    }
    j->progress = 0;
    t->held = 0;
    if ((j->job == JOB_SUPPLY && !j->stage) || (j->job == JOB_SURVEY && j->stage < 3)) {
        j->stage++;
        if (j->job == JOB_SURVEY) j->actor = 0;
    } else {
        j->stage = JOB_DONE;
        uint8_t badge = 1u << (j->job - 1);
        for (int slot = 2; slot <= NET_PLAYERS; slot++) {
            if (members & (1u << slot)) t->credits[slot] |= badge;
        }
        // Keep the single-guest snapshot usable by the pair interface.
        if (members & (1u << 2)) j->awards |= badge;
        t->input = 0;
    }
    return true;
}
bool trip_tick(Trip *t, Driver lead, const Driver *peer, float dt) {
    Driver drivers[NET_PLAYERS + 1] = {[1] = lead};
    if (peer) drivers[2] = *peer;
    return advance(t, drivers, (1u << 1) | (peer ? 1u << 2 : 0), dt);
}
void trip_hint(const Journey *j, Driver d, int who, char *out, size_t size) {
    float dist = range(objective(j), d);
    const char *target = "";
    if (j->progress) {
        const char *action = j->job == JOB_RESCUE   ? "Pulling upright"
                             : j->job == JOB_ASCENT ? "Checking in"
                             : j->stage             ? "Unloading"
                                                    : "Loading";
        if (j->actor == who || j->job == JOB_ASCENT)
            snprintf(out, size, "%s   %d%%", action, j->progress * 100 / 255);
        else
            snprintf(out, size, "P%d   /   %s   %d%%", j->actor, action, j->progress * 100 / 255);
        return;
    }
    switch (j->job) {
    case JOB_PHOTO:
        snprintf(out, size, "Camera   /   Photograph a rare or legendary animal");
        return;
    case JOB_SUPPLY:
        if (j->stage && j->actor != who) {
            snprintf(out, size, "Escort P%d to drop-off    %.0f m", j->actor, dist);
            return;
        }
        if (j->stage && biome_world() > 0) {
            snprintf(out, size, "%s   /   Stop to unload    %.0f m", place_title(SITE_MINE), dist);
            return;
        }
        target = !j->stage   ? "Cabin   /   Stop to load"
                 : dist > 29 ? "Mine   /   Shift down before the bend"
                             : "Mine   /   Stop to unload";
        break;
    case JOB_RESCUE:
        target = dist < 4                    ? "Back up to attach cable"
                 : can_pull(objective(j), d) ? "Stop and hold Y"
                                             : "Stranded truck";
        break;
    case JOB_ASCENT:
        if (biome_world() > 0) {
            snprintf(out, size, "%s    All park    %.0f m", place_title(SITE_TOWER), dist);
            return;
        }
        target = "Lookout   /   All drivers park";
        break;
    case JOB_SURVEY:
        snprintf(out, size, "%s   %d / 4     %.0f m", place_title(route[j->stage % 4]), j->stage + 1,
                 dist);
        return;
    }
    snprintf(out, size, "%s    %.0f m", target, dist);
}

bool trip_host_group(Trip *t, Driver lead, const NetPose *peers[NET_PLAYERS + 1], unsigned members,
                     float dt) {
    const Journey *j = &t->state;
    if (j->job == JOB_PHOTO && (lead.input & ACTION_PHOTO)) lead.upright = true;
    Driver drivers[NET_PLAYERS + 1] = {[1] = lead};
    unsigned group = 1u << 1;
    for (int slot = 2; slot <= NET_PLAYERS; slot++) {
        if (!(members & (1u << slot))) continue;
        group |= 1u << slot;
        const NetPose *p = peers ? peers[slot] : NULL;
        // Keep stale members in the roster, but never let them act. A summit
        // check-in resumes only after all members are present and parked.
        if (!p || (p->flags & NET_STAGING) || p->trip.serial != j->serial || p->trip.job != j->job ||
            p->trip.region != j->region || p->trip.stage != j->stage)
            continue;
        bool ready = !(p->flags & (NET_WRECK | NET_FIXED | NET_UNGROUNDED));
        if (j->job == JOB_PHOTO && (p->trip.actions & ACTION_PHOTO)) ready = true;
        drivers[slot] = (Driver){p->x, p->z, hypotf(p->speed, p->slide), ready, p->kit, p->trip.actions};
    }
    return advance(t, drivers, group, dt);
}

bool trip_host(Trip *t, Driver lead, const NetPose *peer, bool paired, float dt) {
    const NetPose *peers[NET_PLAYERS + 1] = {[2] = peer};
    return trip_host_group(t, lead, peers, paired || peer ? 1u << 2 : 0, dt);
}
