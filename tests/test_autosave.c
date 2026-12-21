#define _POSIX_C_SOURCE 200809L
#include <3ds.h>
#include "autosave.h"
#include "survey.h"
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* Exercise the production writer and files. Hold a real worker until the
 * main thread has advanced the world and mutated every source object. */
struct TestThread {
    pthread_t id;
    void (*fn)(void *);
    void *arg;
    atomic_bool done;
};
static pthread_mutex_t gate = PTHREAD_MUTEX_INITIALIZER;
static bool refuse;
static unsigned starts;
static void *run(void *arg) {
    Thread t = arg;
    assert(!pthread_mutex_lock(&gate));
    assert(!pthread_mutex_unlock(&gate));
    t->fn(t->arg);
    atomic_store(&t->done, true);
    return NULL;
}
Thread threadCreate(void (*fn)(void *), void *arg, size_t stack, int priority, int core, bool detached) {
    assert(stack >= 8192 && priority >= 0x30 && core == -2 && !detached);
    if (refuse) return NULL;
    Thread t = malloc(sizeof *t);
    assert(t);
    t->fn = fn;
    t->arg = arg;
    atomic_init(&t->done, false);
    assert(!pthread_create(&t->id, NULL, run, t));
    starts++;
    return t;
}
int threadJoin(Thread t, u64 timeout) {
    assert(timeout == 0 || timeout == UINT64_MAX);
    if (!timeout && !atomic_load(&t->done)) return 0x09401BFE;
    assert(!pthread_join(t->id, NULL));
    return 0;
}
void threadFree(Thread t) {
    assert(atomic_load(&t->done));
    free(t);
}
u64 svcGetSystemTick(void) {
    static u64 now;
    return now += 2ull * SYSCLOCK_ARM11;
}
#define MAP SAVE_ROOT "/survey.00000047"
#define SAVE_PATH SAVE_ROOT "/alpine.bin"
#define PARTS_PATH SAVE_ROOT "/parts.bin"
#define BOOK_PATH SAVE_ROOT "/logbook.bin"
static SaveResult finish(void) {
    SaveResult r;
    assert(autosave_collect(true, &r));
    assert(!autosave_collect(false, &r));
    return r;
}
static void clean(SaveResult r) {
    assert(!r.drive_failed && !r.map_failed && !r.parts_failed && !r.book_failed);
}
int main(void) {
    alarm(30);
    char temp[] = "/tmp/slowtrail-auto-XXXXXX";
    assert(mkdtemp(temp) && !chdir(temp) && !mkdir("sdmc:", 0700));
    world_init(71, true);
    Truck truck = {.x = 2, .z = 3};
    SaveData first = snapshot(&truck, .25), next = first, got;
    Logbook book = {.sites = 1}, readback;
    SaveResult r;
    assert(survey_open(world_files[0].survey, 71) && survey_visit(2, 3));
    assert(!pthread_mutex_lock(&gate));
    assert(autosave_start(&world_files[0], &next, &book, 1));
    book.sites |= 2;
    assert(!survey_open(NULL, 72) && !survey_save());
    for (int i = 1; i <= 180; ++i) {
        truck.z += 2;
        world_update(truck.x, truck.z);
        survey_visit(truck.x, truck.z);
        next = snapshot(&truck, .4);
        assert(!autosave_collect(false, &r));
        assert(!autosave_start(&world_files[0], &next, &book, 3));
    }
    assert(starts == 1 && access(SAVE_PATH, F_OK));
    assert(!pthread_mutex_unlock(&gate));
    r = finish();
    clean(r);
    assert(!r.foreground && r.ms == 2000 && r.parts == 1);
    assert(save_load(SAVE_PATH, &got) && !memcmp(&got, &first, sizeof got));
    assert(book_load(BOOK_PATH, &readback) && readback.sites == 1);
    assert(survey_seen(2, 363) && !access(MAP, F_OK) && access(MAP ".bak", F_OK));

    /* Block just the next map target. Keep the verified copy and retry
     * even if the truck stays still for the next autosave interval. */
    assert(!mkdir(MAP ".bak", 0700) && autosave_start(&world_files[0], &next, &book, 2));
    r = finish();
    assert(r.map_failed && !r.drive_failed && !r.parts_failed && r.parts == 3);
    assert(!rmdir(MAP ".bak") && !access(MAP, F_OK));
    assert(autosave_start(&world_files[0], NULL, NULL, 0));
    clean(finish());
    assert(!access(MAP ".bak", F_OK) && survey_open(world_files[0].survey, 71));
    assert(survey_seen(2, 3) && survey_seen(2, 363));
    assert(book_load(BOOK_PATH, &readback) && readback.sites == 3);
    assert(save_load(SAVE_PATH, &got) && !memcmp(&got, &next, sizeof got));
    /* A guest in a different world can earn badges without touching
     * their solo truck, and an idle guest does no file I/O. */
    assert(survey_open(NULL, 72) && survey_visit(30000, -200));
    unsigned before = starts;
    assert(autosave_start(&world_files[0], NULL, NULL, 0));
    clean(finish());
    assert(before == starts);
    book.badges = 1;
    book.earned = book.livery = 1;
    assert(autosave_start(&world_files[0], NULL, &book, 0));
    clean(finish());
    assert(book_load(BOOK_PATH, &readback) && readback.badges == 1);
    assert(readback.earned == 1 && readback.livery == 1);
    assert(save_load(SAVE_PATH, &got) && !memcmp(&got, &next, sizeof got));
    assert(survey_open(world_files[0].survey, 71) && !survey_seen(30000, -200));
    /* Nonblocking collection and a subsequent explicit save must leave
     * the latest position and the previous backup in the right order. */
    assert(autosave_start(&world_files[0], &first, NULL, 0));
    while (!autosave_collect(false, &r))
        sched_yield();
    clean(r);
    assert(save_write(SAVE_PATH, &next));
    assert(save_load(SAVE_PATH, &got) && !memcmp(&got, &next, sizeof got));
    assert(save_load(SAVE_PATH ".bak", &got) && !memcmp(&got, &first, sizeof got));
    assert(!mkdir(SAVE_PATH ".tmp", 0700));
    assert(autosave_start(&world_files[0], &first, NULL, 0));
    assert(finish().drive_failed && !rmdir(SAVE_PATH ".tmp"));
    assert(save_load(SAVE_PATH, &got) && !memcmp(&got, &next, sizeof got));
    /* No spare thread or stack. Preserve the save and flag the fallback. */
    refuse = true;
    assert(autosave_start(&world_files[0], &first, NULL, 0));
    r = finish();
    clean(r);
    assert(r.foreground && save_load(SAVE_PATH, &got) && !memcmp(&got, &first, sizeof got));
    assert(!unlink(MAP ".bak") && survey_open(world_files[0].survey, 71));
    assert(survey_seen(2, 3) && !survey_seen(2, 363));
    /* Queue a second world with the same map seed. The worker must use the
     * captured paths for every file, even across an attempted switch. */
    refuse = false;
    const WorldFiles *other = &world_files[1];
    assert(survey_open(other->survey, 71) && survey_visit(400, 900));
    assert(!pthread_mutex_lock(&gate));
    book.badges = 2;
    book.earned = book.livery = 2;
    assert(autosave_start(other, &next, &book, PART_SNORKEL));
    assert(!autosave_start(world_files, &first, &book, 1));
    assert(!survey_open(world_files[0].survey, 71));
    assert(!pthread_mutex_unlock(&gate));
    clean(finish());
    uint8_t bits;
    assert(parts_load(other->parts, &bits) && bits == PART_SNORKEL);
    assert(parts_load(PARTS_PATH, &bits) && bits == 3);
    assert(save_load(other->drive, &got) && !memcmp(&got, &next, sizeof got));
    assert(save_load(SAVE_PATH, &got) && !memcmp(&got, &first, sizeof got));
    assert(book_load(other->book, &readback) && readback.badges == 2);
    assert(readback.earned == 2 && readback.livery == 2);
    assert(book_load(BOOK_PATH, &readback) && readback.badges == 1);
    assert(readback.earned == 1 && readback.livery == 1);
    assert(survey_open(other->survey, 71) && survey_seen(400, 900) && !survey_seen(2, 3));
    assert(survey_open(world_files[0].survey, 71) && !survey_seen(400, 900));
    assert(!unlink(other->parts) && !unlink(SAVE_ROOT "/world2/parts.bin.bak"));
    assert(!unlink(other->book) && !unlink(other->drive));
    assert(!unlink(SAVE_ROOT "/world2/survey.00000047") && !rmdir(other->dir));
    assert(!unlink(MAP) && !unlink(BOOK_PATH) && !unlink(BOOK_PATH ".bak"));
    assert(!unlink(SAVE_PATH) && !unlink(SAVE_PATH ".bak"));
    assert(!unlink(PARTS_PATH) && !unlink(PARTS_PATH ".bak"));
    assert(!rmdir(SAVE_ROOT) && !rmdir("sdmc:/3ds") && !rmdir("sdmc:"));
    assert(!chdir("/") && !rmdir(temp));
    world_free();
    puts("Autosave: blocked writer, map retry, guest isolation, backups, fallback passed.");
}
