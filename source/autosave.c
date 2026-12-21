#include <3ds.h>
#include "autosave.h"
#include "survey.h"

typedef struct {
    const WorldFiles *files;
    SaveData drive;
    Logbook book;
    bool save_drive, save_book;
    SurveyWrite *map;
    SaveResult result;
} Job;

static Job job;
static Thread worker;
static bool busy;

/* No access to the truck, current map, UI or radio on this thread. */
static void write_job(void *arg) {
    Job *j = arg;
    SaveResult *r = &j->result;
    u64 start = svcGetSystemTick();
    profile_mkdir(j->files);
    if (j->save_book) r->book_failed = !book_save(j->files->book, &j->book);
    if (r->parts) r->parts_failed = !parts_save(j->files->parts, &r->parts);
    if (j->map) r->map_failed = !survey_write(j->map);
    if (j->save_drive) r->drive_failed = !save_write(j->files->drive, &j->drive);
    r->ms = (float)(svcGetSystemTick() - start) * (1000.f / SYSCLOCK_ARM11);
}

bool autosave_start(const WorldFiles *files, const SaveData *drive, const Logbook *book, uint8_t parts) {
    if (busy) return false;
    job = (Job){.files = files, .save_drive = drive != NULL, .save_book = book != NULL};
    if (drive) job.drive = *drive;
    if (book) job.book = *book;
    job.result.parts = parts;
    job.result.map_failed = !survey_stage(&job.map);
    busy = true;
    if (!drive && !book && !parts && !job.map) return true;
    /* Yield to rendering on the application core. A system without a spare
     * thread still gets the same verified writes and an SD timing reading. */
    worker = threadCreate(write_job, &job, 24 * 1024, 0x31, -2, false);
    if (!worker) {
        job.result.foreground = true;
        write_job(&job);
    }
    return true;
}

bool autosave_collect(bool wait, SaveResult *result) {
    if (!busy) return false;
    if (worker) {
        /* A zero-timeout poll can return a positive timeout code. Only
         * success transfers ownership of the snapshot back to us. */
        if (threadJoin(worker, wait ? UINT64_MAX : 0) != 0) return false;
        threadFree(worker);
        worker = NULL;
    }
    *result = job.result;
    survey_complete(job.map, !result->map_failed);
    busy = false;
    return true;
}
