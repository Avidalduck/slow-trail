#pragma once
enum { RIG_WAGON, RIG_SCOUT, RIG_PICKUP, RIG_COUNT };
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
