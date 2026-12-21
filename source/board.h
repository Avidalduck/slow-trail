#pragma once
#include "trip.h"
#include "achievements.h"
enum { TRIPS, GARAGE, ATLAS, AWARDS, BOARD_PAGES };
enum { STAY, CLOSE, START_JOB, EQUIP, ROUTE, WEAR };
typedef struct {
    bool open;
    int page, row, pin, region;
    float turn;
} Board;
int board_input(Board *b, uint32_t down, float dt);
void board_draw(const Board *b, const Trip *t, const Logbook *book, const Truck *car, bool guest,
                float day, const char *msg, const Challenges *c);
int showroom(Vtx *v, const Board *b, const Truck *car, int slot);
