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
