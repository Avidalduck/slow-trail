#pragma once
#include "trip.h"
#include "achievements.h"
enum { TRIPS, GARAGE, ATLAS, AWARDS, BOARD_PAGES };
enum { STAY, CLOSE, START_JOB, EQUIP, ROUTE, WEAR };
typedef struct {
    bool open, confirm;
    int page, row, pin, region;
    float turn;
} Board;
// Page one keeps the original three trucks and three fittings. The
// following pages group the dealership into two sets of four trucks.
static inline int garage_rig(int row, int current) {
    return row < STOCK_RIGS ? row : (row < 6 ? current : row - 3);
}
int board_input(Board *b, uint32_t down, float dt);
void board_draw(const Board *b, const Trip *t, const Logbook *book, const Truck *car, bool guest,
                float day, const char *msg, const Challenges *c);
int showroom(Vtx *v, const Board *b, const Truck *car, int slot);
