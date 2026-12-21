#include "title.h"
#include "ui.h"
#include <math.h>
#include <stdio.h>

/* A three-colour set of trail posters. Draw with the same primitive batch
 * as the dashboard so the title needs neither textures nor a loaded world. */
typedef struct {
    const char *name;
    unsigned sky, horizon, distant, shade, light, middle, foreground;
} Poster;
static const Poster posters[WORLD_COUNT] = {
    {"Pine Valley", 0xf6af61, 0xffedb4, 0xe59d68, 0x617f71, 0x9ba174, 0x356561, 0x153837},
    {"Redrock Canyon", 0xed875d, 0xffd388, 0xe5854b, 0xac4740, 0xd8663a, 0x78383e, 0x392632},
    {"Frost Ridge", 0x76bbd4, 0xffecd2, 0x97afb9, 0x54779c, 0xbad3db, 0x355875, 0x162e47}};
static u32 rgb(unsigned c) {
    return hud_rgb(c >> 16, c >> 8, c);
}
static void rect(int x, int y, int w, int h, u32 ink) {
    C2D_DrawRectSolid(x, y, .4f, w, h, ink);
}
static void triangle(int x, int y, int u, int v, int a, int b, u32 ink) {
    C2D_DrawTriangle(x, y, ink, u, v, ink, a, b, ink, .4f);
}
static void line(int x, int y, int u, int v, int width, u32 ink) {
    C2D_DrawLine(x, y, ink, u, v, ink, width, .4f);
}
static void disc(int x, int y, int r, u32 ink) {
    C2D_DrawCircleSolid(x, y, .4f, r, ink);
}
static void fir(int x, int y, int h, u32 ink) {
    rect(x - h / 24, y - h / 2, 1 + h / 12, h / 2, ink);
    for (int i = 0; i < 3; i++) {
        int w = h * (4 + i) / 30, edge = y - h * (7 - 3 * i) / 12;
        triangle(x - w, edge, x, y - h + i * h / 5, x + w, edge, ink);
    }
}
static void crag(int x, int y, int w, int h, u32 dark, u32 sun) {
    int neck = w / 3;
    rect(x - neck, y, 2 * neck, h, dark);
    rect(x - neck, y, neck - 1, h, sun);
    triangle(x - w, y + h, x - neck, y + 2, x - neck, y + h, sun);
    triangle(x + neck, y + h, x + neck, y + h / 3, x + w, y + h, dark);
    rect(x - neck, y, w / 2, 2, PAPER);
}
static void peak(int x, int y, int w, int h, u32 dark, u32 sun, bool snow) {
    triangle(x - w, y + h, x, y, x + w, y + h, dark);
    triangle(x - w, y + h, x, y, x - w / 5, y + h, sun);
    if (snow) {
        int line = y + h / 3;
        triangle(x - w / 3, line, x, y, x + w / 3, line, PAPER);
        triangle(x - w / 3, line, x - w / 10, y + h / 4, x - w / 2, y + h / 2, PAPER);
        triangle(x - w / 6, line, x + w / 6, line, x - w / 10, y + h / 2, PAPER);
    }
}

static void truck(u32 ink) {
    const u32 paint = rgb(0xf07735), glass = rgb(0x34494b);
    rect(223, 172, 8, 17, ink);
    rect(229, 161, 46, 29, ink);
    triangle(275, 161, 288, 181, 275, 181, ink);
    rect(227, 177, 78, 15, ink);
    rect(224, 188, 85, 6, ink);
    rect(231, 162, 42, 15, PAPER);
    triangle(273, 162, 285, 178, 273, 178, PAPER);
    rect(234, 164, 12, 11, glass);
    rect(249, 164, 11, 11, glass);
    rect(263, 164, 9, 11, glass);
    triangle(272, 164, 280, 175, 272, 175, glass);
    rect(229, 177, 74, 12, paint);
    rect(230, 177, 71, 2, GOLD);
    rect(299, 180, 5, 5, PAPER);
    rect(230, 180, 4, 4, RUST);
    rect(253, 181, 5, 2, ink);
    rect(265, 180, 6, 2, ink);
    rect(261, 177, 1, 12, RUST);
    rect(276, 173, 6, 4, ink);
    rect(232, 157, 43, 3, ink);
    rect(235, 152, 23, 6, ink);
    rect(236, 151, 22, 3, paint);
    rect(260, 153, 10, 4, HAZE);
    line(231, 162, 227, 143, 1, ink);
    for (int x = 243; x <= 291; x += 48) {
        disc(x, 192, 11, ink);
        disc(x, 192, 6, rgb(0x9a9b83));
        disc(x, 192, 3, ink);
    }
}

