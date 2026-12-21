#pragma once
#include "save.h"
#include "rewards.h"

typedef struct {
    const char *name, *goal, *prize, *tier;
    unsigned target;
} Achievement;
extern const Achievement achievements[AWARD_COUNT];

typedef struct {
    float clean;
    unsigned progress[AWARD_COUNT];
} Challenges;

void clean_drive(Challenges *c, const Truck *car, float meters, bool assisted);
unsigned achievements_update(Challenges *c, Logbook *b, const Truck *car, int camps, const Guide *guide,
                             int species_in_shot);
bool wear_reward(Logbook *b, int index);
