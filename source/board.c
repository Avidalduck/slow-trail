#include "board.h"
#include "model.h"
#include "weather.h"
#include "ui.h"
#include <stdio.h>
static int count(int page) {
    return page == AWARDS ? AWARD_COUNT : page == TRIPS ? JOB_COUNT : 6;
}
int board_input(Board *b, uint32_t down, float dt) {
    if ((down & (KEY_START | KEY_B)) || tap(232, 204, 82, 30)) return CLOSE;
    int page = b->page;
    for (int i = 0; i < BOARD_PAGES; i++)
        if (tap(i * 80, 0, 80, 27)) page = i;
    if (down & KEY_L) page = (page + BOARD_PAGES - 1) % BOARD_PAGES;
    if (down & KEY_R) page = (page + 1) % BOARD_PAGES;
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
    if (page == AWARDS) {
        b->turn += dt * .47f;
        if ((down & (KEY_DLEFT | KEY_DRIGHT)) || tap(6, 182, 308, 21)) {
            int next = (b->row / 6 + (down & KEY_DLEFT ? 2 : 1)) % 3;
            b->row = next * 6 + b->row % (next == 2 ? 3 : 6);
        }
    }
    for (int i = 0; i < 6; i++)
        if (tap(5, 30 + 22 * i, 310, 22) && (b->row / 6) * 6 + i < count(page))
            b->row = (b->row / 6) * 6 + i;
    if ((down & KEY_A) || tap(6, 204, 220, 30)) return START_JOB + page;
    return STAY;
}
static bool fitted(const Logbook *book, int i) {
    return i < RIG_COUNT ? book->rig == i : !!(book->kit & (1u << (i - RIG_COUNT)));
}
static void awards_draw(const Logbook *book, const Challenges *c, int k, const char *msg) {
    char line[48];
    int first = k / 6 * 6;
    for (int i = first; i < first + 6 && i < AWARD_COUNT; i++) {
        const Achievement *a = award_info(c, i);
        int y = 30 + 22 * (i - first);
        bool selected = i == k;
        u32 text = selected ? PAPER : INK, accent = selected ? GOLD : RUST;
        unsigned bit = 1u << i;
        if (selected) C2D_DrawRectSolid(6, y, .30f, 308, 21, INK);
        unsigned rgb = finish_rgb(bit);
        C2D_DrawRectSolid(11, y + 5, .32f, 11, 11, selected ? GOLD : INK);
        C2D_DrawRectSolid(12, y + 6, .33f, 9, 9, hud_rgb(rgb >> 16, rgb >> 8, rgb));
        label(28, y + 2, 114, .46f, text, a->name, false);
        label(144, y + 3, 65, .40f, text, a->tier, true);
        if (book->earned & bit)
            label(210, y + 3, 101, .40f, accent, book->livery & bit ? "FITTED" : "EARNED", true);
        else {
            snprintf(line, sizeof line, "%u / %u", c->progress[i], a->target);
            label(211, y, 98, .40f, text, line, true);
            C2D_DrawRectSolid(218, y + 16, .32f, 84, 2, HAZE);
            if (c->progress[i])
                C2D_DrawRectSolid(218, y + 16, .33f, 84.f * c->progress[i] / a->target, 2, accent);
        }
    }
    label(9, 164, 302, .46f, msg ? RUST : INK, msg ? msg : award_info(c, k)->goal, false);
    if (first == LOCAL_TRACK) {
        static const char *const names[] = {"PINE VALLEY", "REDROCK CANYON", "FROST RIDGE"};
        C2D_DrawRectSolid(6, 106, .3f, 308, 44, HAZE);
        label(10, 109, 300, .47f, INK, names[c->region], true);
        label(10, 129, 300, .4f, RUST, "Exclusive to this world", true);
    }
    snprintf(line, sizeof line, "Left / Right    Page %d of 3", k / 6 + 1);
    label(9, 183, 302, .42f, RUST, line, true);
    unsigned bit = 1u << k;
    const char *action = !(book->earned & bit) ? "Locked"
                         : book->livery & bit  ? "A    Remove"
                                               : "A    Fit reward";
    button(6, 204, 220, 30, action, book->earned & bit ? INK : HAZE, book->earned & bit ? GOLD : INK);
    button(232, 204, 82, 30, "B  Back", RUST, PAPER);
}

void board_draw(const Board *b, const Trip *t, const Logbook *book, const Truck *car, bool guest,
                float day, const char *msg, const Challenges *c) {
    static const char *const pages[] = {"L   Trips", "Garage", "Atlas", "Awards  R"};
    static const char *const info[] = {"Load at the gold pin. Follow it to the drop-off.",
                                       "Park 4 to 23 m away. Hold Y to right the truck.",
                                       "Visit four landmarks. Follow the diamond.",
                                       "Frame a rare or legendary animal. Press A.",
                                       "Take the high spur. Park together at the top.",
                                       "Drive without an active expedition."};
    static const char *const specs[] = {
        "1,800 kg   /   Balanced all-rounder",        "1,480 kg   /   Light with tighter turns",
        "2,120 kg   /   More torque, slower to turn", "+5 cm clearance, more grip on loose ground",
        "+11.5 cm clearance, easier to roll",         "32 m winch cable, quick loading, top heavy"};
    char line[96], action[64], note[96];
    int n = badge_count(book), p = b->page, k = b->row;
    C2D_DrawRectSolid(0, 0, .1f, 320, 27, INK);
    for (int i = 0; i < BOARD_PAGES; i++)
        button(i * 80, 0, 80, 27, pages[i], i == p ? GOLD : INK, i == p ? INK : PAPER);
    if (p == AWARDS) {
        awards_draw(book, c, k, msg);
        return;
    }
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
            title = place_title(i);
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
               .livery = car->livery,
               .kit = car->kit & ~KIT_CARGO};
    if (b->page == AWARDS)
        t.livery = preview_reward(t.livery, 1u << b->row);
    else if (b->row < RIG_COUNT)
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