static void poster(int index, float t) {
    const Poster *p = &posters[index];
    u32 sky = rgb(p->sky), horizon = rgb(p->horizon), far = rgb(p->distant);
    u32 dark = rgb(p->shade), light = rgb(p->light), mid = rgb(p->middle), near = rgb(p->foreground);
    C2D_DrawRectangle(0, 0, .18f, 400, 159, sky, sky, horizon, horizon);
    int drift = (int)(9 * sinf(t * .24f));
    disc(313, 70, 39, rgb(0xfff3c9));
    for (int i = 0; i < 3; i++) {
        int x = (i == 0 ? 258 : i == 1 ? 328 : 109) + drift, y = i == 0 ? 58 : i == 1 ? 76 : 98;
        rect(x, y, 61, 2, horizon);
        rect(x + 9, y - 2, 31, 2, horizon);
        rect(x - 15, y, 11, 2, horizon);
    }
    for (int i = 0; i < 3; i++) {
        int x = 247 + i * 11 - drift, y = 35 + (i == 1 ? -6 : 0), flap = (int)(sinf(2 * t + i) * 2 - 2);
        line(x - 4, y + flap, x, y, 1, near);
        line(x, y, x + 4, y + flap, 1, near);
    }
    for (int i = 0; i < 10; i++) {
        int y = 78 + (i * 23) % 42;
        peak(i * 47, y, 59, 160 - y, far, far, false);
    }
    if (index == 1) {
        crag(49, 95, 51, 67, dark, light);
        crag(73, 86, 24, 76, dark, light);
        crag(150, 109, 32, 53, dark, light);
        crag(265, 85, 35, 77, dark, light);
        crag(289, 98, 21, 64, dark, light);
        crag(377, 46, 56, 116, dark, light);
    } else {
        peak(56, 86, 110, 78, dark, light, index == 2);
        peak(119, 105, 86, 59, dark, light, index == 2);
        peak(249, 80, 114, 84, dark, light, index == 2);
        peak(347, 58, 126, 106, dark, light, index == 2);
    }
    rect(0, 147, 400, 94, light);
    triangle(0, 109, 202, 152, 0, 183, mid);
    triangle(400, 87, 164, 168, 400, 181, mid);
    rect(0, 162, 400, 78, mid);
    /* Switchbacks taper into the saddle. */
    static const int trail[][3] = {{179, 146, 2},  {216, 152, 4},  {138, 163, 7}, {201, 171, 10},
                                   {100, 192, 18}, {158, 205, 33}, {47, 240, 56}};
    for (int i = 1; i < 7; i++) {
        const int *a = trail[i - 1], *b = trail[i];
        triangle(a[0], a[1], a[0] + a[2], a[1], b[0], b[1], horizon);
        triangle(a[0] + a[2], a[1], b[0] + b[2], b[1], b[0], b[1], horizon);
    }
    if (index != 1) {
        for (int x = 0; x < 160; x += 6) {
            int h = 9 + (x * 19) % 16;
            fir(x, 148 - x / 16, h, mid);
            fir(400 - x, 151 - x / 11, h + 3, mid);
        }
    }
    triangle(0, 166, 133, 240, 0, 240, near);
    triangle(52, 240, 220, 200, 400, 240, near);
    rect(219, 201, 181, 39, near);
    triangle(304, 201, 400, 157, 400, 201, near);
    if (index == 1) {
        crag(15, 113, 48, 90, near, mid);
        crag(383, 100, 34, 90, near, mid);
    } else {
        fir(14, 204, 110, near);
        fir(46, 211, 70, near);
        fir(74, 218, 43, near);
        fir(365, 189, 65, near);
        fir(393, 178, 101, near);
    }
    truck(near);
    /* Hand-lettered condensed trail sign, sheared one pixel per row. */
    static const u8 type[][7] = {{15, 24, 24, 14, 3, 3, 30},   {24, 24, 24, 24, 24, 24, 31},
                                 {31, 27, 27, 27, 27, 27, 31}, {17, 17, 17, 21, 21, 31, 27},
                                 {31, 6, 6, 6, 6, 6, 6},       {30, 27, 27, 30, 28, 30, 27},
                                 {14, 27, 27, 27, 31, 27, 27}, {15, 6, 6, 6, 6, 6, 15}};
    static const int letters[] = {0, 1, 2, 3, 4, 5, 6, 7, 1};
    for (int i = 0; i < 9; i++)
        for (int r = 0; r < 7; r++) {
            int bits = type[letters[i]][r];
            for (int col = 0; col < 5; col++)
                if (bits & (16 >> col))
                    rect(24 + i * 23 + (i >= 4 ? 12 : 0) + col * 4 - r, 23 + r * 5, 4, 5, near);
        }
    rect(19, 70, 16, 2, near);
    label(42, 61, 183, .45f, near, "T H R E E    W O R L D S    /    8.0", false);
}

static void stamp(int i, int y) {
    const Poster *p = &posters[i];
    u32 dark = rgb(p->middle), light = rgb(p->light);
    rect(17, y, 58, 37, rgb(p->sky));
    disc(59, y + 10, 7, PAPER);
    if (i == 1) {
        crag(31, y + 8, 13, 25, dark, light);
        crag(45, y + 15, 9, 18, dark, light);
    } else {
        peak(41, y + 6, 23, 27, dark, light, i == 2);
        peak(58, y + 17, 16, 16, dark, light, i == 2);
    }
    rect(17, y + 32, 58, 5, dark);
    if (!i) fir(29, y + 35, 29, rgb(p->foreground));
}

