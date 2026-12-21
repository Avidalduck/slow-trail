#include "achievements.h"
#include "surface.h"
#include <math.h>

const Achievement achievements[LOCAL_TRACK] = {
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

/* Three stable local bits in each separate logbook. The names and
 * conditions belong to the selected save, even while visiting a guest map. */
static const Achievement regional[3][3] = {
    {{"In bloom", "Find wildflowers past the first ford.", "Mulberry paint", "Easy", 1},
     {"River rider", "Float 25 m in one session.", "Glacier rims", "Medium", 25},
     {"Above the firs", "Drive above 420 m in Pine Valley.", "Apricot stripes", "Hard", 420}},
    {{"Palm spring", "Dip your tyres in the desert oasis.", "Mulberry paint", "Medium", 1},
     {"Dry run", "Drive 100 m on sand flats in one session.", "Glacier rims", "Easy", 100},
     {"Rim runner", "Reach the lookout above Red Steps.", "Apricot stripes", "Hard", 1}},
    {{"Winter road", "Find the frozen river below the pass.", "Mulberry paint", "Medium", 1},
     {"Skater", "Drive 25 m on high lake ice in one session.", "Glacier rims", "Easy", 25},
     {"Whiteout", "Drive 200 m in falling snow this session.", "Apricot stripes", "Hard", 200}}};
const Achievement *award_info(const Challenges *c, int i) {
    return i < LOCAL_TRACK ? &achievements[i] : &regional[c->region][i - LOCAL_TRACK];
}

static void explore(Challenges *c, const Truck *t, float meters) {
    if (c->region != biome_world() || t->airborne || !(meters > 0) || meters > 8) return;
    unsigned *p = c->progress;
    if (c->region == BIOME_PINE) {
        if (fabsf(t->z - 216) < 20 && fabsf(t->x - world_trail(216).x - 28) < 15) p[LOCAL_TRACK] = 1;
        if (t->floating) c->exploration += meters;
        if (t->y > p[LOCAL_STRIPE]) p[LOCAL_STRIPE] = (unsigned)t->y;
    } else if (c->region == BIOME_REDROCK) {
        if (t->depth > .06f) p[LOCAL_TRACK] = 1;
        if (t->surface == SURF_SAND && t->y < .8f && !t->depth) c->exploration += meters;
        float z;
        int pocket = world_pocket_near(t->z);
        world_pocket(pocket, NULL, &z);
        if (fabsf(t->z - z - 150) < 15 && fabsf(t->x - world_mesa_x(pocket, 150)) < 18)
            p[LOCAL_STRIPE] = 1;
    } else if (t->surface == SURF_ICE) {
        if (t->y < 2)
            p[LOCAL_TRACK] = 1;
        else
            c->exploration += meters;
    }
    p[LOCAL_RIMS] = (unsigned)fminf(100, c->exploration);
}

void snow_drive(Challenges *c, float meters, float snowfall) {
    if (c->region == BIOME_FROST && biome_world() == BIOME_FROST && snowfall > .03f && meters > 0 &&
        meters < 8) {
        c->snow_run = fminf(200, c->snow_run + meters);
        c->progress[LOCAL_STRIPE] = (unsigned)c->snow_run;
    }
}
void clean_drive(Challenges *c, const Truck *car, float meters, bool assisted) {
    if (assisted || car->tipped || car->winching || car->towed)
        c->clean = 0;
    else {
        explore(c, car, meters);
        if (!car->airborne && !car->floating && meters > 0 && c->clean < 1000) c->clean += meters;
    }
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
        unsigned target = award_info(c, i)->target;
        if (p[i] >= target) b->earned |= bit;
        if (b->earned & bit) p[i] = target;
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
