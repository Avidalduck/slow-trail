#define _POSIX_C_SOURCE 200809L
#include <3ds.h>
#include "photoworker.h"
#include "photos.h"
#include "net_protocol.h"
#include <assert.h>
#include <math.h>
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* Block a real worker before it can inspect the staged inputs, then
 * again during its first write. Only the shutdown path may wait on it. */
struct TestThread {
    pthread_t id;
    void (*fn)(void *);
    void *arg;
    atomic_bool done;
};
static pthread_mutex_t start_gate = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t sd_gate = PTHREAD_MUTEX_INITIALIZER;
static atomic_bool on_card;
static bool slow, drain;
static int starts, frees;
static pthread_t main_thread;
static enum { NONE, CACHE, MEMORY, THREAD, SHORT_WRITE, FLUSH, CLOSE, MOVE } fault;
static void *run(void *arg) {
    Thread t = arg;
    assert(!pthread_mutex_lock(&start_gate));
    assert(!pthread_mutex_unlock(&start_gate));
    t->fn(t->arg);
    atomic_store(&t->done, true);
    return NULL;
}
Thread threadCreate(void (*fn)(void *), void *arg, size_t stack, int priority, int core, bool detached) {
    assert(stack >= 8192 && priority >= 0x30 && core == -2 && !detached);
    if (fault == THREAD) return NULL;
    Thread t = malloc(sizeof *t);
    assert(t);
    t->fn = fn;
    t->arg = arg;
    atomic_init(&t->done, false);
    assert(!pthread_create(&t->id, NULL, run, t));
    ++starts;
    return t;
}
int threadJoin(Thread t, u64 timeout) {
    assert(timeout == 0 || timeout == UINT64_MAX);
    if (!timeout && !atomic_load(&t->done)) return 0x09401BFE;
    if (drain) {
        assert(timeout && !pthread_mutex_unlock(&start_gate));
        drain = false;
    }
    return pthread_join(t->id, NULL);
}
void threadFree(Thread t) {
    assert(atomic_load(&t->done));
    ++frees;
    free(t);
}
enum { PAD = PHOTO_W + 5 };
static uint8_t fb[PHOTO_H * PAD * 3];
int GSPGPU_InvalidateDataCache(const void *address, uint32_t size) {
    assert(pthread_equal(main_thread, pthread_self()) && address == fb);
    assert(size == PHOTO_W * PHOTO_H * 3 || size == sizeof fb);
    return fault == CACHE ? -1 : 0;
}
static void *allocate(size_t n) {
    assert(n < 320 * 1024);
    return fault == MEMORY ? NULL : malloc(n);
}
static size_t write_sd(const void *data, size_t size, size_t n, FILE *file) {
    assert(!pthread_equal(main_thread, pthread_self()));
    if (fault == SHORT_WRITE) return fwrite(data, size, n / 2, file);
    size_t wrote = fwrite(data, size, n, file);
    if (slow && !atomic_load(&on_card)) {
        assert(!fflush(file));
        atomic_store(&on_card, true);
        assert(!pthread_mutex_lock(&sd_gate) && !pthread_mutex_unlock(&sd_gate));
    }
    return wrote;
}
static int sync_sd(int fd) {
    return fault == FLUSH ? -1 : fsync(fd);
}
static int close_sd(FILE *f) {
    int rc = fclose(f);
    return fault == CLOSE ? EOF : rc;
}
static int move_sd(const char *from, const char *to) {
    return fault == MOVE ? -1 : rename(from, to);
}
#define malloc allocate
#define fwrite write_sd
#define fsync sync_sd
#define fclose close_sd
#define rename move_sd
#include "../source/photoworker.c"
#undef malloc
#undef fwrite
#undef fsync
#undef fclose
#undef rename

#define FIRST SAVE_ROOT "/pic01.bmp"
#define NEXT SAVE_ROOT "/pic02.bmp"
#define OTHER SAVE_ROOT "/world2/pic01.bmp"
static const PhotoFrame subjects = {.count = 2,
                                    .animals = 3,
                                    .primary = BULL_ELK,
                                    .number = {[BULL_ELK] = 2, [BALD_EAGLE] = 1},
                                    .range = {[BULL_ELK] = 9.25f, [BALD_EAGLE] = 12}};
static uint8_t channel(int x, int y, int c) {
    return (uint8_t)(x * 7 + y * 13 + c * 83 + x / 256);
}
static void picture(int width) {
    for (int y = 0; y < PHOTO_H; ++y)
        for (int x = 0; x < PHOTO_W; ++x) {
            int pixel = width == PHOTO_H ? x * PHOTO_H + y : y * width + x;
            for (int c = 0; c < 3; ++c)
                fb[pixel * 3 + c] = channel(x, y, c);
        }
}
static void check_picture(const char *path, uint32_t mask) {
    PhotoRead read;
    assert(photo_begin(&read, path) && read.tagged && read.tags.bits[0] == (mask & ~PHOTO_TRUCK) &&
           read.tags.truck == !!(mask & PHOTO_TRUCK));
    for (int y = 0; y < PHOTO_H; ++y)
        for (int x = 0; x < PHOTO_W; ++x)
            for (int c = 0; c < 3; ++c)
                assert(fgetc(read.file) == channel(x, y, c));
    assert(fgetc(read.file) == EOF && !ferror(read.file));
    photo_end(&read);
}

