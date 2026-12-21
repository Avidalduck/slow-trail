#include "board.h"
#include "model.h"
#include "weather.h"
#include "ui.h"
#include <stdio.h>
static int count(int page) {
    return page == TRIPS ? JOB_COUNT : 6;
}
int board_input(Board *b, uint32_t down, float dt) {
    if ((down & (KEY_START | KEY_B)) || tap(232, 204, 82, 30)) return CLOSE;
    int page = b->page;
    for (int i = 0; i < 3; i++)
        if (tap(i * 106, 0, 106, 27)) page = i;
    if (down & KEY_L) page = (page + 2) % 3;
    if (down & KEY_R) page = (page + 1) % 3;
    if (page != b->page) {
        b->page = page;
        b->row = 0;
        b->turn = .83f;
    }
    if (down & KEY_DUP) b->row = (b->row + count(page) - 1) % count(page);
    if (down & KEY_DDOWN) b->row = (b->row + 1) % count(page);
    if (page == GARAGE) {
        u32 held = hidKeysHeld();
        b->turn += dt * ((held & KEY_DLEFT) ? -2.5f : (held & KEY_DRIGHT) ? 2.5f : .34f);
    }
    for (int i = 0; i < count(page); i++)
        if (tap(5, 30 + 22 * i, 310, 22)) b->row = i;
    if ((down & KEY_A) || tap(6, 204, 220, 30)) return START_JOB + page;
    return STAY;
}
static bool fitted(const Logbook *book, int i) {
    return i < RIG_COUNT ? book->rig == i : !!(book->kit & (1u << (i - RIG_COUNT)));
}
void board_draw(const Board *b, const Trip *t, const Logbook *book, const Truck *car, bool guest,
                float day, const char *msg) {
    static const char *const pages[] = {"L   Trips", "Garage", "Atlas   R"};
    static const char *const info[] = {"Load at the gold pin. Deliver to the mine.",
                                       "Park 4 to 23 m away. Hold Y to right the truck.",
                                       "Find the bridge, falls, cave and wild camp.",
                                       "Frame a rare or legendary animal. Press A.",
                                       "Take the high spur. Park together at the tower.",
                                       "Drive without an active expedition."};
    static const char *const specs[] = {
        "1,800 kg   /   Balanced all-rounder",        "1,480 kg   /   Light with tighter turns",
        "2,120 kg   /   More torque, slower to turn", "+5 cm clearance, more grip on loose ground",
        "+11.5 cm clearance, easier to roll",         "32 m winch cable, quick loading, top heavy"};
    char line[96], action[64], note[96];
    int n = badge_count(book), p = b->page, k = b->row;
    C2D_DrawRectSolid(0, 0, .1f, 320, 27, INK);
    for (int i = 0; i < 3; i++)
        button(i * 106, 0, 106, 27, pages[i], i == p ? GOLD : INK, i == p ? INK : PAPER);
    for (int i = 0; i < count(p); i++) {
        const char *title;
        if (p == TRIPS) {
            int j = (i + 1) % JOB_COUNT;
            title = jobs[j];
            const char *status = j && active_trip(&t->state) && t->state.job == j ? "ACTIVE"
                                 : !j                                             ? ""
                                 : book->badges & (1u << i)                       ? "DONE"
                                                                                  : "OPEN";
            snprintf(line, sizeof line, "%s", status);
        } else if (p == GARAGE) {
            title = parts[i];
            if (n < cost(i))
                snprintf(line, sizeof line, "%d / %d", n, cost(i));
            else
                snprintf(line, sizeof line, "%s", fitted(book, i) ? "FITTED" : "READY");
        } else {
            Site s = site_at(i, district(car->z));
            title = places[i];
            snprintf(line, sizeof line, "%s%.0f m", book->sites & (1 << i) ? "Seen   " : "",
                     hypotf(car->x - s.x, car->z - s.z));
        }
        int y = 30 + 22 * i;
        if (k == i) C2D_DrawRectSolid(6, y, .30f, 308, 21, INK);
        label(12, y + 2, 182, .48f, k == i ? PAPER : INK, title, false);
        label(200, y + 3, 110, .41f, k == i ? GOLD : RUST, line, true);
    }
    if (p == TRIPS) {
        snprintf(action, sizeof action, "%s",
                 guest                                               ? "Host selects trips"
                 : k == 5                                            ? "A    End trip"
                 : (t->state.job == k + 1 && active_trip(&t->state)) ? "A    Continue"
                                                                     : "A    Set out");
        snprintf(note, sizeof note, "%s", info[k]);
        snprintf(line, sizeof line, "%d / 5 badges    %s", n,
                 n == 5 ? "Garage complete" : "Each new badge unlocks gear");
    } else if (p == GARAGE) {
        snprintf(action, sizeof action, "%s",
                 n < cost(k)       ? "Locked    /    Earn badges"
                 : k < 3           ? "A    Select"
                 : fitted(book, k) ? "A    Remove"
                                   : "A    Fit");
        snprintf(note, sizeof note, "%s", specs[k]);
        snprintf(line, sizeof line, "%d / 5 badges    Left / Right rotates preview", n);
    } else {
        snprintf(action, sizeof action, "%s", b->pin == k ? "A    Clear pin" : "A    Pin on map");
        Site s = site_at(k, district(car->z));
        float alt = world_height(s.x, s.z);
        Weather w = weather_at(day, alt, world_seed()),
                next = weather_at(fmodf(day + 60.f / DAY_SECONDS, 1), alt, world_seed());
        snprintf(note, sizeof note, "%dm    %s now    %s in 1 min", (int)alt, w.name, next.name);
        snprintf(line, sizeof line, "%d / 6 visited   /   Pins show during free drive",
                 __builtin_popcount(book->sites));
    }
    label(9, 164, 302, .46f, msg ? RUST : INK, msg ? msg : note, false);
    label(9, 182, 302, .41f, RUST, line, false);
    button(6, 204, 220, 30, action, INK, GOLD);
    button(232, 204, 82, 30, "B  Back", RUST, PAPER);
}
int showroom(Vtx *v, const Board *b, const Truck *car, int slot) {
    Truck t = {.x = car->x,
               .z = car->z,
               .y = world_height(car->x, car->z) + 4,
               .yaw = b->turn,
               .lights = true,
               .steer = .43f,
               .rig = car->rig,
               .parts = car->parts,
               .kit = car->kit & ~KIT_CARGO};
    if (b->row < RIG_COUNT)
        t.rig = b->row;
    else
        t.kit |= 1u << (b->row - RIG_COUNT);
    float x = t.x - world_origin_x(), z = t.z - world_origin_z(),
          y = t.y - .02f - lift_height(t.kit) - tyre_radius(t.kit) + .42f;
    int n = truck_model(v, &t, slot, false);
    for (int i = 0; i < 32; i++) {
        float a = i * .19634954f, aa = a + .19634954f;
        float rx = 3.9f * cosf(a), rz = 3.9f * sinf(a), sx = 3.9f * cosf(aa), sz = 3.9f * sinf(aa);
        n = mesh_tri(v, n, MODEL_CAP, x, y, z, x + rx, y, z + rz, x + sx, y, z + sz, .22f, .32f, .31f,
                     1);
        n = mesh_quad(v, n, MODEL_CAP, x + rx, y, z + rz, x + sx, y, z + sz, x + sx, y - .17f, z + sz,
                      x + rx, y - .17f, z + rz, .86f, .60f, .24f, 1);
        n = mesh_tri(v, n, MODEL_CAP, x, y + .006f, z, x + .43f * rx, y + .006f, z + .43f * rz,
                     x + .43f * sx, y + .006f, z + .43f * sz, .14f, .21f, .22f, 1);
    }
    return n;
}
