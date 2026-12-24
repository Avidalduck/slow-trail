#pragma once
/* Stable logbook IDs. The radio puts the rig in the low nibble of a byte. */
enum {
    RIG_WAGON, RIG_SCOUT, RIG_PICKUP,
    RIG_BUGGY, RIG_VAN, RIG_UTE, RIG_FASTBACK, RIG_FLATBED, RIG_CAMPER, RIG_CRAWLER, RIG_RALLY,
    RIG_COUNT
};
_Static_assert(RIG_COUNT <= 16, "rig does not fit the radio packet");

typedef struct {
    const char *name, *note;
    unsigned price;
    float mass, ratio, agility; /* kg empty, torque and steering relative to the wagon */
} RigSpec;

static inline const RigSpec *rig_spec(unsigned id) {
    static const RigSpec rigs[RIG_COUNT] = {
        [RIG_WAGON] = {"Trail wagon", "Balanced all-rounder", 0, 1800, 1, 1},
        [RIG_SCOUT] = {"Scout", "Light with tighter turns", 0, 1480, .93f, 1.1f},
        [RIG_PICKUP] = {"Hauler", "More torque, wider turns", 0, 2120, 1.1f, .91f},
        [RIG_BUGGY] = {"Juniper Buggy", "Tightest turns, lightest frame", 300, 1110, .73f, 1.23f},
        [RIG_VAN] = {"Lantern Van", "Gentle starts, nimble steering", 500, 1970, 1.02f, 1.06f},
        [RIG_UTE] = {"Kestrel Ute", "Quick off the line with cargo", 750, 1630, 1.05f, 1.02f},
        [RIG_FASTBACK] = {"Swift Fastback", "Brisk starts, steady steering", 1000, 1550, 1.08f, .94f},
        [RIG_FLATBED] = {"Mammoth Flatbed", "Heavy puller, widest turns", 1250, 2430, 1.48f, .81f},
        [RIG_CAMPER] = {"Alpine Camper", "Strong pull, easy to turn", 1500, 2280, 1.35f, 1.04f},
        [RIG_CRAWLER] = {"Ibex Crawler", "Most torque for loaded climbs", 1800, 2050, 1.53f, .97f},
        [RIG_RALLY] = {"Peregrine Rally", "Fastest starts, sharp steering", 2200, 1380, 1.08f, 1.15f},
    };
    return &rigs[id < RIG_COUNT ? id : RIG_WAGON];
}
enum { KIT_TYRES = 1, KIT_LIFT = 2, KIT_RACK = 4, KIT_CARGO = 8 };
static inline float tyre_radius(unsigned kit) {
    return (kit & KIT_TYRES) ? .47f : .42f;
}
static inline float lift_height(unsigned kit) {
    return (kit & KIT_LIFT) ? .115f : 0.f;
}
static inline float winch_range(unsigned kit) {
    return kit & KIT_RACK ? 32.f : 23.f;
}

// One paint code per UDS slot. The dashboard, garage and map use it too.
static inline unsigned player_paint(int slot) {
    static const unsigned paint[] = {0xd55526, 0xd55526, 0x287ac2, 0x3ba66c, 0x9a60c6};
    return paint[slot >= 1 && slot <= 4 ? slot : 0];
}
