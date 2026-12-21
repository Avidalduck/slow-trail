#pragma once
#include "surface.h"
#include <math.h>

/* A range is a union of named habitats. The map, field notes, and wildlife
 * generator use this same classification, including the rims of the water. */
enum Habitat {
    MEADOW = 1u << 0,
    PONDEROSA = 1u << 1,
    LODGE = 1u << 2,
    ASPEN = 1u << 3,
    BANK = 1u << 4,
    GRANITE = 1u << 5,
    FLAT = 1u << 6,
    DUNE = 1u << 7,
    SCRUB = 1u << 8,
    SLOT = 1u << 9,
    MESA = 1u << 10,
    OASIS = 1u << 11,
    FIR = 1u << 12,
    SNOW = 1u << 13,
    RIME = 1u << 14,
    BLUE = 1u << 15,
    LAKE = 1u << 16,
    PINE_RANGE = MEADOW | PONDEROSA | LODGE | ASPEN | BANK | GRANITE,
    RED_RANGE = FLAT | DUNE | SCRUB | SLOT | MESA | OASIS,
    FROST_RANGE = FIR | SNOW | RIME | BLUE | LAKE,
    ALL_RANGES = PINE_RANGE | RED_RANGE | FROST_RANGE
};

static inline unsigned habitat_mask(int world) {
    return world == BIOME_REDROCK ? RED_RANGE : world == BIOME_FROST ? FROST_RANGE : PINE_RANGE;
}

static inline const char *habitat_name(unsigned bit) {
    static const char *const names[] = {
        "Wildflowers", "Ponderosa", "Lodgepole",    "Aspen vale",  "Riverbank",     "Granite ridge",
        "Sand flats",  "Dune sea",  "Cactus scrub", "Slot canyon", "Painted mesas", "Oasis shore",
        "Fir forest",  "Snowfield", "Rime ridge",   "Blue ice",    "Ice lake"};
    return bit && bit <= LAKE ? names[__builtin_ctz(bit)] : "";
}

unsigned habitat_at(float x, float z, WorldSample a);
