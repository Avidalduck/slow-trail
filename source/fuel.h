#pragma once
#include "account.h"
#include "station.h"

enum { PUMP_TAB, CREW_TAB, RUN_TAB };
enum { FUEL_IDLE = 20, FUEL_BACK, PIN_PUMP, GIVE = 30 };
typedef struct {
    bool open, pin, confirm;
    int tab, row;
    Transfer exchange;
    // Only display interpolates. The underlying transaction is atomic.
    int source, amount, sent, action;
    uint32_t recipient;
    float pour;
} Fuel;
static inline int fuel_target(const Account *a, float z) {
    return a->delivery ? a->destination : station_index(z);
}
void fuel_meter(const Account *a, bool here);
void fuel_draw(const Fuel *f, const Account *a, const Truck *t, int self, const NetPose *peers[],
               const char *message);
int fuel_input(Fuel *f, const Account *a, const Truck *t, int self, uint32_t down);
