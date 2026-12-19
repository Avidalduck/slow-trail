#pragma once
#include "trip.h"
enum { TRIPS, GARAGE, ATLAS };
enum { STAY, CLOSE, START_JOB, EQUIP, ROUTE };
typedef struct {
    bool open;
    int page, row, pin, region;
    float turn;
} Board;
int board_input(Board *b, uint32_t down, float dt);
void board_draw(const Board *b, const Trip *t, const Logbook *book, const Truck *car, bool guest,
                float day, const char *msg);
int showroom(Vtx *v, const Board *b, const Truck *car, bool guest);
