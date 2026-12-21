#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <dirent.h>

/* The high metadata bit identifies a third-person shot. */
#define PHOTO_TRUCK (1u << 31)

enum {
    PHOTO_LIMIT = 9999,
    PHOTO_W = 400,
    PHOTO_H = 240,
    PHOTO_TEX_W = 512,
    PHOTO_TEX_H = 256,
    PHOTO_PAGE = 6,
    PHOTO_ROWS = 32
};

/* Keep the directory index separate from the page of textures. No
 * bitmap is opened during the directory scan. */
typedef struct {
    DIR *scan;
    unsigned char used[PHOTO_LIMIT / 8 + 1];
    uint16_t id[PHOTO_LIMIT];
    int count;
    bool error;
} PhotoList;

int photo_path(const char *dir, char *path, size_t capacity);
void photo_list_start(PhotoList *list, const char *dir);
void photo_list_step(PhotoList *list);
void photo_list_close(PhotoList *list);
int photo_move(int index, int delta, int count);

/* A standard 24-bit BMP. New captures store a species bitset in the
 * optional gap before the pixel array. Old pictures need no conversion. */
bool photo_header(FILE *file, uint32_t species);
typedef struct {
    FILE *file;
    uint32_t species;
    int row;
    bool tagged;
    unsigned char pixels[PHOTO_ROWS * PHOTO_W * 3];
} PhotoRead;
bool photo_begin(PhotoRead *read, const char *path);
bool photo_rows(PhotoRead *read, unsigned char *texture);
void photo_end(PhotoRead *read);
