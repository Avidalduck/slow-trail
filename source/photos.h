#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <dirent.h>

/* STP1 used bit 31 for the truck. STP2 stores that flag separately, so
 * all 128 species bits, including 31 and 127, are usable. */
#define PHOTO_TRUCK (1u << 31)
enum { PHOTO_WORDS = 4, PHOTO_SPECIES = PHOTO_WORDS * 32 };
typedef struct {
    uint32_t bits[PHOTO_WORDS];
    bool truck;
} PhotoTags;
static inline void photo_add(PhotoTags *tags, unsigned k) {
    if (k < PHOTO_SPECIES) tags->bits[k / 32] |= 1u << (k % 32);
}
static inline bool photo_has(const PhotoTags *tags, unsigned k) {
    return k < PHOTO_SPECIES && (tags->bits[k / 32] & (1u << (k % 32)));
}
static inline int photo_count(const PhotoTags *tags) {
    int n = 0;
    for (int i = 0; i < PHOTO_WORDS; i++)
        n += __builtin_popcount(tags->bits[i]);
    return n;
}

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
bool photo_header(FILE *file, const PhotoTags *tags);
typedef struct {
    FILE *file;
    PhotoTags tags;
    int row;
    bool tagged;
    unsigned char pixels[PHOTO_ROWS * PHOTO_W * 3];
} PhotoRead;
bool photo_begin(PhotoRead *read, const char *path);
bool photo_rows(PhotoRead *read, unsigned char *texture);
void photo_end(PhotoRead *read);
