#include "album.h"
#include <citro2d.h>
#include "controls.h"
#include "world.h"
#include "photos.h"
#include "ui.h"

enum { EMPTY, READING, READY, DAMAGED, NO_MEMORY };
typedef struct {
    C3D_Tex tex;
    bool allocated, tagged;
    int state;
    uint32_t species;
} Picture;
typedef struct {
    const char *directory;
    PhotoList list;
    PhotoRead read;
    Picture page[PHOTO_PAGE];
    int latest, selected, start, loading;
    float zoom, x, y, repeat;
    u32 entering;
} Album;
static Album *roll;
static const Tex3DS_SubTexture frame = {
    PHOTO_W, PHOTO_H, 0, 1, (float)PHOTO_W / PHOTO_TEX_W, 1.f - (float)PHOTO_H / PHOTO_TEX_H};
static int thumb_x(int i) {
    return 9 + i % 3 * 103;
}
static int thumb_y(int i) {
    return 35 + i / 3 * 65;
}

bool album_active(void) {
    return roll != NULL;
}
bool album_open(const char *directory, int latest) {
    if (roll) return true;
    roll = calloc(1, sizeof *roll);
    if (!roll) return false;
    roll->directory = directory;
    roll->latest = latest;
    roll->zoom = 1;
    roll->loading = -1;
    roll->entering = hidKeysHeld();
    photo_list_start(&roll->list, directory);
    return true;
}
void album_close(void) {
    if (!roll) return;
    photo_end(&roll->read);
    photo_list_close(&roll->list);
    for (int i = 0; i < PHOTO_PAGE; ++i)
        if (roll->page[i].allocated) C3D_TexDelete(&roll->page[i].tex);
    free(roll);
    roll = NULL;
}
static void select_photo(int index) {
    if (index == roll->selected) return;
    roll->selected = index;
    roll->zoom = 1;
    roll->x = roll->y = 0;
    int start = index / PHOTO_PAGE * PHOTO_PAGE;
    if (start != roll->start) {
        roll->start = start;
        photo_end(&roll->read);
        roll->loading = -1;
        for (int i = 0; i < PHOTO_PAGE; ++i)
            roll->page[i].state = EMPTY;
    }
}

/* Read at most 32 rows per frame. Keep the selected picture at the front
 * of the queue, then fill in the remaining thumbnails without blocking UDS. */
