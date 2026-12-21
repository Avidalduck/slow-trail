#define _POSIX_C_SOURCE 200809L
#include "photos.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static PhotoList photos;
static PhotoRead readback;
static unsigned char texture[PHOTO_TEX_W * PHOTO_TEX_H * 3];
static const char *image = "pic42.bmp";
static const uint32_t subjects = 1u | 32u | (1u << 15);

static void create(const char *name) {
    FILE *file = fopen(name, "wb");
    assert(file && !fclose(file));
}

static void directory(void) {
    photo_list_start(&photos, "missing");
    assert(!photos.error && !photos.scan && !photos.count);
    photo_list_start(&photos, ".");
    photo_list_step(&photos);
    assert(!photos.scan && !photos.count);
    const char *extra[] = {"guide.bin", "pic250.bmp.bak", "pic011.bmp",   "pic00.bmp",
                           "pic1.bmp",  "picx2.bmp",      "pic10000.bmp", "pi",
                           "pic23.png", "PIC01.BMP",      "pic9999.bmp",  "pic246.bmp"};
    for (size_t i = 0; i < sizeof extra / sizeof *extra; ++i)
        create(extra[i]);
    char path[64];
    for (int i = 3; i <= 140; ++i) {
        snprintf(path, sizeof path, "pic%02d.bmp", i);
        create(path);
    }
    assert(photo_path(".", path, sizeof path) == 2 && !strcmp(path, "./pic02.bmp"));
    photo_list_start(&photos, ".");
    photo_list_step(&photos);
    assert(photos.scan && !photos.count);
    photo_list_close(&photos);
    assert(!photos.scan);
    photo_list_start(&photos, ".");
    int batches = 0;
    while (photos.scan) {
        photo_list_step(&photos);
        ++batches;
    }
    assert(batches >= 3 && !photos.error && photos.count == 141);
    assert(photos.id[0] == 9999 && photos.id[1] == 246 && photos.id[2] == 140 && photos.id[140] == 1);
    for (int i = 1; i < photos.count; ++i)
        assert(photos.id[i] < photos.id[i - 1]);
    for (size_t i = 0; i < sizeof extra / sizeof *extra; ++i)
        assert(!unlink(extra[i]));
    for (int i = 3; i <= 140; ++i) {
        snprintf(path, sizeof path, "pic%02d.bmp", i);
        assert(!unlink(path));
    }
    for (int count = 0; count <= PHOTO_LIMIT; count++) {
        int last = count ? count - 1 : 0;
        assert(photo_move(0, -1, count) == last && !photo_move(last, 1, count));
        assert(!photo_move(0, -3, count) && photo_move(last, 3, count) == last);
    }
    assert(photo_move(5, 1, 7) == 6 && photo_move(6, -1, 7) == 5 && photo_move(1, 3, 7) == 4);
}
static unsigned char channel(int x, int y, int c) {
    return (unsigned char)(x * 31 + y * 13 + c * 77 + (x >> 5) * c);
}
static void write_image(int old) {
    FILE *file = fopen(image, "wb");
    assert(file);
    if (old == 1) {
        /* The exact pre-roll header, 288,054 bytes including pixels. */
        static const unsigned char header[54] = {'B', 'M', 0x36, 0x65, 0x04, 0, 0, 0, 0,    0,
                                                 54,  0,   0,    0,    40,   0, 0, 0, 0x90, 1,
                                                 0,   0,   240,  0,    0,    0, 1, 0, 24};
        assert(fwrite(header, 1, sizeof header, file) == sizeof header);
    } else if (old == 2) {
        /* A real STP1 truck flag, three species, pixel data at byte 62. */
        unsigned char h[62] = {'B', 'M', 0x3e, 0x65, 0x04, 0, 0, 0,   0, 0, 62, 0, 0, 0, 40,
                               0,   0,   0,    0x90, 1,    0, 0, 240, 0, 0, 0,  1, 0, 24};
        memcpy(h + 54, "STP1", 4);
        h[58] = 33;
        h[59] = 128;
        h[61] = 128;
        assert(fwrite(h, 1, sizeof h, file) == sizeof h);
    } else {
        PhotoTags tags = {.bits = {subjects}};
        for (unsigned k = 31; k <= 127; k += 32)
            photo_add(&tags, k);
        assert(photo_header(file, &tags));
    }
    unsigned char row[PHOTO_W * 3];
    for (int y = PHOTO_H - 1; y >= 0; y--) {
        for (int x = 0; x < PHOTO_W; x++)
            for (int c = 0; c < 3; c++)
                row[x * 3 + c] = channel(x, y, c);
        assert(fwrite(row, 1, sizeof row, file) == sizeof row);
    }
    assert(!fclose(file));
}
static void roundtrip(int old) {
    write_image(old);
    memset(texture, 0xbd, sizeof texture);
    assert(photo_begin(&readback, image));
    assert(readback.tagged == (old != 1));
    assert(readback.tags.truck == (old == 2));
    assert(photo_count(&readback.tags) == (old == 1 ? 0 : old == 2 ? 3 : 7));
    for (int i = 0; i < 128; i++) {
        bool expected = old != 1 && (i == 0 || i == 5 || i == 15);
        if (!old && i % 32 == 31) expected = true;
        assert(photo_has(&readback.tags, i) == expected);
    }
    int steps = 0;
    while (readback.file) {
        int before = readback.row;
        assert(photo_rows(&readback, texture));
        assert(readback.row > before && readback.row - before <= PHOTO_ROWS);
        steps++;
    }
    assert(steps == 8 && readback.row == PHOTO_H);
    /* Independently invert the tile address. Verify every BGR channel and
     * ensure both unused borders of the padded texture remain untouched. */
    for (int p = 0; p < PHOTO_TEX_W * PHOTO_TEX_H; p++) {
        int x = (p / 64) % (PHOTO_TEX_W / 8) * 8, y = (p / (8 * PHOTO_TEX_W)) * 8;
        for (int b = 0; b < 3; b++) {
            x |= ((p >> (2 * b)) & 1) << b;
            y |= ((p >> (2 * b + 1)) & 1) << b;
        }
        for (int c = 0; c < 3; c++)
            assert(texture[3 * p + c] == (x < PHOTO_W && y < PHOTO_H ? channel(x, y, c) : 0xbd));
    }
    assert(!photo_rows(&readback, texture));
}
static void broken(void) {
    assert(!photo_begin(&readback, "missing"));
    for (int i = 0; i < 6; i++) {
        assert(photo_begin(&readback, image));
        for (int j = 0; j < i; j++)
            assert(photo_rows(&readback, texture));
        photo_end(&readback);
        assert(!readback.file);
    }
    const int bad[] = {0, 2, 10, 14, 18, 22, 26, 28, 30};
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
        FILE *file = fopen(image, "r+b");
        assert(file && !fseek(file, bad[i], SEEK_SET));
        int value = fgetc(file);
        assert(!fseek(file, bad[i], SEEK_SET) && fputc(value ^ 1, file) != EOF && !fclose(file));
        assert(!photo_begin(&readback, image) && !readback.file);
        file = fopen(image, "r+b");
        assert(file && !fseek(file, bad[i], SEEK_SET) && fputc(value, file) != EOF && !fclose(file));
    }
    assert(!truncate(image, 288061));
    assert(photo_begin(&readback, image));
    while (photo_rows(&readback, texture)) {
    }
    assert(!readback.file && readback.row < PHOTO_H);
    assert(!truncate(image, 59) && !photo_begin(&readback, image));
    assert(!truncate(image, 3) && !photo_begin(&readback, image));
    assert(!unlink(image));
}
int main(void) {
    char path[] = "/tmp/slow-roll-XXXXXX";
    assert(mkdtemp(path) && !chdir(path));
    directory();
    roundtrip(1);
    roundtrip(2);
    roundtrip(false);
    broken();
    assert(!chdir("/") && !rmdir(path));
    puts("Camera roll: legacy and tagged BMP pixels, 141 files, page wrap, interrupted and damaged "
         "photos passed");
    return 0;
}
