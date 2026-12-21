#define _POSIX_C_SOURCE 200809L
#include <3ds.h>
#include "photoworker.h"
#include "photos.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

enum { STRIPE = 16, ROW = PHOTO_W * 3 };
_Static_assert(PHOTO_H % STRIPE == 0, "Whole BMP stripes");
_Static_assert((int)ANIMAL_KINDS <= PHOTO_SPECIES, "Extend photo tags for new species");
typedef struct {
    const WorldFiles *files;
    PhotoResult result;
    uint8_t pixels[PHOTO_H * ROW], rows[STRIPE * ROW];
    bool portrait;
} Shot;

static Shot *shot;
static Thread writer;

/* 3DS framebuffers are rotated. Read adjacent pixels from each column
 * and write a group of bottom-up BMP rows in a single call. */
static bool write_pixels(FILE *file, Shot *s) {
    if (!s->portrait) return fwrite(s->pixels, 1, sizeof s->pixels, file) == sizeof s->pixels;
    for (int y = 0; y < PHOTO_H; y += STRIPE) {
        for (int x = 0; x < PHOTO_W; ++x) {
            const uint8_t *src = s->pixels + (x * PHOTO_H + y) * 3;
            for (int i = 0; i < STRIPE; ++i)
                memcpy(s->rows + i * ROW + x * 3, src + i * 3, 3);
        }
        if (fwrite(s->rows, 1, sizeof s->rows, file) != sizeof s->rows) return false;
    }
    return true;
}

static void write_photo(void *arg) {
    Shot *s = arg;
    PhotoResult *r = &s->result;
    if (!profile_mkdir(s->files)) return;
    char path[64], temp[68];
    int n = photo_path(s->files->dir, path, sizeof path);
    if (!n) return;
    snprintf(temp, sizeof temp, "%s.tmp", path);
    FILE *file = fopen(temp, "wb");
    if (!file) return;
    PhotoTags tags = {.truck = r->frame.truck_view};
    for (int k = 0; k < ANIMAL_KINDS; ++k)
        if (r->frame.number[k]) photo_add(&tags, k);
    bool ok = photo_header(file, &tags) && write_pixels(file, s) && !fflush(file) && !ferror(file) &&
              !fsync(fileno(file));
    /* A partial file is never a roll entry. Recheck before publishing
     * because libctru's rename can remove an existing destination. */
    struct stat st;
    if (fclose(file) || !ok || !stat(path, &st) || errno != ENOENT || rename(temp, path)) {
        remove(temp);
        return;
    }
    r->number = n;
    if (r->frame.count) r->guide_failed = !guide_record_frame(s->files->guide, &r->guide, &r->frame);
}

bool photo_busy(void) {
    return writer != NULL;
}

bool photo_start(const WorldFiles *files, const Guide *guide, const PhotoFrame *frame, const uint8_t *fb,
                 uint16_t width, uint16_t height) {
    if (writer || !fb) return false;
    bool portrait = width == PHOTO_H && height >= PHOTO_W;
    if (!portrait && !(width >= PHOTO_W && height == PHOTO_H)) return false;
    if (GSPGPU_InvalidateDataCache(fb, (uint32_t)width * height * 3) != 0) return false;
    shot = malloc(sizeof *shot);
    if (!shot) return false;
    shot->files = files;
    shot->result = (PhotoResult){.frame = *frame, .guide = *guide};
    shot->portrait = portrait;
    if (portrait || width == PHOTO_W)
        memcpy(shot->pixels, fb, sizeof shot->pixels);
    else
        for (int y = 0; y < PHOTO_H; ++y)
            memcpy(shot->pixels + y * ROW, fb + y * width * 3, ROW);
    /* Match the autosave thread's priority and default application core.
     * A refused start must never fall back to SD I/O on the UDS thread. */
    writer = threadCreate(write_photo, shot, 24 * 1024, 0x31, -2, false);
    if (!writer) {
        free(shot);
        shot = NULL;
    }
    return photo_busy();
}

bool photo_collect(bool wait, PhotoResult *out) {
    /* Poll timeouts can be positive. Only a zero result transfers ownership. */
    if (!writer || threadJoin(writer, wait ? UINT64_MAX : 0) != 0) return false;
    threadFree(writer);
    writer = NULL;
    *out = shot->result;
    free(shot);
    shot = NULL;
    return true;
}