static void stream_page(void) {
    if (roll->loading < 0) {
        int i = roll->selected - roll->start;
        if (roll->page[i].state != EMPTY) {
            i = 0;
            while (i < PHOTO_PAGE && roll->page[i].state != EMPTY)
                ++i;
        }
        if (i == PHOTO_PAGE || roll->start + i >= roll->list.count) return;
        Picture *pic = &roll->page[i];
        if (!pic->allocated) {
            if (!C3D_TexInit(&pic->tex, PHOTO_TEX_W, PHOTO_TEX_H, GPU_RGB8)) {
                pic->state = NO_MEMORY;
                return;
            }
            pic->allocated = true;
            C3D_TexSetFilter(&pic->tex, GPU_NEAREST, GPU_LINEAR);
            C3D_TexSetWrap(&pic->tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
        }
        char path[64];
        snprintf(path, sizeof path, "%s/pic%02d.bmp", roll->directory, roll->list.id[roll->start + i]);
        if (!photo_begin(&roll->read, path)) {
            pic->state = DAMAGED;
            return;
        }
        pic->state = READING;
        roll->loading = i;
    }
    Picture *pic = &roll->page[roll->loading];
    if (!photo_rows(&roll->read, pic->tex.data)) {
        pic->state = DAMAGED;
        roll->loading = -1;
    } else if (roll->read.row == PHOTO_H) {
        C3D_TexFlush(&pic->tex);
        pic->state = READY;
        pic->tagged = roll->read.tagged;
        pic->species = roll->read.species;
        roll->loading = -1;
    }
}
void album_input(u32 down, float dt) {
    /* Start then Right opens this screen. That press must not also
     * advance to the second photograph, even on a slow SD card. */
    roll->entering &= hidKeysHeld() & ~down;
    if ((down & (KEY_B | KEY_START)) || tap(218, 204, 96, 30)) {
        album_close();
        return;
    }
    if (roll->list.scan) {
        photo_list_step(&roll->list);
        if (roll->list.scan) return;
        /* When a gap in the numbered files was filled, open that shot. */
        if (roll->latest) {
            for (int i = 0; i < roll->list.count; ++i)
                if (roll->list.id[i] == roll->latest) select_photo(i);
        }
    }
    int count = roll->list.count;
    if (!count) return;
    u32 held = hidKeysHeld() & ~roll->entering;
    u32 arrows = KEY_DLEFT | KEY_DRIGHT | KEY_DUP | KEY_DDOWN | KEY_L | KEY_R;
    if (down & arrows)
        roll->repeat = .42f;
    else if (held & arrows) {
        roll->repeat -= dt;
        if (roll->repeat <= 0) {
            down |= held & arrows;
            roll->repeat = .14f;
        }
    }
    int delta = 0;
    if ((down & (KEY_L | KEY_DLEFT)) || tap(6, 204, 100, 30))
        delta = -1;
    else if ((down & (KEY_R | KEY_DRIGHT)) || tap(112, 204, 100, 30))
        delta = 1;
    else if (down & KEY_DUP)
        delta = -3;
    else if (down & KEY_DDOWN)
        delta = 3;
    if (delta) select_photo(photo_move(roll->selected, delta, count));
    for (int i = 0; i < PHOTO_PAGE && roll->start + i < count; ++i)
        if (tap(thumb_x(i) - 3, thumb_y(i) - 3, 101, 63)) select_photo(roll->start + i);
    stream_page();
    int zoom = !!(held & KEY_ZR) - !!(held & KEY_ZL);
    if (down & KEY_A) roll->zoom = roll->zoom > 1 ? 1 : 2;
    roll->zoom = camera_zoom(roll->zoom, zoom, 0, dt);
    circlePosition pad;
    hidCircleRead(&pad);
    float range = (1.f - 1.f / roll->zoom) * .5f;
    float speed = 240.f * dt / roll->zoom;
    roll->x = fminf(PHOTO_W * range, fmaxf(-PHOTO_W * range, roll->x + pad_axis(pad.dx, 0) * speed));
    roll->y = fminf(PHOTO_H * range, fmaxf(-PHOTO_H * range, roll->y - pad_axis(pad.dy, 0) * speed));
}

static void caption(const Picture *pic, char *out, size_t len) {
    int id = roll->list.id[roll->selected];
    if (pic->state != READY || !pic->tagged) {
        snprintf(out, len, "pic%02d.bmp", id);
        return;
    }
    int n = 0;
    for (int i = 0; i < ANIMAL_KINDS; ++i) {
        if (!(pic->species & (1u << i))) continue;
        if (n == 3) {
            snprintf(out + strlen(out), len - strlen(out), "   +%d",
                     __builtin_popcount(pic->species & ~PHOTO_TRUCK) - n);
            break;
        }
        size_t used = strlen(out);
        snprintf(out + used, len - used, "%s%s", n ? "   /   " : "", world_animal_note(i));
        ++n;
    }
    if (!n)
        snprintf(out, len, "%s    /    pic%02d.bmp",
                 pic->species & PHOTO_TRUCK ? "Truck photo" : "Landscape", id);
}

void album_draw(C3D_RenderTarget *top, C3D_RenderTarget *bottom) {
    const PhotoList *list = &roll->list;
    Picture *pic = &roll->page[roll->selected - roll->start];
    C2D_TargetClear(top, INK);
    C2D_SceneBegin(top);
    if (pic->state == READY) {
        float w = PHOTO_W / roll->zoom, h = PHOTO_H / roll->zoom;
        float u = (.5f * (PHOTO_W - w) + roll->x) / PHOTO_TEX_W;
        float v = 1.f - (.5f * (PHOTO_H - h) + roll->y) / PHOTO_TEX_H;
        Tex3DS_SubTexture crop = {PHOTO_W, PHOTO_H, u, v, u + w / PHOTO_TEX_W, v - h / PHOTO_TEX_H};
        C2D_DrawImageAt((C2D_Image){&pic->tex, &crop}, 0, 0, .4f, NULL, 1, 1);
    } else {
        const char *message = roll->list.scan           ? "Finding photographs"
                              : list->error             ? "Cannot read the SD card"
                              : !list->count            ? "Your camera roll is empty"
                              : pic->state == DAMAGED   ? "Cannot read this photograph"
                              : pic->state == NO_MEMORY ? "Not enough memory"
                                                        : "Loading photograph";
        label(10, 107, 380, .72f, PAPER, message, true);
    }
    C2D_TargetClear(bottom, PAPER);
    C2D_SceneBegin(bottom);
    C2D_DrawRectSolid(0, 0, .12f, 320, 26, INK);
    label(9, 4, 151, .56f, PAPER, "CAMERA ROLL", false);
    char s[128] = {0};
    if (list->count) {
        snprintf(s, sizeof s, "%.1fx      %d / %d", roll->zoom, roll->selected + 1, list->count);
        label(168, 5, 146, .48f, GOLD, s, true);
        for (int i = 0; i < PHOTO_PAGE && roll->start + i < list->count; ++i) {
            Picture *item = &roll->page[i];
            float x = thumb_x(i), y = thumb_y(i);
            bool selected = item == pic;
            if (selected) C2D_DrawRectSolid(x - 4, y - 4, .15f, 103, 65, INK);
            C2D_DrawRectSolid(x - 3, y - 3, .22f, 101, 63, selected ? GOLD : HAZE);
            if (item->state == READY)
                C2D_DrawImageAt((C2D_Image){&item->tex, &frame}, x, y, .4f, NULL, 95.f / PHOTO_W,
                                57.f / PHOTO_H);
            else
                label(x, y + 20, 95, .44f, INK,
                      item->state == DAMAGED || item->state == NO_MEMORY ? "Unavailable" : "...", true);
        }
        s[0] = 0;
        caption(pic, s, sizeof s);
        label(6, 163, 308, .48f, INK, s, true);
        label(6, 181, 308, .42f, RUST,
              roll->zoom > 1 ? "Circle Pad to pan    A to fit" : "Tap a photo    ZL / ZR to zoom", true);
    } else if (!list->scan) {
        label(8, 80, 304, .57f, INK, list->error ? "Check your SD card" : "Take your first photograph",
              true);
        label(8, 108, 304, .43f, RUST, "Tap Camera while driving, then press A.", true);
    }
    button(6, 204, 100, 30, "L   Prev", list->count > 1 ? INK : HAZE, list->count > 1 ? GOLD : INK);
    button(112, 204, 100, 30, "R   Next", list->count > 1 ? INK : HAZE, list->count > 1 ? GOLD : INK);
    button(218, 204, 96, 30, "B   Back", RUST, PAPER);
}
