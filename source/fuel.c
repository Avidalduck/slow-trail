#include "fuel.h"
#include "ui.h"
#include <stdio.h>

static int count(int tab, const Account *a) {
    return tab == RUN_TAB ? (a->delivery ? 2 : 1) : 4;
}
static int option(const Fuel *f, const Account *a, const Truck *t, int self, int i) {
    if (f->tab == RUN_TAB) return !a->delivery ? START_RUN : i == 0 ? DROP_OFF : END_RUN;
    if (f->tab == CREW_TAB) return i == 0 ? USE_CAN : GIVE + i + (i >= self);
    if (i == 3) return PIN_PUMP;
    if (!i && !a->tank && !a->reserve && (!at_station(t) || !a->cash)) return CALL_OUT;
    return i; // fill, buy a can, fill cans
}
int fuel_input(Fuel *f, const Account *a, const Truck *t, int self, uint32_t down) {
    if ((down & (KEY_B | KEY_START)) || tap(230, 204, 85, 31)) return FUEL_BACK;
    int tab = f->tab, old = f->row;
    for (int i = 0; i < 3; i++)
        if (tap(106 * i, 0, 108, 28)) tab = i;
    if (down & KEY_L) tab = (tab + 2) % 3;
    if (down & KEY_R) tab = (tab + 1) % 3;
    if (tab != f->tab) {
        f->tab = tab;
        f->row = 0;
        f->confirm = false;
    }
    int size = count(tab, a);
    f->row %= size;
    if (down & KEY_DUP) f->row = (f->row + size - 1) % size;
    if (down & KEY_DDOWN) f->row = (f->row + 1) % size;
    for (int i = 0; i < size; i++)
        if (tap(5, 80 + i * 24, 310, 24)) f->row = i;
    if (old != f->row) f->confirm = false;
    if (!(down & KEY_A) && !tap(5, 204, 220, 31)) return FUEL_IDLE;
    int op = option(f, a, t, self, f->row);
    if ((op == CALL_OUT || op == END_RUN) && !f->confirm) {
        f->confirm = true;
        return FUEL_IDLE;
    }
    f->confirm = false;
    return op;
}

void fuel_meter(const Account *a, bool here) {
    char text[28];
    bool low = a->tank <= FUEL_MAX / 4;
    u32 back = low ? RUST : here ? GOLD : INK;
    C2D_DrawRectSolid(197, 85, .32f, 117, 28, back);
    snprintf(text, sizeof text, "%s   %.2f L",
             !a->tank ? "EMPTY"
             : low    ? "LOW"
             : here   ? "PUMP"
                      : "FUEL",
             a->tank / 100.);
    label(201, 86, 109, .43f, here && !low ? INK : PAPER, text, true);
    C2D_DrawRectSolid(203, 104, .34f, 105, 4, low ? INK : HAZE);
    if (a->tank)
        C2D_DrawRectSolid(203, 104, .35f, fmaxf(1, 105.f * a->tank / FUEL_MAX), 4,
                          low    ? PAPER
                          : here ? INK
                                 : GOLD);
    for (int j = 1; j < 4; j++)
        C2D_DrawRectSolid(203 + 26 * j, 104, .36f, 1, 4, back);
}
static void gauge(int x, int w, const char *name, int amount, int capacity) {
    char line[44];
    snprintf(line, sizeof line, "%s  %.2f / %d L", name, amount / 100., capacity / 100);
    label(x, 31, w, .43f, INK, line, false);
    C2D_DrawRectSolid(x, 51, .31f, w, 6, HAZE);
    if (amount && capacity)
        C2D_DrawRectSolid(x, 51, .32f, w * (float)amount / capacity, 6,
                          amount * 4 <= capacity ? RUST : SEA);
}

