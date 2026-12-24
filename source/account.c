#include "account.h"
#include <stddef.h>
#include <math.h>

void deposit(Account *a, unsigned pay) {
    a->cash += pay > MAX_CASH - a->cash ? MAX_CASH - a->cash : pay;
}
unsigned job_price(int job) {
    static const unsigned price[JOB_COUNT] = {0, 135, 100, 420, 190, 320};
    return job > 0 && job < JOB_COUNT ? price[job] : 0;
}
unsigned job_pay(Account *a, int job) {
    unsigned pay = job_price(job);
    if (!pay || a->repeat[job - 1]) return 0;
    // A photo or rescue can be repeated without moving. Count travel per job,
    // so finishing a supply run never blocks the next roadside rescue.
    static const unsigned gap[JOB_COUNT] = {0, 100, 120, 500, 200, 500};
    a->repeat[job - 1] = gap[job];
    deposit(a, pay);
    return pay;
}
bool dealer(Account *a, unsigned rig) {
    if (rig < RIG_BUGGY || rig >= RIG_COUNT) return false;
    if (a->owned & (1u << rig)) return true;
    unsigned price = rig_spec(rig)->price;
    if (price > a->cash) return false;
    a->cash -= price;
    a->owned |= 1u << rig;
    return true;
}
void fuel_limit(const Account *a, Controls *c) {
    if (a->tank) return;
    c->throttle = 0;
    c->winch = false; // Preserve steering, brakes, gravity and an incoming tow.
}
int burn(Account *a, Meter *m, const Truck *truck, float metres, float throttle, float dt) {
    if (!a->tank || truck->tipped || dt <= 0) return 0;
    float gas = fabsf(throttle);
    if (!gas && !truck->winching) return 0;
    // 60 m per litre before grade, rig and throttle costs. Even with
    // spinning tyres against a rock the engine still uses a little.
    float load = .80f + rig_spec(truck->rig)->mass / 9000.f;
    if (truck->kit & KIT_CARGO) load += .1f;
    float distance = gas && !truck->towed && !truck->airborne ? fminf(metres, 40 * dt) : 0;
    float grade = fmaxf(0, copysignf(1, throttle) * truck->grade);
    m->used += load * (distance * (100.f / 60.f + fminf(1, grade) * 1.4f) +
                       dt * (gas * 1.45f + (truck->winching ? 3 : 0)));
    int debit = (int)m->used;
    m->used -= debit;
    a->tank = debit < a->tank ? a->tank - debit : 0;
    if (!a->tank) m->used = 0;
    m->road += distance;
    int d = (int)m->road;
    if (!d) return 0;
    m->road -= d;
    for (int i = 0; i < JOB_COUNT - 1; ++i)
        a->repeat[i] = d < a->repeat[i] ? a->repeat[i] - d : 0;
    if (a->delivery && a->haul < HAUL_MIN) a->haul = d < HAUL_MIN - a->haul ? a->haul + d : HAUL_MIN;
    a->metres += d;
    if (a->metres < 1000) return 0;
    a->metres -= 1000;
    deposit(a, MILE_PAY);
    return MILE_PAY;
}

// Quote and commit use exactly the same checks. One credit buys up to a
// litre, and a nearly empty wallet buys a partial fill rather than failing.
Quote service(Account *a, enum Service op, int station, bool at_pump, bool commit) {
    Account next = *a;
    int cost = 0, amount = 0;
#define DENY(s)                                                                                         \
    return (Quote) {                                                                                    \
        .error = s                                                                                      \
    }
    if (!at_pump && op != USE_CAN && op != CALL_OUT && op != END_RUN) DENY("Park at a pump first.");
    switch (op) {
    case FILL_TANK:
    case FILL_CANS: {
        if (op == FILL_CANS && !a->cans) DENY("Buy an empty can first.");
        uint16_t *target = op == FILL_TANK ? &next.tank : &next.reserve;
        amount = (op == FILL_TANK ? FUEL_MAX : a->cans * CAN_MAX) - *target;
        if (!amount) DENY("Already full.");
        if (!a->cash) DENY("No cash. Earn money on a trip.");
        if ((unsigned)amount > a->cash * 100) amount = a->cash * 100;
        cost = (amount + 99) / 100;
        *target += amount;
        break;
    }
    case BUY_CAN:
        if (a->cans >= CAN_COUNT) DENY("All three cans fitted.");
        if (a->cash < CAN_PRICE) DENY("An empty can costs $40.");
        cost = CAN_PRICE;
        next.cans++;
        break;
    case USE_CAN:
        if (!a->reserve) DENY("Fill your cans at a pump.");
        amount = FUEL_MAX - a->tank;
        if (!amount) DENY("Tank full.");
        if (amount > CAN_MAX) amount = CAN_MAX;
        if (amount > a->reserve) amount = a->reserve;
        next.tank += amount;
        next.reserve -= amount;
        break;
    case CALL_OUT:
        if (a->reserve || a->tank) DENY("Only when out of fuel.");
        // Last resort, even with an empty wallet. Cannot stockpile or sell.
        cost = a->cash < 45 ? a->cash : 45;
        next.tank = amount = 500;
        break;
    case START_RUN:
        if (a->delivery) DENY("Finish the current fuel run first.");
        if (a->reserve < CAN_MAX) DENY("Bring 10 L in your cans.");
        next.destination = station + 1;
        next.delivery = 1;
        next.haul = 0;
        break;
    case DROP_OFF:
        if (!a->delivery || station != a->destination) DENY("Go to the marked pump.");
        if (a->haul < HAUL_MIN) DENY("Drive the route to earn the fee.");
        if (a->reserve < CAN_MAX) DENY("Need 10 L in your cans.");
        next.reserve -= CAN_MAX;
        deposit(&next, RUN_PAY);
        next.delivery = next.haul = 0;
        break;
    case END_RUN:
        if (!a->delivery) DENY("No active fuel run.");
        next.delivery = next.haul = 0;
        break;
    default:
        DENY("No such service.");
    }
#undef DENY
    next.cash -= cost;
    if (commit) *a = next;
    return (Quote){amount, cost, NULL};
}