enum { FIRST_ROW = 35, ROW_HEIGHT = 52 };
static void choices(const WorldSlot *slots, int focus, bool error) {
    rect(0, 0, 320, 29, INK);
    label(12, 4, 235, .56f, PAPER, "CHOOSE A WORLD", false);
    label(237, 6, 75, .43f, GOLD, "Up / Down", true);
    for (int i = 0; i < WORLD_COUNT; i++) {
        int y = FIRST_ROW + i * ROW_HEIGHT;
        bool active = focus == i;
        u32 accent = active ? GOLD : INK;
        rect(9, y, 302, 47, active ? INK : rgb(0xe6dfc5));
        if (active) rect(9, y, 4, 47, GOLD);
        stamp(i, y + 5);
        label(85, y + 4, 189, .56f, active ? PAPER : INK, posters[i].name, false);
        const SaveData *s = &slots[i].save;
        char desc[64];
        const char *detail = "Empty";
        if (slots[i].status == SAVE_BLOCKED)
            detail = "Check SD card";
        else if (slots[i].status == SAVE_RECOVERED)
            detail = "Resume from backup";
        else if (slots[i].status == SAVE_READY) {
            snprintf(desc, sizeof desc, "%.2f km    /    %d camp%s", s->distance * .001f, s->cabin_count,
                     s->cabin_count == 1 ? "" : "s");
            detail = desc;
        }
        label(85, y + 25, 191, .43f, accent, detail, false);
        char number[] = {'0', '1' + i, 0};
        label(276, y + 10, 28, .59f, accent, number, true);
    }
    if (error) label(4, 189, 312, .4f, RUST, "Could not open world. Check the SD card.", true);
    int y = error ? 207 : 198;
    button(9, y, 93, 234 - y, "B    Exit", HAZE, INK);
    SaveStatus state = slots[focus].status;
    button(108, y, 203, 234 - y,
           state == SAVE_EMPTY     ? "A    Create world"
           : state == SAVE_BLOCKED ? "A    Retry"
                                   : "A    Resume",
           GOLD, INK);
}

int choose_world(C3D_RenderTarget *top, C3D_RenderTarget *bottom, C2D_TextBuf text, int focus,
                 bool new_hw, SaveData *selected) {
    WorldSlot slots[WORLD_COUNT];
    profile_scan(slots);
    bool error = false;
    u64 start = svcGetSystemTick();
    hidScanInput();
    while (aptMainLoop()) {
        hidScanInput();
        u32 down = hidKeysDown();
        bool enter = down & KEY_A;
        int old = focus;
        if (down & (KEY_UP | KEY_L)) focus = (focus + WORLD_COUNT - 1) % WORLD_COUNT;
        if (down & (KEY_DOWN | KEY_R)) focus = (focus + 1) % WORLD_COUNT;
        if (down & KEY_B) return -1;
        if (down & KEY_TOUCH) {
            touchPosition point;
            hidTouchRead(&point);
            int x = point.px, y = point.py;
            for (int i = 0; i < WORLD_COUNT; i++) {
                int row = FIRST_ROW + i * ROW_HEIGHT;
                if (x >= 9 && x < 311 && y >= row && y < row + 47) focus = i;
            }
            if (y >= (error ? 207 : 198) && y < 234) {
                if (x >= 9 && x < 102) return -1;
                if (x >= 108 && x < 311) enter = true;
            }
        }
        if (old != focus) error = false;
        if (enter) {
            SaveStatus seen = slots[focus].status;
            if (seen == SAVE_EMPTY) {
                u64 tick = svcGetSystemTick();
                if (profile_create(focus, (u32)(osGetTime() ^ tick ^ (tick >> 32)), new_hw, selected))
                    return focus;
                profile_scan(slots);
                error = true;
            } else {
                /* Check the selected file again in case the SD card was
                 * changed. Never reinterpret Resume as Create. */
                slots[focus].status = save_inspect(world_files[focus].drive, selected);
                if (slots[focus].status == SAVE_READY || slots[focus].status == SAVE_RECOVERED)
                    return focus;
                error = true;
            }
        }
        if (!C3D_FrameBegin(C3D_FRAME_SYNCDRAW)) continue;
        C2D_Prepare();
        C2D_TextBufClear(text);
        C2D_TargetClear(top, INK);
        C2D_SceneBegin(top);
        poster(focus, (float)(svcGetSystemTick() - start) / SYSCLOCK_ARM11);
        C2D_TargetClear(bottom, PAPER);
        C2D_SceneBegin(bottom);
        choices(slots, focus, error);
        C3D_FrameEnd(0);
    }
    return -1;
}
