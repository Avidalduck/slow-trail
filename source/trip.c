#include "trip.h"
#include <stdio.h>

const char *const jobs[] = {"Free drive",         "Supply run",        "Roadside rescue",
                            "Backcountry survey", "Wildlife portrait", "Summit convoy"};
const char *const places[SITE_COUNT] = {
    [SITE_MINE] = "Old mine", [SITE_TOWER] = "Fire lookout", [SITE_FALLS] = "Falls",
    [SITE_CAVE] = "Cave",     [SITE_BRIDGE] = "Bridge",      [SITE_CAMP] = "Wild camp"};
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
    if (item < RIG_COUNT)
        book->rig = item;
    else
        book->kit ^= 1u << (item - RIG_COUNT);
    return true;
}
void trip_start(Trip *t, int job, float z) {
    *t = (Trip){.state = {.serial = t->state.serial + 1,
                          .job = job,
                          .region = district(z),
                          .awards = t->state.awards}};
}
void trip_store(const Trip *t, Logbook *b, uint32_t seed) {
    const Journey *j = &t->state;
    b->seed = seed;
    b->region = j->region;
    b->job = active_trip(j) ? j->job : JOB_NONE;
    b->stage = b->job && !(j->job == JOB_SUPPLY && j->actor == 2) ? j->stage : 0;
}
void trip_resume(Trip *t, const Logbook *b, uint32_t seed) {
    *t = (Trip){0};
    if (b->seed == seed && b->job) {
        t->state = (Journey){.job = b->job, .region = b->region, .serial = 1, .stage = b->stage};
        if (b->stage && b->job == JOB_SUPPLY) t->state.actor = 1;
    }
}
void trip_depart(Trip *t) {
    Journey *j = &t->state;
    j->awards = 0;
    if (!active_trip(j)) return;
    if (j->actor == 2) {
        j->actor = j->progress = 0;
        t->held = 0;
        if (j->job == JOB_SUPPLY) j->stage = 0;
    }
}
/* A photo is a latched event, not a single packet. No event is allowed
 * to outlive the contract that owns it, even after an immediate replay. */
bool trip_follow(Trip *t, Journey update) {
    bool changed = t->state.serial != update.serial || t->state.stage != update.stage;
    if (changed) t->input = 0;
    t->state = update;
    t->state.actions = 0;
    return changed;
}
bool has_cargo(const Journey *j, int who) {
    return j->job == JOB_SUPPLY && j->stage == 1 && j->actor == who;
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
bool trip_tick(Trip *t, Driver lead, const Driver *peer, float dt) {
    Journey *j = &t->state;
    if (!active_trip(j)) return false;
    Site end = objective(j);
    bool a = in_position(j, end, lead), b = peer && in_position(j, end, *peer);
    bool loaded = j->job == JOB_SUPPLY && j->stage == 1;
    int who = 0;
    if (loaded)
        who = (j->actor == 1 ? a : b) ? j->actor : 0;
    else if (j->job == JOB_ASCENT)
        who = (a && (!peer || b)) ? 1 : 0;
    else if (b && (j->actor == 2 || !a))
        who = 2;
    else if (a)
        who = 1;
    if (!who || who != j->actor) {
        t->held = 0;
        j->progress = 0;
        if (!loaded) j->actor = who;
    }
    if (!who) return false;
    bool rack = (who == 1 ? lead.kit : peer->kit) & KIT_RACK;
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
        if (peer) j->awards |= 1u << (j->job - 1);
        t->input = 0;
    }
    return true;
}
void trip_hint(const Journey *j, Driver d, int who, char *out, size_t size) {
    float dist = range(objective(j), d);
    const char *target = "";
    if (j->progress) {
        const char *action = j->job == JOB_RESCUE   ? "Pulling upright"
                             : j->job == JOB_ASCENT ? "Checking in"
                             : j->stage             ? "Unloading"
                                                    : "Loading";
        snprintf(out, size, "%s%s   %d%%", j->actor == who ? "" : "Partner   /   ", action,
                 j->progress * 100 / 255);
        return;
    }
    switch (j->job) {
    case JOB_PHOTO:
        snprintf(out, size, "Camera   /   Photograph a rare or legendary animal");
        return;
    case JOB_SUPPLY:
        target = j->stage ? (j->actor == who ? (dist > 29 ? "Mine   /   Shift down before the bend"
                                                          : "Mine   /   Stop to unload")
                                             : "Escort partner to mine")
                          : "Cabin   /   Stop to load";
        break;
    case JOB_RESCUE:
        target = dist < 4                    ? "Back up to attach cable"
                 : can_pull(objective(j), d) ? "Stop and hold Y"
                                             : "Stranded truck";
        break;
    case JOB_ASCENT:
        target = "Lookout   /   All drivers park";
        break;
    case JOB_SURVEY:
        snprintf(out, size, "%s   %d / 4     %.0f m", places[route[j->stage % 4]], j->stage + 1, dist);
        return;
    }
    snprintf(out, size, "%s    %.0f m", target, dist);
}

bool trip_host(Trip *t, Driver lead, const NetPose *peer, bool paired, float dt) {
    /* Freeze during a radio gap. A missing packet should never let the
     * host check in at the summit alone. */
    if (paired && !peer) return false;
    Driver second = {0};
    if (peer && !(peer->flags & NET_STAGING) && peer->trip.serial == t->state.serial &&
        peer->trip.job == t->state.job && peer->trip.stage == t->state.stage) {
        bool ready = !(peer->flags & (NET_WRECK | NET_FIXED | NET_UNGROUNDED));
        if (t->state.job == JOB_PHOTO && (peer->trip.actions & ACTION_PHOTO)) ready = true;
        second = (Driver){peer->x, peer->z, peer->speed, ready, peer->kit, peer->trip.actions};
    }
    if (t->state.job == JOB_PHOTO && (lead.input & ACTION_PHOTO)) lead.upright = true;
    return trip_tick(t, lead, peer ? &second : NULL, dt);
}
