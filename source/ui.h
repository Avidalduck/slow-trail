#pragma once
#include <3ds.h>
#include <citro2d.h>
#include "rig.h"
static inline u32 hud_rgb(u8 r, u8 g, u8 b) {
    return C2D_Color32(r, g, b, 255);
}
static inline u32 driver_ink(int slot) {
    unsigned c = player_paint(slot);
    return hud_rgb(c >> 16, c >> 8, c);
}
#define INK hud_rgb(25, 49, 47)
#define PAPER hud_rgb(248, 237, 208)
#define GOLD hud_rgb(255, 191, 91)
#define HAZE hud_rgb(191, 206, 179)
#define RUST hud_rgb(187, 66, 30)
#define SEA hud_rgb(54, 140, 159)

bool tap(int x, int y, int w, int h);
void label(float x, float y, float width, float size, u32 color, const char *s, bool center);
void button(int x, int y, int w, int h, const char *s, u32 color, u32 ink);
