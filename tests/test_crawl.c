/* Two optional climbs off the right shoulder before the second cabin.
 * Keep the actual trees, tyre contacts, grade and material transitions.
 * Only the starting line and truck configuration vary between attempts. */
#include "controls.h"
#include "rig.h"
#include "world.h"
#include <assert.h>
#include <stdio.h>

typedef struct {
    float x, z, yaw;
} Boulder;
/* Aim back 8 degrees on the lower approach to clear a tree beside the road. */
static const Boulder lower = {-20.894f, 303.206f, -1.7104227f};
static const Boulder upper = {-25.340f, 314.599f, -1.5707963f};
enum { STANDARD, REAR_LOCK, BOTH_LOCK };

typedef struct {
    float seconds, progress, hung, twist, spinning;
    float slip_delta[2], phase_delta[2], torque_delta[2];
} Climb;

static Climb crawl(Boulder rock, float offset, int rig, int kit, int locks, int fps) {
    /* Stage on the hardpack, 18 m from the rock. Count displacement along
     * the line so rocking back and forth cannot complete the crossing. */
    float fx = sinf(rock.yaw), fz = cosf(rock.yaw), dt = 1.f / fps;
    float x = rock.x - 18 * fx + offset * fz;
    float z = rock.z - 18 * fz - offset * fx;
    assert(world_sample(x, z).trail > .5f);
    world_warm(x, z);
    assert(world_rock_lift(rock.x, rock.z) > .7f);
    Truck t = {.rig = rig, .kit = kit, .locks = locks};
    park(&t, x, z, rock.yaw);
    DriveModes modes = {0};
    select_range(&modes, &t, -1);
    drag_switch(&t, 1);

    Climb c = {.progress = -18};
    float grade = 0, contact = 0;
    for (int frame = 0; frame < fps * 22 && c.progress < 4; ++frame) {
        world_update(t.x, t.z);
        DrivePad keys = {.crawl_pressed = frame == 0, .a = true};
        Controls pad = drive_controls(&modes, keys, &t, false, dt);
        assert(modes.crawl);
        float load[4] = {t.load[0], t.load[1], t.load[2], t.load[3]};
        float before = t.phase[0];
        DriveResult result = drive_step(&t, pad, dt);
        assert(result == NORMAL && !t.tipped && !t.floating);
        assert(isfinite(t.x + t.y + t.z + t.speed + t.pitch + t.roll));
        c.seconds = (frame + 1) * dt;
        c.progress = (t.x - rock.x) * fx + (t.z - rock.z) * fz;
        if (fabsf(c.progress) > 3) continue;
        grade = fmaxf(grade, t.grade);
        contact = fmaxf(contact, t.rock);
        float supported = 0;
        for (int i = 0; i < 4; ++i) {
            supported += t.load[i];
            assert(t.slip[i] >= 0 && t.slip[i] <= 1);
            assert(isfinite(t.torque[i] + t.phase[i]));
            /* Only at 60 Hz is this the exact load seen by the powertrain.
             * A hanging wheel cannot contribute any tractive force. */
            if (fps == 60 && load[i] == 0) assert(fabsf(t.torque[i]) < .01f);
        }
        /* On the skid plate with less than one corner's static weight left
         * on all four tyres together. Exclude jumps and individual wheel lifts. */
        if (!t.airborne && supported < 1 && world_rock_lift(t.x, t.z) > .45f) c.hung += dt;
        /* Once the body stops, the visible wheel still rotates under A,
         * whether the skid plate or a tyre is supporting the weight. */
        if (!t.airborne && fabsf(t.speed) < .04f && fabsf(t.phase[0] - before) > dt) c.spinning += dt;
        for (int axle = 0; axle < 2; ++axle) {
            int l = axle * 2, r = l + 1;
            c.twist = fmaxf(c.twist, fabsf(t.spring[l] - t.spring[r]));
            c.slip_delta[axle] = fmaxf(c.slip_delta[axle], fabsf(t.slip[l] - t.slip[r]));
            c.phase_delta[axle] = fmaxf(c.phase_delta[axle], fabsf(t.phase[l] - t.phase[r]));
            c.torque_delta[axle] = fmaxf(c.torque_delta[axle], fabsf(t.torque[l] - t.torque[r]));
        }
    }
    assert(grade > .3f && contact > .4f);
    return c;
}

static void clearance(int fps) {
    Climb centre = crawl(lower, 0, RIG_WAGON, 0, STANDARD, fps);
    Climb tyre = crawl(lower, .84f, RIG_WAGON, 0, STANDARD, fps);
    Climb lifted = crawl(lower, 0, RIG_WAGON, KIT_LIFT, STANDARD, fps);
    Climb built = crawl(lower, 0, RIG_WAGON, KIT_LIFT | KIT_TYRES, STANDARD, fps);
    /* One tyre over the crown articulates the suspension. Extra clearance
     * lets the same wagon take the less forgiving line down the middle. */
    assert(centre.hung > .3f && centre.progress < 1 && centre.spinning > 1.f);
    assert(tyre.progress >= 4 && tyre.twist > .25f && tyre.hung < centre.hung);
    assert(lifted.progress >= 4 && lifted.hung < centre.hung);
    assert(built.progress >= 4 && built.hung < centre.hung);
}

static void traction(int fps) {
    /* Left tyres over the higher rock. Keep yaw, line and buttons identical. */
    Climb standard = crawl(upper, -.9f, RIG_WAGON, 0, STANDARD, fps);
    Climb rear = crawl(upper, -.9f, RIG_WAGON, 0, REAR_LOCK, fps);
    Climb both = crawl(upper, -.9f, RIG_WAGON, 0, BOTH_LOCK, fps);
    assert(rear.progress >= 4 && both.progress >= 4);
    assert(both.seconds < rear.seconds && rear.seconds < standard.seconds);
    /* A lock couples wheel speeds while still allowing very different
     * reactions at the planted and unloaded corners of the same axle. */
    for (int axle = 0; axle < 2; ++axle) {
        assert(standard.slip_delta[axle] > .2f);
        assert(both.slip_delta[axle] < .01f && both.phase_delta[axle] < .01f);
        assert(both.torque_delta[axle] > 100);
    }
    assert(rear.slip_delta[0] > .2f && rear.slip_delta[1] < .01f && rear.phase_delta[1] < .01f);
    Climb scout = crawl(upper, -.9f, RIG_SCOUT, 0, STANDARD, fps);
    Climb pickup = crawl(upper, -.9f, RIG_PICKUP, 0, STANDARD, fps);
    Climb locked = crawl(upper, -.9f, RIG_PICKUP, 0, BOTH_LOCK, fps);
    assert(scout.progress >= 4 && locked.progress >= 4);
    assert(scout.seconds < pickup.seconds && locked.seconds < pickup.seconds);
    printf("Crawl %d Hz, 22 m uphill, rear locked %.2f s, both locked %.2f s\n", fps, rear.seconds,
           both.seconds);
}

int main(void) {
    world_init(71, true);
    for (int fps = 30; fps <= 60; fps += 30) {
        clearance(fps);
        traction(fps);
    }
    world_free();
    return 0;
}
