#define _POSIX_C_SOURCE 200809L
#include "save.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define MAIN "parts.bin"
#define BAK MAIN ".bak"
#define TEMP MAIN ".tmp"

/* Exercise the production code against real files. Inject failures at
 * either copy, including failures after an apparently successful write. */
enum Fault { NONE, OPEN, READ, SHORT, FLUSH, CLOSE, VERIFY, STOP };
static enum Fault fault;
static int writes, target;
static FILE *writer;
static FILE *test_open(const char *path, const char *mode) {
    assert(!writer);
    if (*mode == 'r') {
        if ((fault == READ && !strcmp(path, MAIN)) || (fault == VERIFY && writes == target)) {
            errno = EIO;
            return NULL;
        }
        return fopen(path, mode);
    }
    if (++writes == target && fault == OPEN) {
        errno = ENOSPC;
        return NULL;
    }
    return writer = fopen(path, mode);
}
static size_t test_write(const void *data, size_t size, size_t n, FILE *file) {
    if (writes == target && (fault == SHORT || fault == STOP)) {
        assert(fwrite(data, 1, 5, file) == 5 && !fflush(file));
        if (fault == STOP) _exit(42);
        return 0;
    }
    return fwrite(data, size, n, file);
}
static int test_sync(int fd) {
    return writes == target && fault == FLUSH ? -1 : fsync(fd);
}
static int test_close(FILE *file) {
    bool fail = writer && writes == target && fault == CLOSE;
    writer = NULL;
    int result = fclose(file);
    return fail ? EOF : result;
}
#define fopen test_open
#define fwrite test_write
#define fsync test_sync
#define fclose test_close
#include "../source/save.c"
#undef fopen
#undef fwrite
#undef fsync
#undef fclose

/* Light and paint from the original little-endian build. */
static const uint8_t legacy[12] = {'P', 'A', 'R', 'T', 3, 0, 0, 0, 0x4b, 0xe4, 0x1f, 7};
static void fixture(const char *path, const uint8_t *bytes, size_t size) {
    FILE *f = fopen(path, "wb");
    assert(f && fwrite(bytes, 1, size, f) == size && !fclose(f));
}
static void clear_files(void) {
    remove(MAIN);
    remove(BAK);
    remove(TEMP);
}
static uint8_t restart(void) {
    uint8_t bits = 255;
    assert(parts_load(MAIN, &bits));
    return bits;
}
static void damage(void) {
    uint8_t bits, copy[13] = {0};
    assert(!restart());
    for (size_t i = 0; i < sizeof legacy; ++i) {
        fixture(MAIN, legacy, i);
        assert(!parts_load(MAIN, &bits) && !bits);
        memcpy(copy, legacy, sizeof legacy);
        copy[i] ^= 128;
        fixture(MAIN, copy, sizeof legacy);
        assert(!parts_load(MAIN, &bits) && !bits);
    }
    memcpy(copy, legacy, sizeof legacy);
    fixture(MAIN, copy, sizeof copy);
    assert(!parts_load(MAIN, &bits) && !bits);
    const uint8_t unknown[] = {'P', 'A', 'R', 'T', 8, 0, 0, 0, 0x1a, 0x3b, 0x1b, 7};
    fixture(MAIN, unknown, sizeof unknown);
    assert(!parts_load(MAIN, &bits) && !bits);
    bits = 8;
    assert(!parts_save(MAIN, &bits));
    fixture(TEMP, legacy, sizeof legacy);
    assert(restart() == 3);
    assert(!unlink(MAIN) && restart() == 3);
    bits = PART_SNORKEL;
    assert(parts_save(MAIN, &bits) && bits == 7 && access(TEMP, F_OK));
    assert(!truncate(MAIN, 5) && restart() == 7);
    clear_files();
}
static void uncertain(void) {
    fixture(MAIN, legacy, sizeof legacy);
    uint8_t bits;
    writes = 0;
    fault = READ;
    assert(!parts_load(MAIN, &bits) && !bits);
    bits |= PART_SNORKEL;
    assert(!parts_save(MAIN, &bits) && !writes && bits == PART_SNORKEL);
    fault = NONE;
    assert(restart() == 3);
    /* On Linux a directory opens for reading, then fails during fread. */
    assert(!mkdir(BAK, 0700) && !parts_save(MAIN, &bits) && !writes && bits == 7);
    assert(!rmdir(BAK) && restart() == 3);
    bits = PART_SNORKEL;
    assert(parts_save(MAIN, &bits) && bits == 7 && restart() == 7);
    assert(!unlink(BAK) && restart() == 7);
    clear_files();
}
static void split(void) {
    /* A copied backup may contain a fitting absent from the primary.
     * Losing power while combining them must leave both readable. */
    const uint8_t light[] = {'P', 'A', 'R', 'T', 1, 0, 0, 0, 0xc1, 0xb0, 0x1e, 7};
    const uint8_t paint[] = {'P', 'A', 'R', 'T', 2, 0, 0, 0, 0x84, 0x5e, 0x1f, 7};
    fixture(MAIN, light, sizeof light);
    fixture(BAK, paint, sizeof paint);
    assert(restart() == 3);
    uint8_t bits = PART_SNORKEL;
    writes = 0;
    target = 1;
    fault = SHORT;
    assert(!parts_save(MAIN, &bits) && restart() == 3);
    fault = NONE;
    assert(parts_save(MAIN, &bits) && bits == 7 && restart() == 7);
    assert(!unlink(BAK) && restart() == 7);
    clear_files();
}
static void interrupt_save(enum Fault failure, int copy) {
    fixture(MAIN, legacy, sizeof legacy);
    uint8_t bits = PART_SNORKEL;
    writes = 0;
    target = copy;
    fault = failure;
    if (failure == STOP) {
        pid_t pid = fork();
        assert(pid >= 0);
        if (!pid) _exit(parts_save(MAIN, &bits) ? 0 : 1);
        int status;
        assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 42);
    } else {
        assert(!parts_save(MAIN, &bits) && bits == 7 && writes == copy);
    }
    fault = NONE;
    uint8_t recovered = restart();
    assert((recovered & 3) == 3);
    if (copy == 2) assert(recovered == 7);
    assert(parts_save(MAIN, &bits) && bits == 7 && restart() == 7);
    clear_files();
}
int main(void) {
    char tmp[] = "/tmp/slowtrail-parts-XXXXXX";
    assert(mkdtemp(tmp) && !chdir(tmp));
    damage();
    uncertain();
    split();
    for (int i = 1; i <= 2; ++i)
        for (enum Fault f = OPEN; f <= STOP; ++f)
            if (f != READ) interrupt_save(f, i);
    assert(!chdir("/") && !rmdir(tmp));
    puts("Canyon fittings: legacy, damage, stranded temp, I/O failures, interruption and retry passed");
}