void fuel_draw(const Fuel *f, const Account *a, const Truck *t, int self, const NetPose *peers[],
               const char *msg) {
    const char *tabs[] = {"L   Station", "Cans + crew", "Fuel run   R"};
    for (int i = 0; i < 3; i++)
        button(106 * i, 0, i == 2 ? 108 : 106, 27, tabs[i], f->tab == i ? GOLD : INK,
               f->tab == i ? INK : PAPER);
    int here = at_station(t), index = station_index(t->z);
    int left = f->pour ? f->amount * (1 - fminf(1, fmaxf(0, 2 * f->pour - .5f))) : 0;
    int tank = a->tank, spare = a->reserve;
    if (f->sent)
        spare += left;
    else if (f->action == FILL_CANS)
        spare -= left;
    else {
        if (f->action == USE_CAN) spare += left;
        tank -= left;
    }
    gauge(8, 116, "Tank", tank, FUEL_MAX);
    gauge(132, 119, "Cans", spare, a->cans * CAN_MAX);
    char line[80], note[84] = "", action[52] = "A   Select";
    snprintf(line, sizeof line, "$%u", (unsigned)a->cash);
    label(253, 34, 62, .53f, INK, line, true);
    Site dest = station_at(index);
    float d = hypotf(t->x - dest.x, t->z - dest.z);
    if (here)
        snprintf(line, sizeof line, "Pump %d    /    $1 per L    /    %u of 3 cans", index,
                 (unsigned)a->cans);
    else
        snprintf(line, sizeof line, "Pump %.0f m    /    ~%.1f km on road    /    %d cans", d,
                 a->tank * .00055, a->cans);
    label(8, 60, 304, .41f, RUST, line, true);
    int rows = count(f->tab, a);
    for (int i = 0; i < rows; i++) {
        int op = option(f, a, t, self, i), y = 80 + 24 * i;
        bool focus = i == f->row;
        const char *name = NULL, *help = "Stop at a pump to use this service.";
        char title[48], hint[72];
        if (op >= GIVE) {
            int j = op - GIVE;
            const NetPose *p = peers[j];
            snprintf(title, sizeof title, "Give to P%d", j);
            name = title;
            if (p) {
                float dist = hypotf(hypotf(t->x - p->x, t->z - p->z), t->y - p->y);
                snprintf(line, sizeof line, "%.1f m    %.2f / 40 L", dist, p->fuel / 100.);
            } else
                snprintf(line, sizeof line, "No contact");
            help = "Park both trucks within 8 m. Send up to 10 L.";
        } else if (op == PIN_PUMP) {
            name = "Pump locator";
            snprintf(line, sizeof line, "%s", f->pin ? "On" : "Off");
            help = "Follow the blue pump on the map.";
        } else {
            static const char *const names[] = {"Fill truck",      "Buy 10 L can",   "Fill spare cans",
                                                "Refuel my truck", "Roadside fuel",  "Take fuel run",
                                                "Deliver 10 L",    "Cancel fuel run"};
            name = names[op];
            Account check = *a;
            Quote q = service(&check, op, index, here, false);
            if (op == START_RUN || op == DROP_OFF || op == END_RUN) {
                if (op == END_RUN)
                    snprintf(line, sizeof line, "Keep fuel");
                else
                    snprintf(line, sizeof line, "+$%d", RUN_PAY);
                help =
                    op == END_RUN ? "Ends only your personal delivery." : "Carry 10 L to the next pump.";
                if (q.error) help = q.error;
            } else if (op == BUY_CAN) {
                snprintf(line, sizeof line, "$%d   empty", CAN_PRICE);
                if (here) help = "Add a can, then fill it below.";
            } else if (op == USE_CAN) {
                int give = FUEL_MAX - a->tank;
                if (give > a->reserve) give = a->reserve;
                if (give > CAN_MAX) give = CAN_MAX;
                snprintf(line, sizeof line, "+%.2f L", give / 100.);
                help = "Use up to 10 L. Keep any fuel left over.";
            } else if (op == CALL_OUT) {
                snprintf(line, sizeof line, "5 L    $%d", q.cost);
                help = "Emergency drop. Costs up to $45.";
            } else {
                int room = op == FILL_TANK ? FUEL_MAX - a->tank : a->cans * CAN_MAX - a->reserve;
                if (!room)
                    snprintf(line, sizeof line, "%s", op == FILL_CANS && !a->cans ? "No cans" : "Full");
                else if (here && !q.error)
                    snprintf(line, sizeof line, "+%.2f L   $%d", q.amount / 100., q.cost);
                else
                    snprintf(line, sizeof line, "%.2f L space", room / 100.);
                if (here) help = "One credit buys up to one litre.";
            }
            if (here && q.error) help = q.error;
        }
        if (focus) {
            if ((op == FILL_TANK || op == FILL_CANS || op == BUY_CAN) && !here) {
                snprintf(hint, sizeof hint, "Park near a blue pump. Closest is %.0f m.", d);
                help = hint;
            }
            snprintf(note, sizeof note, "%s", help);
            snprintf(action, sizeof action, "A    %s", f->confirm ? "Confirm" : name);
        }
        C2D_DrawRectSolid(6, y, .30f, 308, 22, focus ? INK : HAZE);
        label(13, y + 2, 151, .47f, focus ? PAPER : INK, name, false);
        label(167, y + 3, 140, .43f, focus ? GOLD : INK, line, true);
    }
    if (f->tab == RUN_TAB) {
        if (a->delivery) {
            Site target = station_at(a->destination);
            snprintf(line, sizeof line, "Next pump %d     /     %.0f m away", a->destination,
                     hypotf(t->x - target.x, t->z - target.z));
            label(9, 134, 302, .47f, INK, line, true);
            snprintf(line, sizeof line, "Driven   %d / %d m    /    Deliver from cans", a->haul,
                     HAUL_MIN);
            label(9, 155, 302, .41f, RUST, line, true);
        } else {
            label(8, 111, 304, .44f, INK, "Bring 10 L in cans to the next pump.", true);
            label(8, 132, 304, .43f, INK, "Drive at least 450 m. Keep your trip active.", true);
            snprintf(line, sizeof line, "Mileage bonus    %d / 1000 m    +$%d", a->metres, MILE_PAY);
            label(8, 155, 304, .42f, RUST, line, true);
        }
    }
    if (f->pour) {
        snprintf(action, sizeof action, "%s    %.1f L", f->sent ? "Sharing fuel" : "Filling",
                 (f->amount - left) / 100.);
    } else if (transfer_busy(&f->exchange))
        snprintf(action, sizeof action, "Waiting for convoy");
    label(7, 180, 306, .435f, msg ? RUST : INK, msg ? msg : note, true);
    button(6, 204, 219, 30, action, f->confirm ? RUST : INK, f->confirm ? PAPER : GOLD);
    button(230, 204, 84, 30, "B  Back", RUST, PAPER);
}
