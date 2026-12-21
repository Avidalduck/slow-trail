#include "achievements.h"

const Achievement achievements[AWARD_COUNT] = {
    [FIRST_TRACKS] = {"First tracks", "Drive your first 25 m.", "Pine green paint", "Easy", 25},
    [SHUTTERBUG] = {"Shutterbug", "Photograph a wild animal.", "Copper rims", "Easy", 1},
    [SECOND_HOME] = {"Second home", "Visit two different cabins.", "Ivory stripes", "Easy", 2},
    [ON_DUTY] = {"On duty", "Finish an expedition.", "Rally red paint", "Easy", 1},
    [DOUBLE_TAKE] = {"Double take", "Get two species in one photo.", "Lagoon paint", "Medium", 2},
    [CLEAN_RUN] = {"Clean run", "1 km in one run. No rolls, resets or cables.", "Ice rims", "Medium",
                   1000},
    [LONG_HAUL] = {"Long haul", "Reach 5 km on the odometer.", "Graphite stripes", "Medium", 5000},
    [WAYFINDER] = {"Wayfinder", "Visit all six Atlas landmarks.", "Cobalt paint", "Hard", 6},
    [SALVAGE] = {"Salvage crew", "Find all three canyon fittings.", "Saffron paint", "Hard", 3},
    [ALL_TRADES] = {"All trades", "Earn all five expedition badges.", "Gold rims", "Hard", 5},
    [NATURALIST] = {"Naturalist", "Photograph 12 different species.", "Gold stripes", "Hard", 12},
    [FOLKLORE] = {"Folklore", "Photograph the mystery animal.", "Obsidian paint", "Legendary", 1},
};

void clean_drive(Challenges *c, const Truck *car, float meters, bool assisted) {
    if (assisted || car->tipped || car->winching || car->towed)
        c->clean = 0;
    else if (!car->airborne && !car->floating && meters > 0 && c->clean < 1000)
        c->clean += meters;
}

/* Derive totals directly from existing records, including pre-awards worlds.
 * A checkpoint can rewind a trip or the odometer, never an earned prize. */
unsigned achievements_update(Challenges *c, Logbook *b, const Truck *car, int camps, const Guide *guide,
                             int species_in_shot) {
    unsigned species = 0;
    for (int i = 0; i < ANIMAL_KINDS; i++)
        species += guide->entry[i].photos != 0;
    unsigned *p = c->progress;
    p[FIRST_TRACKS] = p[LONG_HAUL] = car->distance >= 5000 ? 5000 : (unsigned)car->distance;
    p[SHUTTERBUG] = p[NATURALIST] = species;
    p[SECOND_HOME] = camps;
    p[ON_DUTY] = p[ALL_TRADES] = __builtin_popcount(b->badges);
    if (species_in_shot > 0) p[DOUBLE_TAKE] = species_in_shot;
    p[CLEAN_RUN] = (unsigned)c->clean;
    p[WAYFINDER] = __builtin_popcount(b->sites);
    p[SALVAGE] = __builtin_popcount(car->parts & (PART_LIGHT | PART_PAINT | PART_SNORKEL));
    p[FOLKLORE] = guide->entry[BIGFOOT].photos != 0;
    unsigned before = b->earned;
    for (int i = 0; i < AWARD_COUNT; i++) {
        unsigned bit = 1u << i;
        if (p[i] >= achievements[i].target) b->earned |= bit;
        if (b->earned & bit) p[i] = achievements[i].target;
    }
    return b->earned & ~before;
}

bool wear_reward(Logbook *b, int index) {
    if ((unsigned)index >= AWARD_COUNT) return false;
    unsigned bit = 1u << index;
    if (!(b->earned & bit)) return false;
    b->livery = b->livery & bit ? b->livery ^ bit : preview_reward(b->livery, bit);
    return true;
}
