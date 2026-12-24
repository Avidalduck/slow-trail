#pragma once
#include "drive.h"
#include "transfer.h"
#include "rig.h"

// Persistent values use whole credits, centilitres and metres. Checkpoints
// never rewind this account, including outstanding freight and job lockouts.
typedef struct {
    uint32_t cash;
    uint16_t tank, reserve, owned, metres;
    uint16_t repeat[JOB_COUNT - 1];
    int16_t destination;
    uint16_t haul;
    uint8_t cans, delivery;
} Account;
enum { MAX_CASH = 999999, CAN_PRICE = 40, RUN_PAY = 165, HAUL_MIN = 450, MILE_PAY = 35 };
#define START_ACCOUNT ((Account){.cash = 120, .tank = FUEL_MAX})
static inline bool account_valid(const Account *a) {
    return a->cash <= MAX_CASH && a->tank <= FUEL_MAX && a->cans <= CAN_COUNT &&
           a->reserve <= a->cans * CAN_MAX && a->metres < 1000 && a->owned < (1u << RIG_COUNT) &&
           a->delivery <= 1 && a->haul <= HAUL_MIN;
}
static inline bool parked(const Truck *t) {
    return t->speed * t->speed + t->slide * t->slide <= .25f && !t->tipped && !t->airborne &&
           !t->floating;
}
typedef struct {
    float used, road;
} Meter;
enum Service { FILL_TANK, BUY_CAN, FILL_CANS, USE_CAN, CALL_OUT, START_RUN, DROP_OFF, END_RUN };
typedef struct {
    int amount, cost;
    const char *error;
} Quote;
void deposit(Account *a, unsigned pay);
unsigned job_price(int job);
unsigned job_pay(Account *a, int job);
bool dealer(Account *a, unsigned rig);
void fuel_limit(const Account *a, Controls *c);
int burn(Account *a, Meter *m, const Truck *truck, float metres, float throttle, float dt);
Quote service(Account *a, enum Service op, int station, bool at_pump, bool commit);