/* A fixed camera truck still publishes motion snapshots. Keep both sides
 * in contact well past the 1.5 s hide and 5 s host timeout thresholds. */
static void keep_playing(void) {
    TrailGroup seat[NET_PLAYERS + 1];
    TrailRoom room = {71, 123};
    for (int i = 1; i <= NET_PLAYERS; i++)
        trail_group_start(&seat[i], room, i, i == 1 ? room.id : 450u + i);
    NetPose truck[NET_PLAYERS + 1] = {0}, remote;
    uint8_t tx[TRAIL_FRAME_SIZE];
    PhotoResult result;
    for (int frame = 0; frame < 360; ++frame) {
        assert(photo_busy() && !photo_collect(false, &result));
        assert(!photo_start(&world_files[1], &(Guide){0}, &subjects, fb, PHOTO_H, PHOTO_W));
        for (int i = 1; i <= NET_PLAYERS; i++) {
            trail_group_step(&seat[i], 1.f / 60);
            /* Two cameras saving while the other two drivers move. */
            if (i < 3)
                truck[i].flags = NET_FIXED;
            else
                truck[i].x = frame * .05f;
        }
        for (int i = 2; i <= NET_PLAYERS; i++) {
            size_t n = trail_group_send(&seat[i], tx, &truck[i], NULL);
            if (n) assert(trail_group_receive(&seat[1], i, tx, n));
        }
        size_t n = trail_group_send(&seat[1], tx, &truck[1], NULL);
        if (n)
            for (int i = 2; i <= NET_PLAYERS; i++)
                assert(trail_group_receive(&seat[i], 1, tx, n));
        for (int i = 1; i <= NET_PLAYERS; i++)
            for (int j = 1; j <= NET_PLAYERS; j++) {
                if (i == j) continue;
                assert(trail_contact(&seat[i].slot[j], &remote));
                assert(remote.flags == truck[j].flags && fabsf(truck[j].x - remote.x) < .5f);
            }
    }
}
static PhotoResult finish(bool wait) {
    PhotoResult r;
    if (wait)
        assert(photo_collect(true, &r));
    else
        while (!photo_collect(false, &r))
            sched_yield();
    assert(!photo_busy() && !photo_collect(false, &r) && starts == frees);
    return r;
}
static void hold_sd(void) {
    slow = true;
    atomic_store(&on_card, false);
    assert(!pthread_mutex_lock(&sd_gate));
}
static void wait_sd(void) {
    while (!atomic_load(&on_card))
        sched_yield();
}
int main(void) {
    alarm(30);
    main_thread = pthread_self();
    char temp[] = "/tmp/slowtrail-capture-XXXXXX";
    assert(mkdtemp(temp) && !chdir(temp) && !mkdir("sdmc:", 0700));
    const WorldFiles *home = world_files, *other = &world_files[1];
    Guide guide = {0}, loaded;
    PhotoFrame frame = subjects;
    picture(PHOTO_H);
    assert(!photo_start(home, &guide, &frame, NULL, PHOTO_H, PHOTO_W));
    assert(!photo_start(home, &guide, &frame, fb, PHOTO_H, PHOTO_W - 1));
    for (fault = CACHE; fault <= THREAD; ++fault) {
        assert(!photo_start(home, &guide, &frame, fb, PHOTO_H, PHOTO_W));
        assert(!photo_busy() && !starts && access(SAVE_ROOT, F_OK));
    }
    fault = NONE;
    assert(profile_mkdir(home) && guide_record(home->guide, &guide, BULL_ELK, 15));
    hold_sd();
    assert(!pthread_mutex_lock(&start_gate));
    assert(photo_start(home, &guide, &frame, fb, PHOTO_H, PHOTO_W));
    memset(fb, 0, sizeof fb);
    frame = (PhotoFrame){0};
    guide = (Guide){0};
    assert(!pthread_mutex_unlock(&start_gate));
    wait_sd();
    assert(!access(FIRST ".tmp", F_OK) && access(FIRST, F_OK));
    PhotoList roll;
    photo_list_start(&roll, home->dir);
    while (roll.scan)
        photo_list_step(&roll);
    assert(!roll.error && !roll.count);
    keep_playing();
    assert(starts == 1 && !frees && !pthread_mutex_unlock(&sd_gate));
    PhotoResult r = finish(false);
    slow = false;
    assert(r.number == 1 && !r.guide_failed && r.frame.count == 2 && !guide.entry[BULL_ELK].photos);
    check_picture(FIRST, (1u << BULL_ELK) | (1u << BALD_EAGLE));
    assert(guide_load(home->guide, &guide) && !memcmp(&r.guide, &guide, sizeof guide));
    assert(guide.entry[BULL_ELK].photos == 2 && guide.entry[BULL_ELK].closest_cm == 925);
    assert(guide.entry[BALD_EAGLE].photos == 1 && access(FIRST ".tmp", F_OK));

    /* Fail at every publication boundary. Neither an entry nor discoveries
     * may appear. A destination created during the write wins, too. */
    picture(PHOTO_H);
    for (fault = SHORT_WRITE; fault <= MOVE; ++fault) {
        assert(photo_start(home, &guide, &subjects, fb, PHOTO_H, PHOTO_W));
        assert(!finish(true).number && access(NEXT, F_OK) && access(NEXT ".tmp", F_OK));
        assert(guide_load(home->guide, &loaded) && !memcmp(&loaded, &guide, sizeof guide));
    }
    fault = NONE;
    hold_sd();
    assert(photo_start(home, &guide, &subjects, fb, PHOTO_H, PHOTO_W));
    wait_sd();
    FILE *f = fopen(NEXT, "wb");
    assert(f && fputc(42, f) == 42 && !fclose(f) && !pthread_mutex_unlock(&sd_gate));
    assert(!finish(true).number && access(NEXT ".tmp", F_OK));
    slow = false;
    f = fopen(NEXT, "rb");
    assert(f && fgetc(f) == 42 && fgetc(f) == EOF && !fclose(f) && !unlink(NEXT));
    assert(!mkdir(SAVE_ROOT "/guide.bin.tmp", 0700));
    assert(photo_start(home, &guide, &subjects, fb, PHOTO_H, PHOTO_W));
    r = finish(true);
    assert(r.number == 2 && r.guide_failed && !memcmp(&r.guide, &guide, sizeof guide));
    assert(!rmdir(SAVE_ROOT "/guide.bin.tmp"));
    check_picture(NEXT, (1u << BULL_ELK) | (1u << BALD_EAGLE));

    /* An immediate world change waits for the accepted shot. A fresh slot
     * gets its own numbering and guide, and the old slot remains untouched. */
    picture(PAD);
    assert(!pthread_mutex_lock(&start_gate));
    drain = true;
    assert(photo_start(other, &(Guide){0}, &subjects, fb, PAD, PHOTO_H));
    r = finish(true);
    assert(!drain && r.number == 1 && !r.guide_failed);
    check_picture(OTHER, (1u << BULL_ELK) | (1u << BALD_EAGLE));
    assert(guide_load(other->guide, &loaded) && loaded.entry[BULL_ELK].photos == 1);
    assert(guide_load(home->guide, &loaded) && !memcmp(&loaded, &guide, sizeof guide));
    picture(PHOTO_W);
    frame.truck_view = true;
    assert(photo_start(other, &r.guide, &frame, fb, PHOTO_W, PHOTO_H));
    r = finish(true);
    assert(r.number == 2 && !r.guide_failed && !r.frame.count);
    check_picture(SAVE_ROOT "/world2/pic02.bmp", PHOTO_TRUCK);
    frame = (PhotoFrame){.truck_view = true, .primary = LONGTAIL_DUCK, .count = 4, .animals = 4};
    for (int k = 31; k <= 127; k += 32) {
        frame.number[k] = 1;
        frame.range[k] = 8.25f;
    }
    assert(photo_start(other, &r.guide, &frame, fb, PHOTO_W, PHOTO_H));
    r = finish(true);
    assert(r.number == 3 && !r.guide_failed);
    PhotoRead mixed;
    assert(photo_begin(&mixed, SAVE_ROOT "/world2/pic03.bmp") && mixed.tags.truck);
    assert(photo_count(&mixed.tags) == 4 && guide_load(other->guide, &loaded));
    for (int k = 31; k <= 127; k += 32) {
        assert(photo_has(&mixed.tags, k));
        assert(loaded.entry[k].photos == 1 && loaded.entry[k].closest_cm == 825);
    }
    photo_end(&mixed);
    assert(!unlink(SAVE_ROOT "/world2/pic03.bmp") && !unlink(SAVE_ROOT "/world2/guide.bin.bak"));
    assert(!unlink(SAVE_ROOT "/world2/pic02.bmp") && !unlink(OTHER));
    assert(!unlink(other->guide) && !rmdir(other->dir));
    assert(!unlink(FIRST) && !unlink(NEXT) && !unlink(home->guide) &&
           !unlink(SAVE_ROOT "/guide.bin.bak"));
    assert(!rmdir(SAVE_ROOT) && !rmdir("sdmc:/3ds") && !rmdir("sdmc:"));
    assert(!chdir("/") && !rmdir(temp));
    puts("Photo writer: staged pixels, six seconds of radio, fault handling and slot drain passed.");
}
