#include <3ds.h>
#include "naos.h"
#include "formation.h"
#include <citro3d.h>
#include <citro2d.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "world.h"
#include "fractures.h"
#include "fieldbook.h"
#include "net.h"
#include "mesh.h"
#include "vshader_shbin.h"

#define DISPLAY_TRANSFER_FLAGS                                                                          \
    (GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) |                    \
     GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8) |      \
     GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO))

#include "model.h"
#include "surface.h"
#include "rig.h"
#include "controls.h"
#include "convoy.h"
#include "lamps.h"
#include "rally.h"
#include "save.h"
#include "autosave.h"
#include "sound.h"
#include "photos.h"
#include "photoworker.h"
#include "album.h"
#include "ui.h"
#include "board.h"
#include "fuel.h"
#include "weather.h"
#include "ruts.h"
#include "chart.h"
#include "survey.h"
#include "title.h"
#define TRAIL_MAX 120
#define MAP_X 6
#define MAP_Y 29
#define MAP_W 184
#define MAP_H 144
#define CAMP_X 197
#define CAMP_Y 131
#define CAMP_H 22
#define DRIVE_HINT "A gas   B brake   Up high   Down low   X reset"

static const WorldFiles *files;
static uint32_t home_seed;
static bool change_world;
static Truck car;
static uint8_t saved_parts;
static bool parts_dirty;
static Weather weather;
static Trip trip, home_trip;
static Board board = {.pin = -1};
static Logbook book;
static Fuel fuel;
static Meter meter;
static bool fuel_dirty;
static uint32_t convoy_pay[NET_PLAYERS + 1], received_pay;
static Challenges challenges;
static unsigned unlocked;
static float reward_time;
static int reward_row;
static bool book_dirty, quit_warning, rescue_latched;
static float retry_t;
static DriveModes drive_modes;
// Slots are stable UDS numbers. Keep smoothed display poses separate
// from recent collision and trip inputs, including while a menu is open.
static NetPose shown[NET_PLAYERS + 1], latest[NET_PLAYERS + 1];
static const NetPose *peer[NET_PLAYERS + 1], *contact[NET_PLAYERS + 1];
static int present, closest, calling, selection;
static bool roster;
static uint32_t selected_id;
static Convoy link_state;
static SaveData solo;
static bool guest, meet, ping, honk, new_hw, diagnostics;
static bool paused, photo_mode, cam_ready, by_camp, gallery;
static u32 consumed_keys;
static int gallery_kind;
static FieldBook field;
static Guide guide;
static double time_of_day = .35;
static float anim_t, autosave_t, toast_t;
static float cam_x, cam_y, cam_z, cam_orbit, cam_dist = 8.05f, photo_yaw, photo_pitch;
static float tilt_hint, elevation, pivot_blend;
static bool raised_view;
static bool inverted, selfie;
static float lens_x, lens_y, lens_z;
static float trail_x[TRAIL_MAX], trail_z[TRAIL_MAX], gas;
static int trail_count, trail_head;
static bool map_open, have_atlas;
static uint32_t atlas_seed;
static int choice;
static AtlasView page;
static CabinMap cabins;
static bool cabin_tab;
static Trailhead guide_pin = {-1, 0};
static char toast[96];
static bool offer_unstick;
static PhotoFrame snap, live;
static bool snap_request;
static float zoom = 1, guide_zoom = 1, guide_angle, shutter, review;
static PhotoTags new_entries;
static u8 *snap_fb;
static u16 snap_fw, snap_fh;
static bool pump_photo(bool wait);
static int last_photo;
static int touch_x, touch_y;
static float frame_ms, peak_frame, peak_save;
static const char *peak_stage = "-", *stage;
static u64 frame_start, stage_start, longest;
static bool tracking, foreground_save;
static void mark_stage(const char *name, u64 now) {
    if (tracking && now - stage_start > longest) {
        longest = now - stage_start;
        stage = name;
    }
    stage_start = now;
}
static void on_apt(APT_HookType event, void *arg) {
    (void)event;
    (void)arg;
    tracking = false;
}
static void begin_timing(u64 now) {
    bool driving = !paused && !photo_mode && !meet;
    if (tracking && driving) {
        mark_stage("Wait", now);
        float ms = (float)(now - frame_start) * (1000.f / SYSCLOCK_ARM11);
        frame_ms += .06f * (ms - frame_ms);
        if (ms > peak_frame) {
            peak_frame = ms;
            peak_stage = stage;
        }
    }
    tracking = driving;
    frame_start = stage_start = now;
    longest = 0;
    stage = "-";
}
static DVLB_s *vshader_dvlb;
static shaderProgram_s program;
static int u_projection, u_modelview, u_tint, u_fog_color, u_fog_range;
static int u_lamps_on, u_lamp_origin, u_lamp_forward, u_lamp_side, u_lamp_up, u_lamp_color;
static C3D_Mtx projection;
static C3D_RenderTarget *target_top, *target_bot;
static C2D_TextBuf text_buf;
static Vtx *models;
static float clampf(float x, float a, float b) {
    return fminf(b, fmaxf(a, x));
}
static void toast_set(const char *msg) {
    offer_unstick = false;
    snprintf(toast, sizeof toast, "%s", msg);
    toast_t = 3.4f;
}
bool tap(int x, int y, int w, int h) {
    return touch_x >= x && touch_x < x + w && touch_y >= y && touch_y < y + h;
}
static int axis(u32 held, u32 positive, u32 negative) {
    return !!(held & positive) - !!(held & negative);
}

static Driver driver(void) {
    return (Driver){
        car.x,   car.z,     hypotf(car.speed, car.slide), !car.tipped && !car.airborne && !car.floating,
        car.kit, trip.input};
}
static void sync_kit(void) {
    car.rig = book.rig;
    car.livery = book.livery;
    car.kit = book.kit | (has_cargo(&trip.state, net_slot()) ? KIT_CARGO : 0);
}
static void collect_save(bool wait) {
    SaveResult r;
    if (!autosave_collect(wait, &r)) return;
    peak_save = fmaxf(peak_save, r.ms);
    foreground_save |= r.foreground;
    /* Keep progress made while the writer owned its copy. */
    saved_parts |= r.parts;
    car.parts = saved_parts;
    parts_dirty |= r.parts_failed;
    book_dirty |= r.book_failed;
    if (r.parts_failed || r.book_failed) retry_t = 12;
    if (r.map_failed) toast_set("Map save failed. Check the SD card.");
    if (r.drive_failed) toast_set("SD save failed. Check free space.");
    if (r.book_failed) toast_set("Logbook write failed. Check SD card.");
    if (r.parts_failed) toast_set("Upgrades still unsaved. Check the SD card.");
}
/* A checkpoint made on another host's map can be driven in solo play.
 * Only its manual checkpoint may take that position. Keep the selected
 * world's terrain and expedition intact across both kinds of visit. */
static bool home_drive(void) {
    return !guest && world_seed() == home_seed && biome_world() == files - world_files;
}
static void queue_save(void) {
    if (quit_warning || (autosave_t <= 20 && (retry_t > 0 || (!parts_dirty && !book_dirty)))) return;
    // Consumption alone uses the ordinary 20 s cadence. Purchases,
    // transfers and income take the next free autosave slot.
    if (fuel_dirty) book_dirty = true;
    SaveData s;
    bool home = home_drive();
    if (home) {
        if (book_dirty) trip_store(&trip, &book, world_seed());
        s = snapshot(&car, time_of_day);
    }
    if (!autosave_start(files, home ? &s : NULL, book_dirty ? &book : NULL,
                        parts_dirty ? saved_parts : 0))
        return;
    autosave_t = 0;
    parts_dirty = book_dirty = fuel_dirty = false;
}
static bool save_book(void) {
    collect_save(true);
    if (home_drive()) trip_store(&trip, &book, world_seed());
    profile_mkdir(files);
    book_dirty = !book_save(files->book, &book);
    if (!book_dirty) fuel_dirty = false;
    if (book_dirty) toast_set("Logbook write failed. Check SD card.");
    return !book_dirty;
}
static const char *award(int mask) {
    if (!(mask & ~book.badges)) return NULL;
    book.badges |= mask;
    int n = badge_count(&book);
    book_dirty = true;
    for (int i = 0; i < 6; i++)
        if (cost(i) == n) {
            char line[80];
            snprintf(line, sizeof line, "Badge %d / 5   %s unlocked in Garage", n, parts[i]);
            toast_set(line);
            return parts[i];
        }
    return NULL;
}
static void check_achievements(int species_in_shot) {
    unsigned earned =
        achievements_update(&challenges, &book, &car, world_cabin_count(), &guide, species_in_shot);
    if (!earned) return;
    book_dirty = true;
    unlocked |= earned;
    deposit(&book.account, 50 * __builtin_popcount(earned));
}
static bool rescue_job(void) {
    return trip.state.job == JOB_RESCUE && active_trip(&trip.state);
}
static bool route_pin(Site *dest) {
    if (active_trip(&trip.state)) {
        if (trip.state.job == JOB_PHOTO) return false;
        *dest = objective(&trip.state);
    } else if (guide_pin.line >= 0) {
        *dest = trailhead_pin(guide_pin, car.x, car.z);
    } else if (board.pin >= 0)
        *dest = site_at(board.pin, board.region);
    else
        return false;
    return true;
}
static void check_sites(void) {
    if (guide_pin.line >= 0 && !active_trip(&trip.state) && !car.airborne) {
        Site start = trailhead_at(guide_pin, 0);
        if (hypotf(start.x - car.x, start.z - car.z) < 8) {
            toast_set(guide_pin.line == MARBLE_PASS
                          ? "Crossing reached. Explore the far bank."
                          : "Trailhead reached. Down for low, Select to crawl.");
            guide_pin.line = -1;
        }
    }
    int reg = district(car.z);
    static const float reach[SITE_COUNT] = {17, 19, 20, 10, 8, 13};
    for (int i = 0; i < SITE_COUNT; i++) {
        if ((book.sites & (1 << i)) && board.pin != i) continue;
        Site p = site_at(i, reg);
        if (hypotf(p.x - car.x, p.z - car.z) >= reach[i] || car.airborne || car.tipped) continue;
        if (board.pin == i && board.region == reg) board.pin = -1;
        if (book.sites & (1 << i)) continue;
        book.sites |= 1 << i;
        deposit(&book.account, 40);
        book_dirty = true;
        char line[72];
        snprintf(line, sizeof line, "%s   +$40   /   %d of 6 landmarks", place_title(i),
                 __builtin_popcount(book.sites));
        toast_set(line);
        toast_t = 1.6f;
    }
}
static void pay_message(unsigned amount, const char *item) {
    char text[72];
    if (item)
        snprintf(text, sizeof text, "+$%u    /    %s unlocked in Garage", amount, item);
    else
        snprintf(text, sizeof text, "Job paid +$%u     /     Wallet $%u", amount,
                 (unsigned)book.account.cash);
    toast_set(text);
    book_dirty = true;
}

static void expedition(float dt) {
    const NetPose *host = contact[1];
    if (!meet && !paused && !photo_mode) check_sites();
    if (guest) {
        if (host) {
            if (trip_follow(&trip, host->trip)) {
                toast_set(active_trip(&trip.state) ? jobs[trip.state.job]
                          : trip.state.job         ? "Expedition complete"
                                                   : "Free drive");
                toast_t = 1.6f;
            }
            const char *item = award(host->trip.awards);
            if (host->pay > received_pay) {
                unsigned gain = host->pay - received_pay;
                received_pay = host->pay;
                deposit(&book.account, gain);
                pay_message(gain, item);
            }
        }
    } else if (active_trip(&trip.state)) {
        Driver leader = driver();
        if (paused || photo_mode) leader.upright = false;
        if (trip_host_group(&trip, leader, contact, net_members(), dt)) {
            book_dirty = true;
            if (!active_trip(&trip.state)) {
                toast_set("Expedition complete.");
                const char *item = award(1u << (trip.state.job - 1));
                unsigned paid = job_pay(&book.account, trip.state.job);
                if (paid) {
                    pay_message(paid, item);
                    for (int i = 2; i <= NET_PLAYERS; i++)
                        if (net_id(i)) convoy_pay[i] += paid;
                } else
                    toast_set("Trip complete. Drive to renew the fee.");
            } else {
                toast_set(trip.state.job == JOB_SUPPLY ? "Crate loaded. Follow the gold pin."
                                                       : "Survey point recorded.");
                toast_t = 1.5f;
            }
        }
    }
    sync_kit();
}
static void open_fuel(void) {
    board.open = false;
    paused = fuel.open = true;
    fuel.row = 0;
    fuel.confirm = false;
    fuel.tab = at_station(&car) || (!book.account.tank && !book.account.reserve) ? PUMP_TAB : CREW_TAB;
    toast_t = 0;
}
static void handle_board(u32 down, float dt) {
    if (board.page == TRIPS && ((down & KEY_X) || tap(6, 181, 308, 22))) {
        open_fuel();
        return;
    }
    if (down & (KEY_DUP | KEY_DDOWN | KEY_L | KEY_R | KEY_TOUCH)) toast_t = 0;
    int action = board_input(&board, down, dt);
    if (board.page == AWARDS) reward_time = 0;
    if (action == STAY) return;
    if (action == WEAR) {
        if (wear_reward(&book, board.row)) {
            sync_kit();
            book_dirty = true;
            toast_t = 0;
        }
        return;
    }
    if (action == EQUIP) {
        if (board.row >= 6) {
            int rig = garage_rig(board.row, book.rig);
            unsigned price = rig_spec(rig)->price;
            if (!parked(&car))
                toast_set("Park on dry ground to change trucks.");
            else if (transfer_busy(&fuel.exchange) || fuel.pour)
                toast_set("Finish refuelling first.");
            else if (!(book.account.owned & (1u << rig)) && price > book.account.cash)
                toast_set("Earn cash from Trips or Fuel runs.");
            else if (!(book.account.owned & (1u << rig)) && !board.confirm) {
                board.confirm = true;
                toast_set("Press A again to buy. B cancels.");
            } else if (dealer(&book.account, rig)) {
                book.rig = rig;
                sync_kit();
                book_dirty = true;
                board.confirm = false;
                toast_set("Truck ready. Your fuel stays with you.");
            }
            return;
        }
        if (fabsf(car.speed) > .45f || car.airborne || car.tipped || car.floating)
            toast_set("Park on dry ground before fitting gear.");
        else if (!fit(&book, board.row))
            toast_set("Earn badges from different trips to unlock.");
        else {
            sync_kit();
            book_dirty = true;
            toast_set("Garage updated.");
        }
        return;
    }
    if (action == START_JOB) {
        if (guest) {
            toast_set("The host chooses the shared expedition.");
            return;
        }
        int id = (board.row + 1) % JOB_COUNT;
        if (!active_trip(&trip.state) || id != trip.state.job) {
            guide_pin.line = -1;
            trip_start(&trip, id, car.z);
            sync_kit();
            book_dirty = true;
        }
        toast_t = 0;
    } else if (action == ROUTE) {
        if (active_trip(&trip.state)) {
            toast_set("Choose Free drive in Trips before pinning.");
            return;
        }
        guide_pin.line = -1;
        board.pin = board.pin == board.row ? -1 : board.row;
        board.region = district(car.z);
    }
    board.open = false;
    paused = false;
    cam_ready = false;
    consumed_keys |= hidKeysHeld() & (KEY_A | KEY_B | KEY_Y | KEY_L | KEY_R);
}

static void remember_trail(void) {
    float lx, lz, dx, dz;
    if (trail_count > 0) {
        int last = (trail_head + TRAIL_MAX - 1) % TRAIL_MAX;
        dx = car.x - trail_x[last];
        dz = car.z - trail_z[last];
        if (dx * dx + dz * dz < 6.0f * 6.0f) return;
    }
    lx = car.x;
    lz = car.z;
    trail_x[trail_head] = lx;
    trail_z[trail_head] = lz;
    trail_head = (trail_head + 1) % TRAIL_MAX;
    if (trail_count < TRAIL_MAX) trail_count++;
}

static void reset_view(void) {
    fuel.pour = 0;
    offer_unstick = false;
    album_close();
    ruts_clear();
    map_open = false;
    if (!have_atlas || atlas_seed != world_seed()) {
        collect_save(true);
        /* Solo is saved before joining a different world or switching slots.
         * Never overwrite a solo map with a different host's terrain. */
        have_atlas = true;
        atlas_seed = world_seed();
        guide_pin.line = -1;
        atlas_reset();
        if (!survey_open(home_drive() ? files->survey : NULL, atlas_seed))
            toast_set("Map read failed. Check the SD card.");
    }
    challenges.clean = 0;
    drive_modes = (DriveModes){0};
    convoy_reset(&link_state);
    cam_ready = false;
    cam_orbit = 0;
    pivot_blend = elevation = 0;
    raised_view = false;
    tilt_hint = 0;
    selfie = false;
    trail_head = trail_count = 0;
    remember_trail();
    photo_mode = false;
    world_warm(car.x, car.z);
}
static void restore(const SaveData *s) {
    world_free();
    biome_set(save_world(s, files - world_files));
    have_atlas = false;
    world_init(s->seed, new_hw);
    world_set_cabins(s->cabin_x, s->cabin_z, s->cabin_count);
    car = (Truck){
        .low = s->low_gear, .distance = s->distance, .drag = save_drag(s), .lights = save_lights(s)};
    sync_kit();
    world_warm(s->x, s->z);
    park_on_layer(&car, s->x, s->z, s->yaw, save_under_bridge(s));
    if (!resume_stable(&car, save_under_bridge(s))) {
        if (resume_nearby(&car, save_under_bridge(s)))
            toast_set("New terrain here. Parked nearby.");
        else
            toast_set(recover(&car) ? "New terrain here. Moved to the nearest trail."
                                    : "Trail blocked. Try a camp.");
    }
    car.parts = saved_parts;
    time_of_day = s->time_of_day;
    reset_view();
}
static bool save_parts(void) {
    profile_mkdir(files);
    parts_dirty = !parts_save(files->parts, &saved_parts);
    car.parts = saved_parts;
    return !parts_dirty;
}
static bool save_game(bool quitting) {
    bool picture = pump_photo(true);
    /* Finish a just-saved portrait before snapshotting the host's logbook,
     * even when Save & quit preempts this frame's expedition tick. */
    if (!guest && (trip.input & ACTION_PHOTO)) expedition(0);
    collect_save(true);
    bool logged = (!book_dirty && !fuel_dirty) || save_book();
    logged &= picture;
    profile_mkdir(files);
    /* Discovery and upgrades belong to this handheld. Save them even in
     * a convoy. A damaged map should not disable loading or joining. */
    if (!survey_save()) {
        toast_set("Map save failed. Check the SD card.");
        if (quitting) logged = false;
    }
    if (parts_dirty && !save_parts()) {
        toast_set("Upgrades still unsaved. Check the SD card.");
        if (quitting) logged = false;
    }
    if (!home_drive()) return logged;
    SaveData save = snapshot(&car, time_of_day);
    if (save_write(files->drive, &save)) return logged;
    toast_set("SD save failed. Check free space.");
    return false;
}

static void close_room(void) {
    if (fuel.open) paused = false;
    fuel.open = false;
    fuel.pour = 0;
    fuel.exchange = (Transfer){0};
    received_pay = 0;
    memset(convoy_pay, 0, sizeof convoy_pay);
    net_close();
    if (guest) {
        guest = false;
        board.pin = -1;
        trip = home_trip;
        restore(&solo);
    } else {
        trip_depart(&trip);
        book_dirty = true;
        sync_kit();
    }
    if (roster) paused = false;
    roster = meet = false;
    memset(peer, 0, sizeof peer);
    memset(contact, 0, sizeof contact);
    present = closest = calling = selection = 0;
    selected_id = link_state.id = 0;
    convoy_reset(&link_state);
}
static void convoy(bool host) {
    if (net_active()) {
        close_room();
        toast_set("Back in solo drive.");
        return;
    }
    uint32_t seed = 0;
    if (host) {
        if (!net_host(world_seed(), biome_world())) {
            toast_set(net_status());
            return;
        }
        toast_set("P1 hosting. Up to three drivers can join.");
    } else {
        if (!save_game(false)) return;
        if (!net_join(&seed)) {
            toast_set(net_status());
            return;
        }
        solo = snapshot(&car, time_of_day);
        save_mark_world(&solo, biome_world());
        home_trip = trip;
        trip = (Trip){0};
        guest = meet = true;
        world_free();
        biome_set(net_world());
        have_atlas = false;
        world_init(seed, new_hw);
        car = (Truck){.drag = save_drag(&solo), .lights = save_lights(&solo), .parts = saved_parts};
        sync_kit();
        park(&car, 0, 0, 0);
        reset_view();
        toast_set("Joining the lead truck...");
    }
    paused = false;
}
static const Site *rescue_site(Site *wreck) {
    if (trip.state.job == JOB_RESCUE) {
        Journey j = trip.state;
        j.stage = 0;
        *wreck = objective(&j);
        return wreck;
    }
    return NULL;
}
static bool park_clear(Truck *next, int target) {
    Site wreck;
    return rally_park(next, net_slot(), contact, target, rescue_site(&wreck));
}
static void return_to_cabin(const CabinRow *row) {
    Site wreck;
    if (!rally_cabin(&car, row->index, net_active() ? net_slot() : 0, contact, rescue_site(&wreck))) {
        toast_set("No clear spot. Try another cabin.");
        return;
    }
    reset_view();
    rescue_latched = false;
    trip.input &= ~ACTION_PULL;
    float x, z;
    by_camp = world_touch_cabin(car.x, car.z, 13, &x, &z);
    char name[12], msg[48];
    cabin_name(name, row->z);
    snprintf(msg, sizeof msg, "Parked by %s.", name);
    toast_set(msg);
    autosave_t = 21;
}
static void reset_truck(void) {
    Site wreck;
    bool crawl = drive_modes.crawl;
    int self = net_active() ? net_slot() : 0;
    bool move = offer_unstick && toast_t > 0 && car.recovery_brake && !car.tipped;
    const Site *site = rescue_site(&wreck);
    if (!(move ? unstick_truck(&car, self, contact, site) : right_truck(&car, self, contact, site))) {
        toast_set("No footing here. Try a tow or a camp.");
        return;
    }
    reset_view();
    drive_modes.crawl = crawl;
    rescue_latched = false;
    trip.input &= ~ACTION_PULL;
    consumed_keys |= hidKeysHeld() & (KEY_A | KEY_B | KEY_Y);
    toast_set(move ? "Moved clear. Release pedals to drive." : "Upright. X again to move clear.");
    offer_unstick = !move;
}
static void regroup(int target) {
    if (!contact[target]) {
        toast_set("Truck out of contact.");
        return;
    }
    if (!park_clear(&car, target)) {
        // A staging truck has no previous spot in this world. Leave
        // cleanly if even the home road cannot take another driver.
        if (meet && !park_clear(&car, 0)) {
            close_room();
            toast_set("No clear ground. Back in solo drive.");
            return;
        }
        toast_set("No clear ground. Try Meet again.");
        return;
    }
    reset_view();
    char s[64];
    snprintf(s, sizeof s, "Regrouped near P%d.", target);
    toast_set(s);
}

static void start_pour(int op, int source, int amount, int sent) {
    fuel.action = op;
    fuel.sent = sent;
    fuel.recipient = sent ? net_id(sent) : 0;
    fuel.source = source;
    fuel.amount = amount;
    fuel.pour = .001f;
}
static void exchange_fuel(float dt, NetPose *pose) {
    Account *a = &book.account;
    pose->fuel = a->tank;
    pose->cans = a->reserve;
    pose->can_count = a->cans;
    if (fuel.pour && !fuel.sent) {
        pose->pour = 1 + (int)(fuel.pour * 254);
        pose->source = fuel.source;
    }
    // Fixed poses hide the driver's velocity. Still require a real stop
    // on this console before accepting or committing an offer.
    NetPose local = *pose;
    if (fuel.pour && fuel.sent) {
        const NetPose *to = peer[fuel.sent];
        if (!to || to->id != fuel.recipient || hypotf(to->x - car.x, to->z - car.z) > 11)
            fuel.pour = 0;
        else
            local.pour = 1;
    }
    local.speed = car.speed;
    local.slide = car.slide;
    TransferEvent e = transfer_step(&fuel.exchange, dt, &local, net_slot(), contact);
    pose->transfer = local.transfer;
    if (!e.kind) return;
    char line[84];
    if (e.kind == TRANSFER_CANCELLED)
        toast_set("Fuel offer cancelled. Nothing used.");
    else if (e.kind == TRANSFER_UNCONFIRMED)
        toast_set("No receipt. Check their tank before retrying.");
    else {
        a->tank = pose->fuel = local.fuel;
        a->reserve = pose->cans = local.cans;
        book_dirty = true;
        if (e.kind == TRANSFER_RETURNED) {
            fuel.pour = 0;
            toast_set("Moved apart. Fuel returned.");
            return;
        }
        bool sent = e.kind == TRANSFER_SENT;
        start_pour(GIVE, e.peer, e.amount, sent ? e.peer : 0);
        snprintf(line, sizeof line, sent ? "Sending %.2f L to P%d" : "Received %.2f L from P%d",
                 e.amount / 100., e.peer);
        toast_set(line);
    }
}
static void handle_fuel(u32 down) {
    Account *a = &book.account;
    if (down & (KEY_UP | KEY_DOWN | KEY_L | KEY_R | KEY_TOUCH)) toast_t = 0;
    int action = fuel_input(&fuel, a, &car, net_slot(), down);
    if (action == FUEL_IDLE) return;
    if (action == FUEL_BACK) {
        paused = fuel.open = false;
        consumed_keys |= hidKeysHeld() & (KEY_A | KEY_B | KEY_Y | KEY_L | KEY_R);
        return;
    }
    if (action == PIN_PUMP) {
        fuel.pin = !fuel.pin;
        toast_set(fuel.pin ? "Blue pump marked on the map."
                           : "Locator off. Low fuel still shows pumps.");
        return;
    }
    if (fuel.pour || transfer_busy(&fuel.exchange)) {
        toast_set("Finish the current transfer first.");
        return;
    }
    if (!parked(&car) && action != END_RUN && action != CALL_OUT &&
        !(action == USE_CAN && !a->tank && car.floating)) {
        toast_set("Stop on firm ground first.");
        return;
    }
    if (action >= GIVE) {
        int j = action - GIVE;
        NetPose me = convoy_pose(&link_state, &car, false, true, false);
        me.fuel = a->tank;
        me.cans = a->reserve;
        if (!a->reserve)
            toast_set("Buy and fill a can at a pump.");
        else if (!contact[j])
            toast_set("Choose a driver in your convoy.");
        else if (contact[j]->fuel >= FUEL_MAX)
            toast_set("Their tank is full.");
        else if (!transfer_start(&fuel.exchange, &me, net_slot(), j, contact[j]))
            toast_set("Both trucks must stop within 8 m.");
        else
            toast_set("Offering fuel. Stay parked.");
        return;
    }
    Quote q = service(a, action, station_index(car.z), at_station(&car), true);
    if (q.error) {
        toast_set(q.error);
        return;
    }
    book_dirty = true;
    if (q.amount) {
        int source = action == FILL_CANS ? PUMP_CANS : action == FILL_TANK ? PUMP_SOURCE : 0;
        start_pour(action, source, q.amount, 0);
        char line[72];
        snprintf(line, sizeof line, "%.2f L    /    $%d paid", q.amount / 100., q.cost);
        toast_set(line);
    } else if (action == BUY_CAN) {
        fuel.row = 2;
        toast_set("Can fitted. Fill it to carry fuel.");
    } else {
        fuel.row = 0;
        toast_set(action == DROP_OFF    ? "10 L delivered. Earned $165."
                  : action == START_RUN ? "Run started. Follow the blue pump."
                                        : "Run cancelled. Fuel kept.");
    }
}
static void network(float dt) {
    if (!net_active()) return;
    bool fixed = paused || photo_mode || meet;
    if (fixed) convoy_pause(&link_state);
    NetPose pose = convoy_pose(&link_state, &car, ping, fixed, meet);
    pose.day = (float)time_of_day;
    if (pose.day >= 1) pose.day = 0;
    pose.trip = trip.state;
    pose.trip.actions = trip.input;
    uint32_t before[NET_PLAYERS + 1];
    for (int i = 2; i <= NET_PLAYERS; i++)
        before[i] = net_id(i);
    exchange_fuel(dt, &pose);
    if (!guest)
        for (int i = 2; i <= NET_PLAYERS; i++)
            net_pay(i, convoy_pay[i]);
    net_tick(dt, &pose, trip.credits);
    if (!net_active()) {
        toast_set(net_status());
        close_room();
        return;
    }
    link_state.id = net_id(net_slot());
    int horn = 0, joined = 0, lost = 0;
    present = closest = 0;
    float nearest = INFINITY;
    for (int i = 1; i <= NET_PLAYERS; i++) {
        if (!guest && i > 1 && before[i] != net_id(i)) {
            trip_depart_slot(&trip, i);
            convoy_pay[i] = 0;
            book_dirty = true;
        }
        bool old = peer[i] && peer[i]->id == net_id(i), sounded = old && peer[i]->ping;
        if (!old && calling == i) calling = 0;
        if (peer[i] && !net_id(i)) lost = i;
        peer[i] = net_remote(i, &shown[i]) ? &shown[i] : NULL;
        contact[i] = net_contact(i, &latest[i]) ? &latest[i] : NULL;
        if (!peer[i]) continue;
        present++;
        if (!old) joined = i;
        if (peer[i]->ping && !sounded) horn = i;
        float distance = hypotf(car.x - peer[i]->x, car.z - peer[i]->z);
        if (contact[i] && distance < nearest) {
            nearest = distance;
            closest = i;
        }
    }
    if (guest && contact[1]) {
        time_of_day = contact[1]->day;
        if (meet) {
            trip_follow(&trip, contact[1]->trip);
            sync_kit();
            regroup(1);
            meet = false;
            return;
        }
    }
    char msg[64];
    if (horn) {
        honk = true;
        calling = horn;
        snprintf(msg, sizeof msg, "P%d honked. Tap Meet to regroup.", horn);
    } else if (lost)
        snprintf(msg, sizeof msg, "P%d left the convoy.", lost);
    else if (joined)
        snprintf(msg, sizeof msg, "P%d joined the convoy.", joined);
    else
        return;
    toast_set(msg);
}

static void select_peer(int i) {
    selection = i;
    selected_id = net_id(i);
}
static void meet_input(u32 down) {
    int step = axis(down, KEY_DDOWN, KEY_DUP);
    if ((down & (KEY_B | KEY_START)) || tap(6, 201, 116, 33) || !present) {
        roster = paused = false;
        return;
    }
    if (step) {
        int i = selection;
        for (int k = 0; k < NET_PLAYERS; k++) {
            i = (i - 1 + step + NET_PLAYERS) % NET_PLAYERS + 1;
            if (contact[i]) break;
        }
        select_peer(i);
    }
    int row = 0;
    for (int i = 1; i <= NET_PLAYERS; i++) {
        if (i == net_slot()) continue;
        if (tap(6, 35 + 45 * row, 308, 42) && contact[i]) select_peer(i);
        row++;
    }
    if ((down & KEY_A) || tap(128, 201, 186, 33)) {
        if (!contact[selection] || !selected_id || selected_id != net_id(selection)) {
            select_peer(closest);
            return;
        }
        roster = paused = false;
        regroup(selection);
    }
}
static void drive(float dt, u32 down) {
    u32 held = hidKeysHeld() & ~consumed_keys;
    circlePosition pad, c;
    hidCircleRead(&pad);
    hidCstickRead(&c);
    float dx = pad_axis(c.dx, 0);
    float lift = camera_lift(pad.dx, pad.dy, c.dy, inverted);
    cam_orbit -= dt * (dx * 2.4f + camera_pair(held & KEY_L, held & KEY_R) * 1.55f);
    tilt_hint = fmaxf(0, tilt_hint - dt);
    if ((held & KEY_L) && (held & KEY_R)) {
        cam_orbit = 0;
        raised_view = false;
    } else if (lift || dx) {
        raised_view = true;
        elevation = boom_angle(elevation, lift * dt * 1.40f);
        if (lift) tilt_hint = 2;
    }
    cam_dist = clampf(cam_dist - dt * 7 * camera_pair(held & KEY_ZL, held & KEY_ZR), 5.5f, 16);
    if (tap(82, 204, 74, 30)) {
        car.lights = !car.lights;
        toast_set(car.lights ? "Lights on." : "Lights off.");
    }
    int brake = axis(down, KEY_DRIGHT, KEY_DLEFT);
    if (brake) {
        drag_switch(&car, brake);
        toast_set(car.drag ? "Drag brake on. Release gas to hold." : "Drag brake off. B to brake.");
        toast_t = 1.8f;
    }
    int shift = axis(down, KEY_DUP, KEY_DDOWN);
    if (shift) {
        select_range(&drive_modes, &car, shift);
        toast_set(car.low ? "Low range. Select toggles crawl." : "High range.");
        toast_t = 1.6f;
    }
    bool dashboard_tap = tap(CAMP_X, 27, 117, 56);
    if ((down & KEY_X) || (car.tipped && dashboard_tap)) {
        reset_truck();
        return;
    }
    if (dashboard_tap) {
        car.locks = (car.locks + 1) % 3;
        toast_set(car.locks == 2 ? "Both axles locked. Wider turns."
                  : car.locks    ? "Rear locked. Red tyres are slipping."
                                 : "Limited slip. Free steering.");
    }
    if (tap(CAMP_X, CAMP_Y, 117, CAMP_H * 2)) {
        CabinRow rows[3];
        int k = (touch_y - CAMP_Y) / CAMP_H;
        if (k < cabin_rows(rows, 2, car.x, car.z)) {
            return_to_cabin(&rows[k]);
            return;
        }
    }
    if (tap(160, 204, 74, 32)) {
        ping = honk = true;
        if (net_active()) toast_set("Honked. Drivers can tap Meet to join you.");
    }
    if (tap(238, 204, 78, 32)) {
        if (present == 1 && closest) {
            regroup(closest);
            return;
        }
        if (present) {
            select_peer(contact[calling] ? calling : closest);
            roster = true;
        }
        paused = true;
        toast_t = 0;
        return;
    }
    float x, z;
    bool cabin = world_touch_cabin(car.x, car.z, 13, &x, &z);
    by_camp = cabin;
    if (cabin) {
        int count = world_cabin_count();
        world_remember_cabin(x, z);
        if (world_cabin_count() > count) toast_set("Cabin found. Return via Map + or Camps.");
        if ((down & KEY_A) && (held & KEY_B) && fabsf(car.speed) < .25f) {
            /* Keep braking if A is released first. Ignore gas if B is released first. */
            consumed_keys |= held & (KEY_A | KEY_Y);
            if (guest)
                toast_set("The host can rest for the convoy.");
            else {
                time_of_day = fmod(time_of_day + .25, 1);
                toast_set(present ? "The convoy rested at the cabin." : "Rested at the cabin.");
                autosave_t = 20;
            }
        }
    }
    if ((down & KEY_A) && (held & KEY_A) && !(held & KEY_B) && fabsf(car.speed) < .8f && !car.airborne &&
        !car.floating) {
        float ox, oz;
        int item = 0;
        if (world_nearest_crate(car.x, car.z, 3.4f, car.parts, &ox, &oz, &item)) {
            car.parts = (uint8_t)(car.parts | item);
            saved_parts = car.parts;
            parts_dirty = true;
            if (item == PART_LIGHT)
                toast_set("Light bar fitted.");
            else if (item == PART_PAINT)
                toast_set("Desert paint in the crate.");
            else
                toast_set("Snorkel fitted. Deeper water is easier.");
            down &= ~KEY_A;
            held &= ~KEY_A;
            consumed_keys |= KEY_A;
        }
    }
    DrivePad buttons = {.circle_x = pad.dx,
                        .a = held & KEY_A,
                        .b = held & KEY_B,
                        .y = held & KEY_Y,
                        .b_pressed = down & KEY_B,
                        .under_tow = link_state.towed,
                        .crawl_pressed = down & KEY_SELECT};
    Controls controls = drive_controls(&drive_modes, buttons, &car, cabin, dt);
    fuel_limit(&book.account, &controls);
    if (!book.account.tank) {
        rescue_latched = false;
        if (held & KEY_B) controls.brake = true;
    }
    if (buttons.crawl_pressed) {
        if (!car.low)
            toast_set("Press Down for low range before crawl.");
        else
            toast_set(drive_modes.crawl ? "Crawl on. Hold A for a slow approach." : "Crawl off.");
    }
    /* A rescue cable owns Y until release, including after the last tick.
     * Never let a completed rescue turn into a pull on a passing truck. */
    if ((down & KEY_Y) && controls.winch && rescue_job() && !link_state.towed &&
        can_pull(objective(&trip.state), driver()))
        rescue_latched = true;
    if (rescue_latched) {
        if (rescue_job() && !link_state.towed && controls.winch) trip.input |= ACTION_PULL;
        controls.winch = false;
        if (trip.input & ACTION_PULL) controls = (Controls){.brake = true};
    }
    gas = controls.throttle;
    if (buttons.y && !controls.winch && link_state.key_down) consumed_keys |= KEY_Y;
    float old_yaw = car.yaw, old_x = car.x, old_z = car.z;
    bool was_towing = link_state.towing, was_towed = link_state.towed;
    DriveResult r = convoy_step_group(&link_state, &car, controls, contact, net_slot(), dt);
    if (!car.airborne && ((site_blocked(car.x, car.z) && !site_blocked(old_x, old_z)) ||
                          (world_canyon_blocked(car.x, car.z) && !world_canyon_blocked(old_x, old_z)))) {
        car.x = old_x;
        car.z = old_z;
        car.speed = car.slide = 0;
        drive_ground(&car);
    }
    if (trip.state.job == JOB_RESCUE) {
        Journey where = trip.state;
        where.stage = 0;
        Site wreck = objective(&where);
        float x = car.x - wreck.x, z = car.z - wreck.z, d = hypotf(x, z);
        if (d < 2.75f && !car.airborne && d < hypotf(old_x - wreck.x, old_z - wreck.z)) {
            car.x = old_x;
            car.z = old_z;
            car.speed = car.slide = 0;
            drive_ground(&car);
        }
    }
    float moved = hypotf(car.x - old_x, car.z - old_z);
    unsigned left = book.account.tank;
    Truck load = car;
    load.winching |= link_state.towing || (trip.input & ACTION_PULL);
    int bonus = burn(&book.account, &meter, &load, moved, gas, dt);
    if (left != book.account.tank) fuel_dirty = true;
    if (bonus) {
        book_dirty = true;
        toast_set("1 km driven    +$35");
    }
    if (left > FUEL_MAX / 4 && book.account.tank <= FUEL_MAX / 4)
        toast_set("Low fuel. Blue pump marked on the map.");
    if (left && !book.account.tank) {
        book_dirty = true;
        toast_set("Tank empty. Tap FUEL for help.");
    }
    if (!car.tipped && !car.airborne && !car.towed) snow_drive(&challenges, moved, weather.snowfall);
    clean_drive(&challenges, &car, moved,
                was_towing || was_towed || link_state.towing || link_state.towed ||
                    (trip.input & ACTION_PULL));
    if (fabsf(remainderf(old_yaw - car.yaw, 6.2831853f)) > 2.7f) cam_ready = false;
    if (link_state.towing || link_state.towed)
        toast_t = 0;
    else if (was_towing || was_towed) {
        toast_set("Tow line released.");
        toast_t = 1.4f;
    }
    if (r == NO_ANCHOR && (down & KEY_Y))
        toast_set((car.kit & KIT_RACK) ? "No anchor within 32 m." : "No anchor within 23 m.");
    if (r == BLOCKED && toast_t <= 0) toast_set("Stopped. Press B to reverse or X to recover.");
    if (car.tipped && !link_state.towed && toast_t <= 0) toast_set("Rolled over. Press X to recover.");
    if (car.grade > .32f && !car.low && gas > 0 && toast_t <= 0 && !active_trip(&trip.state))
        toast_set("Steep ground. Down shifts to low.");
    remember_trail();
}
static void blend_keys(float t, const float *times, const float colors[][3], int count, float *r,
                       float *g, float *b) {
    int i;
    if (t < times[0]) {
        *r = colors[0][0];
        *g = colors[0][1];
        *b = colors[0][2];
        return;
    }
    for (i = 0; i < count - 1; i++) {
        if (t <= times[i + 1]) {
            float span = times[i + 1] - times[i];
            float u = span > 0.0001f ? (t - times[i]) / span : 0.0f;
            *r = colors[i][0] + (colors[i + 1][0] - colors[i][0]) * u;
            *g = colors[i][1] + (colors[i + 1][1] - colors[i][1]) * u;
            *b = colors[i][2] + (colors[i + 1][2] - colors[i][2]) * u;
            return;
        }
    }
    *r = colors[count - 1][0];
    *g = colors[count - 1][1];
    *b = colors[count - 1][2];
}

static int day_phase(float t) {
    if (t < 0.14f || t >= 0.96f) return 0;
    if (t < 0.62f) return 1;
    if (t < 0.74f) return 2;
    return 3;
}

static const char *time_name(float t) {
    int phase = day_phase(t);
    if (phase == 0) return "Dawn";
    if (phase == 1) return "Day";
    if (phase == 2) return "Dusk";
    return "Night";
}

static void sky_and_tint(float *sr, float *sg, float *sb, float *tr, float *tg, float *tb) {
    static const float times[5] = {0.00f, 0.16f, 0.36f, 0.68f, 0.80f};
    static const float sky[5][3] = {{0.95f, 0.55f, 0.36f},
                                    {0.62f, 0.80f, 0.96f},
                                    {0.42f, 0.66f, 0.90f},
                                    {0.78f, 0.34f, 0.26f},
                                    {0.012f, 0.016f, 0.04f}};
    static const float tint[5][3] = {{1.00f, 0.74f, 0.56f},
                                     {1.00f, 0.96f, 0.90f},
                                     {0.92f, 0.94f, 1.00f},
                                     {1.00f, 0.62f, 0.46f},
                                     {0.16f, 0.18f, 0.30f}};
    float wrapped = time_of_day;
    if (wrapped >= 1.0f) wrapped = 0.99f;
    blend_keys(wrapped, times, sky, 5, sr, sg, sb);
    blend_keys(wrapped, times, tint, 5, tr, tg, tb);
    /* Haze is the sky horizon too. Preserve the cool zenith and leave
     * the night lamps alone while the canyon scatters warm sunset light. */
    float day = clampf((*tg - .2f) * 1.6f, 0, 1);
    if (biome_world() == BIOME_REDROCK) {
        float dusk = clampf((.93f - *tg) * 3, 0, 1);
        *sr += (.31f + dusk * .17f) * day * (1 - *sr);
        *sg += (.11f - dusk * .12f) * day;
        *sb -= .05f * day;
        *tr *= 1 - .04f * day;
        *tb += .06f * day;
    } else {
        *sr += (.26f + (biome_world() == BIOME_FROST ? .22f : 0)) * day * (1 - *sr);
        *sg += .21f * day * (1 - *sg);
        *sb += .21f * day * (1 - *sb);
    }
    /* Hold night, then blend the last stretch back toward dawn. */
    if (time_of_day > 0.94f) {
        float u = (time_of_day - 0.94f) / 0.06f;
        *sr = *sr + (0.95f - *sr) * u;
        *sg = *sg + (0.55f - *sg) * u;
        *sb = *sb + (0.36f - *sb) * u;
        *tr = *tr + (1.00f - *tr) * u;
        *tg = *tg + (0.78f - *tg) * u;
        *tb = *tb + (0.62f - *tb) * u;
    }
}

static void bind_shader(void) {
    C3D_AttrInfo *attr;
    int i;
    // The 3D pass uses only vertex colour. Drop the previous 2D map/font.
    C3D_TexBind(0, NULL);
    C3D_BindProgram(&program);
    attr = C3D_GetAttrInfo();
    AttrInfo_Init(attr);
    AttrInfo_AddLoader(attr, 0, GPU_FLOAT, 3);
    AttrInfo_AddLoader(attr, 1, GPU_FLOAT, 4);
    for (i = 0; i < 6; i++) {
        C3D_TexEnv *env = C3D_GetTexEnv(i);
        C3D_TexEnvInit(env);
        if (i == 0) {
            C3D_TexEnvSrc(env, C3D_Both, GPU_PRIMARY_COLOR, 0, 0);
            C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
        }
    }
    C3D_CullFace(GPU_CULL_NONE);
    C3D_DepthTest(true, GPU_GREATER, GPU_WRITE_ALL);
}

static void draw_text(float x, float y, float scale, u32 color, const char *str) {
    C2D_Text text;
    C2D_TextParse(&text, text_buf, str);
    C2D_TextOptimize(&text);
    C2D_DrawText(&text, C2D_WithColor, x, y, 0.5f, scale, scale, color);
}

/* The normal FrameBegin fence has completed the previous display transfer.
 * Release that framebuffer immediately. Only the private copy outlives this tick. */
static bool pump_photo(bool wait) {
    static Journey contract;
    static uint32_t host;
    if (snap_fb) {
        bool started = photo_start(files, &guide, &snap, snap_fb, snap_fw, snap_fh);
        snap_fb = NULL;
        if (!started) {
            toast_set("Could not start photo save. Try again.");
            return false;
        }
        contract = trip.state;
        host = guest ? net_id(1) : 0;
        if (!wait) return true;
    }
    PhotoResult result;
    if (!photo_collect(wait, &result)) return !wait || !photo_busy();
    if (!result.number) {
        toast_set("Photo save failed. Check SD space or roll.");
        return false;
    }
    last_photo = result.number;
    snap = result.frame;
    /* A delayed result cannot qualify for a different expedition or a
     * guest's restored solo trip, even if both are wildlife portraits. */
    if (contract.job == JOB_PHOTO && active_trip(&contract) && active_trip(&trip.state) &&
        trip.state.job == JOB_PHOTO && contract.serial == trip.state.serial &&
        contract.region == trip.state.region && host == (guest ? net_id(1) : 0)) {
        for (int k = 0; k < ANIMAL_KINDS; k++)
            if (snap.number[k] && world_animal_rare(k)) trip.input |= ACTION_PHOTO;
    }
    char msg[80];
    new_entries = (PhotoTags){0};
    if (result.guide_failed)
        toast_set("Photo saved. Field guide write failed.");
    else if (snap.count) {
        for (int k = 0; k < ANIMAL_KINDS; k++)
            if (snap.number[k] && !guide.entry[k].photos) photo_add(&new_entries, k);
        guide = result.guide;
        check_achievements(snap.count);
        if (!gallery) gallery_kind = snap.primary;
        snprintf(msg, sizeof msg, "pic%02d.bmp    %d species    %d new", last_photo, snap.count,
                 photo_count(&new_entries));
        toast_set(msg);
    } else {
        snprintf(msg, sizeof msg, "pic%02d.bmp    %s saved", last_photo,
                 snap.truck_view ? "Truck photo" : "Landscape");
        toast_set(msg);
    }
    if (photo_mode) review = 3.4f;
    return !result.guide_failed;
}

static void submit(const Vtx *data, int count) {
    C3D_BufInfo *buf = C3D_GetBufInfo();
    BufInfo_Init(buf);
    BufInfo_Add(buf, data, sizeof(Vtx), 2, 0x10);
    C3D_DrawArrays(GPU_TRIANGLES, 0, count);
}
void label(float x, float y, float width, float size, u32 color, const char *s, bool center) {
    C2D_Text t;
    C2D_TextParse(&t, text_buf, s);
    C2D_TextOptimize(&t);
    float w, h;
    C2D_TextGetDimensions(&t, size, size, &w, &h);
    if (w > width) {
        size *= width / w;
        w = width;
    }
    if (center) x += (width - w) * .5f;
    C2D_DrawText(&t, C2D_WithColor, x, y, .85f, size, size, color);
}
void button(int x, int y, int w, int h, const char *s, u32 color, u32 ink) {
    C2D_DrawRectSolid(x, y, .34f, w, h, color);
    label(x + 3, y + (h - 15) * .5f, w - 6, .47f, ink, s, true);
}
static void chart(void) {
    Bearing b = {.car = &car,
                 .peers = peer,
                 .self = net_active() ? net_slot() : 0,
                 .path_x = trail_x,
                 .path_z = trail_z,
                 .points = trail_count};
    b.pinned = route_pin(&b.target);
    b.locate = fuel.pin || book.account.tank <= FUEL_MAX / 4 || book.account.delivery;
    b.pump = fuel_target(&book.account, car.z);
    AtlasView view = map_open ? page : (AtlasView){car.x, car.z, 4};
    if (map_open && cabin_tab && cabins.count) {
        view = cabins.view;
        b.cabin = &cabins.rows[cabins.selected];
    }
    chart_draw(view, map_open, &b);
}

static void map_input(u32 down, float dt) {
    bool back = (down & (KEY_B | KEY_START)) || tap(6, 201, 140, 33);
    bool accept = (down & KEY_A) || tap(151, 201, 163, 33);
    if (!back && ((down & KEY_Y) || tap(0, 0, 320, 26))) {
        cabin_tab = (down & KEY_Y) ? !cabin_tab : touch_x >= 160;
        return;
    }
    AtlasView *view = cabin_tab ? &cabins.view : &page;
    circlePosition stick;
    hidCircleRead(&stick);
    float step = dt * 48 * view->stride;
    view->x = clampf(view->x - step * pad_axis(stick.dx, 0), -1e7f, 1e7f);
    view->z = clampf(view->z + step * pad_axis(stick.dy, 0), -1e7f, 1e7f);
    u32 zoom_in = KEY_R | KEY_ZR | (cabin_tab ? 0 : KEY_DRIGHT);
    u32 zoom_out = KEY_L | KEY_ZL | (cabin_tab ? 0 : KEY_DLEFT);
    if ((down & zoom_in) && view->stride > 2) view->stride /= 2;
    if ((down & zoom_out) && view->stride < 16) view->stride *= 2;
    int move = axis(down, KEY_DDOWN, KEY_DUP);
    int row = tap(7, 28, 306, 124) ? (touch_y - 28) / 31 : -1;
    if (cabin_tab) {
        int turn = 0;
        if (cabins.count > CABINS_PER_PAGE) {
            turn = axis(down, KEY_DRIGHT, KEY_DLEFT);
            if (tap(7, 157, 68, 37)) turn = -1;
            if (tap(245, 157, 68, 37)) turn = 1;
        }
        if (move || turn || row >= 0 || (down & KEY_X))
            cabin_select(&cabins, move, turn, row);
        else if (!back && accept && cabins.count) {
            return_to_cabin(&cabins.rows[cabins.selected]);
            back = true;
        }
    } else {
        if (down & KEY_X) {
            page.x = car.x;
            page.z = car.z;
        }
        choice = row >= 0 ? row : (choice + TRAIL_COUNT + move) % TRAIL_COUNT;
    }
    if (!cabin_tab && !back && !active_trip(&trip.state) && accept) {
        Trailhead dest = trailhead_near(choice, car.z);
        if (guide_pin.line == choice) {
            guide_pin.line = -1;
            toast_set("Trail pin removed.");
        } else {
            guide_pin = dest;
            board.pin = -1;
            toast_set(choice == MARBLE_PASS    ? "Down for low. Select to crawl across the wash."
                      : choice == CRAWL_PRIMER ? "Down for low. Turn right past Home."
                      : choice == CRAWL_MESA   ? "Down for low. Follow the diamond to the crossing."
                                               : "Down for low. Follow the gold fork uphill.");
        }
        back = true;
    }
    if (back) {
        paused = map_open = false;
        consumed_keys |= hidKeysHeld() & (KEY_A | KEY_B | KEY_Y | KEY_R | KEY_L);
    }
}
/* The two-column index always uses the same numbers, even before discovery. */
enum { CONFIRM_SAVE = 1, CONFIRM_LOAD = 2 };
static SaveData slots[CHECKPOINT_COUNT];
static Logbook saved_trips[CHECKPOINT_COUNT];
static bool occupied[CHECKPOINT_COUNT], slots_open;
static int current_slot, confirmation;
static void open_slots(void) {
    slots_open = true;
    confirmation = 0;
    toast_t = 0;
    for (int i = 0; i < CHECKPOINT_COUNT; i++)
        occupied[i] = checkpoint_load(files->checkpoint[i], &slots[i], &saved_trips[i]);
}
static void slot_input(u32 down) {
    if ((down & (KEY_B | KEY_START)) || tap(239, 200, 75, 34)) {
        if (confirmation)
            confirmation = 0;
        else
            slots_open = false;
        toast_t = 0;
        return;
    }
    int prev = current_slot;
    if (down & KEY_DUP) current_slot = (current_slot + CHECKPOINT_COUNT - 1) % CHECKPOINT_COUNT;
    if (down & KEY_DDOWN) current_slot = (current_slot + 1) % CHECKPOINT_COUNT;
    for (int i = 0; i < CHECKPOINT_COUNT; i++)
        if (tap(7, 35 + i * 42, 306, 38)) current_slot = i;
    if (current_slot != prev) {
        confirmation = 0;
        toast_t = 0;
    }
    bool save = (down & KEY_A) || tap(6, 200, 111, 34);
    bool load = (down & KEY_X) || tap(122, 200, 112, 34);
    if (!save && !load) return;
    toast_t = 0;
    int i = current_slot;
    if (save) {
        if (occupied[i] && confirmation != CONFIRM_SAVE) {
            confirmation = CONFIRM_SAVE;
            return;
        }
        confirmation = 0;
        profile_mkdir(files);
        SaveData s = snapshot(&car, time_of_day);
        save_mark_world(&s, biome_world());
        Logbook checkpoint = {0};
        trip_store_slot(&trip, &checkpoint, s.seed, net_slot());
        if (checkpoint_save(files->checkpoint[i], &s, &checkpoint)) {
            saved_trips[i] = checkpoint;
            occupied[i] = true;
            slots[i] = s;
            toast_set("Checkpoint saved.");
        } else
            toast_set("SD write failed. Check free space.");
    } else if (!occupied[i] || net_active()) {
        confirmation = 0;
        toast_set(net_active() ? "Leave local play before loading." : "Empty slot.");
    } else if (confirmation != CONFIRM_LOAD)
        confirmation = CONFIRM_LOAD;
    else {
        confirmation = 0;
        SaveData s;
        Logbook checkpoint;
        if (!checkpoint_load(files->checkpoint[i], &s, &checkpoint)) {
            toast_set("Could not read this checkpoint.");
            return;
        }
        /* Keep an automatic return point before replacing the live trip. */
        if (!save_game(false)) return;
        trip_resume(&trip, &checkpoint, s.seed);
        board.pin = -1;
        book_dirty = true;
        restore(&s);
        slots_open = paused = false;
        autosave_t = 0;
        consumed_keys |= hidKeysHeld() & (KEY_A | KEY_B | KEY_Y);
        toast_set(home_drive() ? "Checkpoint loaded." : "Guest map. Save to a checkpoint.");
    }
}
static void slot_screen(void) {
    char text[84];
    C2D_DrawRectSolid(0, 0, .12f, 320, 27, INK);
    draw_text(10, 4, .53f, PAPER, "CHECKPOINTS");
    label(165, 6, 148, .43f, GOLD, "Up / Down   Choose", true);
    for (int i = 0; i < CHECKPOINT_COUNT; i++) {
        const SaveData *s = &slots[i];
        int y = 35 + i * 42;
        C2D_DrawRectSolid(7, y, .17f, 306, 38, current_slot == i ? GOLD : HAZE);
        snprintf(text, sizeof text, "%02d", i + 1);
        label(13, y + 8, 31, .65f, INK, text, false);
        if (!occupied[i]) {
            label(54, y + 10, 240, .49f, INK, "Empty", false);
            continue;
        }
        snprintf(text, sizeof text, "%.2f km     %s     %s     %d camps", s->distance / 1000.f,
                 time_name(s->time_of_day), s->low_gear ? "Low" : "High", s->cabin_count);
        label(54, y + 2, 251, .46f, INK, text, false);
        snprintf(text, sizeof text, "X %.0f    Z %.0f    Hold %s    Lights %s", s->x, s->z,
                 save_drag(s) ? "on" : "off", save_lights(s) ? "on" : "off");
        if (saved_trips[i].job)
            snprintf(text, sizeof text, "%s    X %.0f   Z %.0f", jobs[saved_trips[i].job], s->x, s->z);
        label(54, y + 20, 251, .39f, INK, text, false);
    }
    const char *hint = net_active() ? "Save here. Return to solo to load."
                                    : "Field guide discoveries carry across slots.";
    if (confirmation == CONFIRM_SAVE) hint = "Press A again to replace this slot.";
    if (confirmation == CONFIRM_LOAD)
        hint = slots[current_slot].seed == home_seed &&
                       save_world(&slots[current_slot], files - world_files) == files - world_files
                   ? "Press X again to load this checkpoint."
                   : "X again for guest map. Manual saves only.";
    label(8, 171, 304, .44f, RUST, toast_t > 0 ? toast : hint, true);
    button(6, 200, 111, 34, confirmation == CONFIRM_SAVE ? "A   Replace" : "A   Save", INK, GOLD);
    button(122, 200, 112, 34, confirmation == CONFIRM_LOAD ? "X   Confirm" : "X   Load",
           net_active() || !occupied[current_slot] ? HAZE : INK, PAPER);
    button(239, 200, 75, 34, confirmation ? "Cancel" : "B   Back", RUST, PAPER);
}

static int guide_x(int i) {
    return 6 + 156 * (i % 2);
}
static int guide_y(int i) {
    return 26 + 20 * (i / 2);
}
static void secret_mark(void) {
    /* A crisp, round-ended question mark at native resolution. */
    static const int path[][2] = {{169, 91},  {172, 80},  {180, 71},  {191, 67}, {204, 66},
                                  {218, 69},  {228, 77},  {232, 88},  {231, 99}, {224, 109},
                                  {209, 119}, {202, 126}, {200, 134}, {200, 141}};
    for (size_t i = 0; i < sizeof path / sizeof *path; ++i) {
        if (i) C2D_DrawLine(path[i - 1][0], path[i - 1][1], INK, path[i][0], path[i][1], INK, 18, .85f);
        C2D_DrawCircleSolid(path[i][0], path[i][1], .85f, 9, INK);
    }
    C2D_DrawCircleSolid(200, 172, .85f, 11, INK);
}
static void field_guide(void) {
    static const char *const name[] = {"Pine Valley", "Redrock Canyon", "Frost Ridge"};
    char text[104];
    int first = field_first(&field), found = 0;
    for (int i = 0; i < field.count; ++i)
        found += guide.entry[field.ids[i]].photos != 0;
    C2D_DrawRectSolid(0, 0, .12f, 320, 24, INK);
    label(8, 3, 143, .51f, PAPER, name[field.climate], false);
    snprintf(text, sizeof text, "%d / %d found     %d / %d", found, field.count, first / FIELD_PAGE + 1,
             field_pages(&field));
    label(157, 4, 155, .44f, GOLD, text, true);
    for (int i = 0; i < FIELD_PAGE && first + i < field.count; i++) {
        int k = field.ids[first + i];
        bool known = guide.entry[k].photos > 0;
        int x = guide_x(i), y = guide_y(i);
        bool selected = first + i == field.cursor;
        C2D_DrawRectSolid(x, y, .34f, 152, 18, selected ? GOLD : known ? INK : HAZE);
        snprintf(text, sizeof text, "%02d", first + i + 1);
        label(x + 5, y + 1, 21, .43f, known && !selected ? GOLD : INK, text, false);
        label(x + 27, y + 1, 121, .44f, known && !selected ? PAPER : INK,
              known ? world_animal_note(k) : "???", false);
    }
    const Entry *e = &guide.entry[gallery_kind];
    const char *a = world_habitat_hint(gallery_kind, field.climate, 0);
    const char *b = world_habitat_hint(gallery_kind, field.climate, 1);
    const char *c = world_habitat_hint(gallery_kind, field.climate, 2);
    if (*a)
        snprintf(text, sizeof text, "%s%s%s%s%s", a, *b ? "  /  " : "", b, *c ? "  /  " : "", c);
    else
        snprintf(text, sizeof text, "No confirmed range");
    label(8, 146, 304, .45f, RUST, text, false);
    if (e->photos) {
        snprintf(text, sizeof text, "%s    /    Photos %u    /    Closest %.1f m",
                 world_animal_rarity(gallery_kind), (unsigned)e->photos, e->closest_cm * .01f);
        label(8, 164, 304, .43f, INK, text, false);
        label(8, 181, 304, .43f, INK, world_animal_fact(gallery_kind), false);
    } else {
        label(8, 164, 304, .43f, INK,
              *a ? "Match this habitat on Map + and take a photo."
                 : "Only a photograph can confirm this sighting.",
              false);
        label(8, 181, 304, .41f, INK, "D-pad   Browse    Circle Pad   Turn    ZL/ZR   Zoom", false);
    }
    button(6, 204, 66, 30, "L  Prev", INK, PAPER);
    button(76, 204, 96, 30, "X  World", INK, GOLD);
    button(176, 204, 66, 30, "R  Next", INK, PAPER);
    button(246, 204, 68, 30, "B  Back", RUST, PAPER);
}
static void field_input(u32 down) {
    if ((down & (KEY_B | KEY_START)) || tap(246, 204, 68, 30)) {
        gallery = false;
        return;
    }
    if ((down & KEY_X) || tap(76, 204, 96, 30))
        field_open(&field, (field.climate + 1) % WORLD_COUNT, -1);
    else if ((down & KEY_L) || tap(6, 204, 66, 30))
        field_page(&field, -1);
    else if ((down & KEY_R) || tap(176, 204, 66, 30))
        field_page(&field, 1);
    else if (down & KEY_DUP)
        field_move(&field, -2);
    else if (down & KEY_DDOWN)
        field_move(&field, 2);
    else if (down & KEY_DLEFT)
        field_move(&field, -1);
    else if (down & KEY_DRIGHT)
        field_move(&field, 1);
    else {
        int first = field_first(&field);
        for (int i = 0; i < FIELD_PAGE && first + i < field.count; ++i)
            if (tap(guide_x(i), guide_y(i), 152, 18)) field.cursor = first + i;
    }
    if (gallery_kind != field.ids[field.cursor]) {
        guide_angle = 0;
        guide_zoom = 1;
    }
    gallery_kind = field.ids[field.cursor];
}
static void viewfinder(void) {
    char s[96];
    if (!review || snap_request) {
        live = world_photo_frame(cam_x, cam_y, cam_z, lens_x, lens_y, lens_z, anim_t, zoom);
        live.truck_view = selfie;
        if (snap_request) snap = live;
    }
    const PhotoFrame *frame = review > 0 ? &snap : &live;
    C2D_DrawRectSolid(0, 0, .12f, 320, 28, INK);
    draw_text(10, 4, .54f, PAPER, review > 0 ? "LAST PHOTO" : selfie ? "TRUCK VIEW" : "CAMERA");
    snprintf(s, sizeof s, "%.1fx    /    %d in frame", zoom, frame->animals);
    label(139, 6, 173, .46f, GOLD, s, true);
    /* Lens scale. The active tick follows the optical field of view. */
    label(6, 35, 64, .41f, INK, "ZL / Down", false);
    label(250, 35, 64, .41f, INK, "ZR / Up", true);
    C2D_DrawRectSolid(76, 42, .2f, 168, 2, HAZE);
    for (int i = 0; i < 4; i++)
        C2D_DrawRectSolid(76 + 56 * i, 39, .22f, 2, 8, INK);
    C2D_DrawRectSolid(73 + (zoom - 1) * 56, 37, .34f, 8, 12, RUST);
    if (!frame->count) {
        label(10, 85, 300, .56f, INK, selfie ? "Frame your truck" : "Look for movement", true);
        label(10, 112, 300, .45f, RUST,
              selfie ? "Orbit with either stick. L + R recentres."
                     : "Zoom to photograph animals up to 46 m away",
              true);
    } else {
        int row = 0;
        for (int k = 0; k < ANIMAL_KINDS; k++) {
            if (!frame->number[k]) continue;
            int h = frame->count <= 4 ? 27 : 112 / frame->count, y = 60 + h * row++;
            bool known = guide.entry[k].photos;
            bool unlocked = review > 0 && photo_has(&new_entries, k);
            C2D_DrawRectSolid(7, y, .20f, 306, h - 2, unlocked ? GOLD : HAZE);
            float size = fminf(.47f, h * .022f);
            float top = y + (h - size * 30) * .5f - 1;
            label(13, top, 152, size, INK, known ? world_animal_note(k) : "Unknown species", false);
            snprintf(s, sizeof s, "%s%s%d", unlocked ? "New  " : "", frame->number[k] > 1 ? "x" : "",
                     frame->number[k]);
            if (frame->number[k] == 1) snprintf(s, sizeof s, "%s", unlocked ? "New" : known ? "" : "?");
            label(170, top, 67, size, RUST, s, true);
            snprintf(s, sizeof s, "%.1f m", frame->range[k]);
            label(242, top, 67, size, INK, s, true);
        }
    }
    button(6, 175, 126, 24, selfie ? "Y   Wildlife" : "Y   My truck", selfie ? GOLD : HAZE, INK);
    label(136, 179, 178, .41f, RUST,
          toast_t > 0 ? toast
          : selfie    ? "Sticks orbit    L/R turn"
                      : "Sticks aim    L/R pan",
          true);
    button(6, 204, 132, 30,
           shutter > 0    ? "Capturing"
           : photo_busy() ? "Saving..."
                          : "A    Take photo",
           shutter > 0 ? GOLD : INK, shutter > 0 ? INK : GOLD);
    button(144, 204, 94, 30, "X  Camera roll", INK, GOLD);
    button(244, 204, 70, 30, "B   Back", RUST, PAPER);
}

static void meet_screen(void) {
    char s[56];
    C2D_DrawRectSolid(0, 0, .12f, 320, 29, INK);
    label(10, 5, 180, .55f, PAPER, "Meet a driver", false);
    snprintf(s, sizeof s, "You   P%d", net_slot());
    label(225, 6, 86, .47f, GOLD, s, true);
    int row = 0;
    for (int i = 1; i <= NET_PLAYERS; i++) {
        if (i == net_slot()) continue;
        const NetPose *p = peer[i];
        int y = 35 + 45 * row++;
        bool focus = selection == i && p && selected_id == p->id;
        u32 color = focus ? PAPER : INK;
        C2D_DrawRectSolid(6, y, .31f, 308, 41, focus ? INK : HAZE);
        C2D_DrawRectSolid(6, y, .33f, 6, 41, p ? driver_ink(i) : PAPER);
        snprintf(s, sizeof s, "P%d", i);
        label(15, y + 10, 40, .53f, color, s, true);
        label(58, y + 10, 99, .51f, color,
              p           ? rig_spec(p->rig)->name
              : net_id(i) ? "Syncing"
                          : "Open seat",
              false);
        if (!p) continue;
        const char *state = !contact[i]            ? "Signal lost"
                            : p->ping              ? "Honk"
                            : p->flags & NET_WRECK ? "Rolled"
                            : p->flags & NET_FIXED ? "Paused"
                            : (p->kit & KIT_CARGO) ? "Cargo"
                            : p->tow               ? "Winching"
                            : i == 1               ? "Host"
                                                   : "Driving";
        label(157, y + 12, 77, .43f, focus ? GOLD : INK, state, true);
        float d = hypotf(car.x - p->x, car.z - p->z);
        if (d >= 1000)
            snprintf(s, sizeof s, "%.1f km", d / 1000);
        else
            snprintf(s, sizeof s, "%.0f m", d);
        label(236, y + 10, 72, .48f, color, s, true);
    }
    bool ready = contact[selection] && net_id(selection) == selected_id;
    label(6, 175, 308, .425f, INK, "Tap a row or use Up / Down to choose a truck", true);
    button(6, 201, 116, 33, "B   Back", INK, PAPER);
    snprintf(s, sizeof s, "A   Meet P%d", selection);
    button(128, 201, 186, 33, ready ? s : "Choose driver", ready ? RUST : HAZE, ready ? PAPER : INK);
}

static void dashboard(void) {
    char s[96];
    C2D_DrawRectSolid(0, 0, .12f, 320, 24, INK);
    C2D_DrawTriangle(7, 17, GOLD, 14, 5, GOLD, 21, 17, GOLD, .44f);
    C2D_DrawTriangle(16, 17, PAPER, 22, 9, PAPER, 28, 17, PAPER, .44f);
    if (paused)
        draw_text(34, 3, .54f, PAPER, "SLOW TRAIL");
    else
        button(33, 2, 91, 20, "Trips  +", GOLD, INK);
    snprintf(s, sizeof s, "%s / %s / %s", time_name(time_of_day), weather.name,
             net_active() ? net_status() : "Solo");
    label(126, 5, 132, .41f, GOLD, s, true);
    snprintf(s, sizeof s, "$%u", (unsigned)book.account.cash);
    label(260, 3, 56, .48f, PAPER, s, true);
    if (paused) {
        draw_text(9, 30, .55f, INK, "Local play   /   1 to 4 drivers");
        if (!net_active()) button(218, 26, 94, 24, "L   Worlds", INK, GOLD);
        label(10, 52, 302, .43f, toast_t > 0 ? RUST : INK,
              toast_t > 0               ? toast
              : !guest && !home_drive() ? "Guest map. Down for manual saves."
              : net_active()            ? "Tap Meet when driving to regroup."
                                        : "Host here. Up to three other systems can join.",
              false);
        if (net_active())
            button(8, 73, 304, 33, "Y    Leave convoy", RUST, PAPER);
        else {
            button(8, 73, 149, 33, "Y    Host", INK, GOLD);
            button(163, 73, 149, 33, "R    Join", INK, GOLD);
        }
        if (quit_warning)
            button(8, 109, 304, 22, "Save failed. X again quits without retrying.", RUST, PAPER);
        else if (!diagnostics)
            button(8, 109, 304, 22, "Left    Trips  /  Garage  /  Atlas  /  Awards", GOLD, INK);
        if (diagnostics && !quit_warning) {
            snprintf(s, sizeof s, "Peak %.0f ms  %s    /    SD%s %.0f ms", peak_frame, peak_stage,
                     foreground_save ? "*" : "", peak_save);
            label(9, 112, 301, .43f, RUST, s, false);
            snprintf(s, sizeof s, "%.1f ms   GPU %.1f ms   CMD %.0f%%", frame_ms, C3D_GetDrawingTime(),
                     100 * C3D_GetCmdBufUsage());
            label(9, 133, 301, .45f, INK, s, false);
            snprintf(s, sizeof s, "%d tris   %d tiles   %lu KB free", world_tris(), world_ready_count(),
                     (unsigned long)linearSpaceFree() / 1024);
            label(9, 150, 301, .45f, INK, s, false);
        } else {
            label(9, 133, 302, .44f, INK, "Up high   Down low   Left hold off   Right hold on", false);
            button(8, 149, 146, 21, inverted ? "ZL   Pad Y inverted" : "ZL   Pad Y normal", INK, GOLD);
            button(159, 149, 153, 21, "ZR   Fuel + crew", INK, GOLD);
        }
        button(8, 172, 89, 24, "Up   Guide", INK, GOLD);
        button(101, 172, 119, 24, "Right   Camera roll", INK, GOLD);
        button(224, 172, 88, 24, "Down   Saves", INK, GOLD);
        button(8, 200, 149, 34, "A   Resume", INK, PAPER);
        button(163, 200, 149, 34,
               quit_warning    ? "X    Quit anyway"
               : !home_drive() ? "X   Quit"
                               : "X   Save & quit",
               RUST, PAPER);
        return;
    }
    chart();
    float rut = fmaxf(fmaxf(car.sink[0], car.sink[1]), fmaxf(car.sink[2], car.sink[3]));
    if (car.tipped) {
        button(CAMP_X, 27, 117, 56, "X   Reset", RUST, PAPER);
    } else {
        snprintf(s, sizeof s, "%02d km/h", (int)(fabsf(car.speed) * 3.6f + .5f));
        label(CAMP_X, 27, 72, .63f, INK, s, false);
        const char *gear = car.floating        ? "FLOAT"
                           : car.speed < -.1f  ? "REV"
                           : drive_modes.crawl ? "CRAWL"
                           : car.low           ? "LOW"
                                               : "HIGH";
        static const char *const terrain[] = {"Dirt", "Rock", "Mud", "Sand", "Snow", "Water", "Ice"};
        snprintf(s, sizeof s, "%s  %s", gear, terrain[car.surface]);
        label(CAMP_X, 50, 70, .44f, RUST, s, false);
        if (rut > .015f)
            snprintf(s, sizeof s, "Sink %.0f cm", 100 * rut);
        else if (closest) {
            int id = contact[link_state.candidate] ? link_state.candidate : closest;
            snprintf(s, sizeof s, "P%d   %.0f m", id,
                     hypotf(car.x - contact[id]->x, car.z - contact[id]->z));
        } else
            snprintf(s, sizeof s, "%dm  %.1fkm", (int)car.y, car.distance / 1000.f);
        label(CAMP_X, 67, 71, .39f, INK, s, false);
        C2D_DrawRectSolid(271, 27, 0, 44, 56, INK);
        C2D_DrawRectSolid(292, 36, 0, 2, 18, HAZE);
        for (int i = 0; i < 4; ++i) {
            int y = i < 2 ? 31 : 49;
            bool locked = car.locks == 2 || (i >= 2 && car.locks);
            if (!(i % 2)) C2D_DrawRectSolid(280, y + 5, 0, 25, locked ? 4 : 2, locked ? GOLD : HAZE);
            u32 col = car.load[i] < .05f  ? hud_rgb(86, 109, 104)
                      : car.slip[i] > .2f ? hud_rgb(255, 93, 49)
                                          : PAPER;
            C2D_DrawRectSolid(i % 2 ? 301 : 277, y, 0, 8, 12, col);
        }
        label(272, 63, 42, .40f, GOLD, car.locks == 2 ? "BOTH" : car.locks ? "REAR" : "AUTO", true);
    }
    snprintf(s, sizeof s, "CAMPS %d   %s", world_cabin_count(), car.drag ? "HOLD" : "FREE");
    fuel_meter(&book.account, at_station(&car));
    label(CAMP_X, 114, 117, .40f, INK, s, false);
    CabinRow rows[3];
    int count = cabin_rows(rows, 2, car.x, car.z);
    for (int i = 0; i < count; i++) {
        char name[12];
        cabin_name(name, rows[i].z);
        snprintf(s, sizeof s, "%s   %.0f m", name, rows[i].dist);
        button(CAMP_X, CAMP_Y + i * CAMP_H, 117, CAMP_H - 2, s, HAZE, INK);
    }
    const char *hint = DRIVE_HINT;
    if (day_phase(time_of_day) == 3 && !car.lights) hint = "Night. Tap Lights for the headlamps.";
    if (car.depth > .05f)
        hint = car.low ? "Fording   /   Keep a steady throttle" : "Fording   /   Down for low range";
    if (car.winching) hint = "Pulling cable. Release Y to stop.";
    float split = world_trail(car.z).x - world_pass(car.z).x;
    if (split > 1 && split < 29 && fabsf(car.x - nearest_trail(car.x, car.z).x) < 14)
        hint = "Gold fork   /   Boulder climb to the pass";
    if (car.y > 320) hint = "High pass   /   Camera for the summit view";
    if (car.surface == SURF_ICE) hint = "Ice   /   Brake early. Ease into turns.";
    if (car.grade > .38f) hint = "C Stick orbits    /    L + R to center";
    TrailPoint ridge = world_spur(car.z), pass = world_pass(car.z);
    if (pass.x - ridge.x > 2 && pass.x - ridge.x < 22 && fabsf(car.x - pass.x) < 8)
        hint = "Faint track to the ridge   /   Try low range";
    if (car.rock > .06f && !car.low) hint = "Rocks   /   Down for low, Select for crawl";
    if (by_camp && fabsf(car.speed) < .25f)
        hint = guest ? "Cabin   /   Host can rest for all" : "Cabin   /   B + A to rest";
    if (car.floating) hint = "Floating   /   A or B to paddle, steer with Pad";
    if (car.grime > .2f && car.depth < .08f)
        hint = car.coat == 2 ? "Sand on the paint. Water washes it off."
                             : "Mud on the paint. A river washes it off.";
    if (world_bog(car.x, car.z) > .4f || car.sink[2] > .05f || car.sink[3] > .05f)
        hint = "Soft mud. Down for low, Select for steady crawl.";
    if (world_canyon(car.x, car.z) > .35f) hint = "Park at a supply crate and press A.";
    {
        float ox, oz;
        int item = 0;
        if (fabsf(car.speed) < .8f &&
            world_nearest_crate(car.x, car.z, 3.4f, car.parts, &ox, &oz, &item))
            hint = "Crate. Stop and press A.";
    }
    float rim = world_rim_x(car.z);
    float delta = rim - world_trail(car.z).x;
    if (delta > .5f && delta < 24 && fabsf(car.x - rim + .5f * delta) < 14)
        hint = "Turquoise fork   /   Take the rim in low range";
    if (delta >= 24 && fabsf(car.x - rim) < 4 && !car.low)
        hint = "Rim trail   /   Down for low, Select for crawl";
    if (split > 18 && fabsf(car.x - pass.x) < 24 && fracture_fork(fracture_crest(car.z)) > 1)
        hint = car.low ? "Split rock   /   Both sides lead up" : "Boulder fork   /   Down for low, Select to crawl";
    if (fabsf(fracture_crest(car.z)) < 15 && fabsf(pass.x - car.x) < 12)
        hint = "Summit   /   Cross the slabs to the rust ridge";
    char angle[64];
    if (raised_view && tilt_hint > 0) {
        snprintf(angle, sizeof angle, "View  %+.0f deg    /    L + R to center", elevation * 57.29578f);
        hint = angle;
    }
    if (car.tipped) hint = "Rolled over. Press X to recover.";
    if (!car.tipped && !link_state.towing && !link_state.towed && !car.winching) {
        Site target;
        if (active_trip(&trip.state)) {
            trip_hint(&trip.state, driver(), net_slot(), s, sizeof s);
            hint = s;
        } else if (route_pin(&target)) {
            const char *name =
                guide_pin.line >= 0 ? world_crawl_name(guide_pin.line) : place_title(board.pin);
            if (guide_pin.line >= 0) {
                Site start = trailhead_at(guide_pin, 0);
                const char *via = "Follow the diamond";
                if (guide_pin.line == MARBLE_PASS) {
                    Precinct p = world_precinct(guide_pin.region * 3);
                    via = car.x > p.x + 120  ? "Right across wash"
                          : car.x > p.x + 12 ? "Cross the viaduct"
                                             : "Climb to the top";
                } else if (guide_pin.line == CRAWL_MESA) {
                    if (target.x == world_trail(target.z).x)
                        via = "Road to crossing";
                    else if (target.z == world_ford_z(start.z - 40))
                        via = "Take the crossing";
                    else
                        via = "Follow the gorge";
                } else if (guide_pin.line == CRAWL_GRANITE)
                    via = "Gold pass";
                else if (car.z < 32)
                    via = "Right past Home";
                if (car.low)
                    snprintf(s, sizeof s, "%s  %.0f m   /   %s", name,
                             hypotf(start.x - car.x, start.z - car.z), via);
                else
                    snprintf(s, sizeof s, "%s   /   %s   /   Down for low", name, via);
            } else
                snprintf(s, sizeof s, "%s    %.0f m", name, hypotf(target.x - car.x, target.z - car.z));
            hint = s;
        } else if (gas > 0 && fabsf(car.speed) < .7f && car.rock > .05f)
            hint = car.locks ? "Try a new line. Put one tyre on the rock."
                             : "Tap axle diagram to lock the rear.";
        else if (car.distance < 5)
            hint = "Tap Map + to find the four rock trails.";
    }
    if (rut > .13f && fabsf(car.speed) < .5f && !car.tipped && !car.winching)
        hint = drive_modes.crawl ? "Bogged. Reverse out or hold Y to winch."
                                 : "Spinning. Brake, Down, Select, then hold A.";
    int target = link_state.candidate;
    if (link_state.towing || link_state.towed) {
        if (link_state.towing)
            snprintf(s, sizeof s, "Winching P%d    /    Release Y to unhook", link_state.target);
        else
            snprintf(s, sizeof s, "P%d pulling you    /    B holds brakes", link_state.puller);
        hint = s;
    } else if (contact[target] && !car.winching && !car.tipped &&
               !(rescue_job() && can_pull(objective(&trip.state), driver())) &&
               (!active_trip(&trip.state) || (contact[target]->flags & NET_WRECK))) {
        snprintf(s, sizeof s, "Hold Y to winch P%d    /    %.0f m", target,
                 hypotf(car.x - contact[target]->x, car.z - contact[target]->z));
        hint = s;
    }
    if (!car.tipped && !link_state.towing && !link_state.towed && !car.winching) {
        if (!book.account.tank)
            hint = book.account.reserve ? "Out of gas. Tap EMPTY to use a can."
                   : at_station(&car) && book.account.cash
                       ? "Out of gas. Tap EMPTY to fill up."
                       : "Out of gas. Tap EMPTY for help or call a friend.";
        else if (at_station(&car) && parked(&car))
            hint = book.account.delivery && station_index(car.z) == book.account.destination
                       ? "Delivery here. Tap PUMP then Fuel run."
                       : "Gas station. Tap the fuel gauge for service.";
        else if (book.account.delivery || fuel.pin || book.account.tank <= FUEL_MAX / 4) {
            Site p = station_at(fuel_target(&book.account, car.z));
            snprintf(s, sizeof s, "%s   %.0f m   /   Tap gauge for fuel",
                     book.account.delivery ? "Delivery" : "Blue pump", hypotf(car.x - p.x, car.z - p.z));
            hint = s;
        }
    }
    label(7, 180, 306, .46f, INK, toast_t > 0 ? toast : hint, false);
    button(4, 204, 74, 30, "Camera", INK, PAPER);
    button(82, 204, 74, 30, car.lights ? "Lights on" : "Lights", car.lights ? GOLD : INK,
           car.lights ? INK : PAPER);
    button(160, 204, 74, 30, present ? "Honk" : "Horn", INK, PAPER);
    button(238, 204, 78, 30, present ? "Meet" : "Local", RUST, PAPER);
}
/* Gravel and ford spray move in short parabolic arcs, one burst per
 * tyre. No lifetime allocations and no per-frame texture uploads. */
static int spray(Vtx *v, int n) {
    float speed = fabsf(car.speed);
    float slip = 0;
    for (int i = 0; i < 4; i++)
        if (car.load[i] > .04f) slip = fmaxf(slip, car.slip[i]);
    if ((slip < .19f && speed < (car.floating ? .35f : 2.5f)) || car.tipped || car.airborne) return n;
    bool water = car.depth > .06f;
    if (!water && (car.mud[0] + car.mud[1] + car.mud[2] + car.mud[3] > .15f)) return n;
    if (!water && slip < .19f && car.surface == SURF_ROCK) return n;
    bool white = water || car.surface == SURF_SNOW || car.surface == SURF_ICE,
         mud = car.surface == SURF_MUD;
    float sx = sinf(car.yaw), sz = cosf(car.yaw);
    /* A spreading pair of broken foam lines while the body floats. */
    if (car.floating) {
        float direction = copysignf(1, car.speed);
        for (int k = -1; k <= 1; k += 2)
            for (int j = 0; j < 9; j++) {
                float u = (j + fmodf(3 * anim_t, 1)) / 9.f;
                float length = (.8f + speed * 1.3f) * u;
                float w = k * (.93f + length * .36f), d = direction * (.82f - length);
                float x = car.x - world_origin_x() + sx * d + sz * w,
                      z = car.z - world_origin_z() + sz * d - sx * w;
                float nx = x + .38f * (k * sz * .36f - direction * sx),
                      nz = z - .38f * (k * sx * .36f + direction * sz);
                float r = k * (.13f - .09f * u);
                n = mesh_quad(v, n, MODEL_CAP, x, .028f, z, x + r * sz, .028f, z - r * sx, nx + r * sz,
                              .028f, nz - r * sx, nx, .028f, nz, .72f - .36f * u, .92f - .31f * u,
                              .96f - .28f * u, 1);
            }
    }
    int count = water ? 30 : slip > .19f ? 28 : 14;
    for (int i = 0; i < count; i++) {
        float age = fmodf(anim_t * 2.8f + i * .618f, 1);
        float w = (i % 2 ? 1 : -1) * (.82f + age * (water ? .9f : .29f));
        float d = -copysignf(1.15f + age * speed * .21f, car.speed);
        if (!water && slip > .19f) {
            int k = i % 4;
            if (car.load[k] < .04f || car.slip[k] < .14f) continue;
            w = -w;
            d = (k < 2 ? 1.06f : -1.06f) -
                copysignf(.24f + age * (speed * .21f + 1.4f * car.slip[k]), car.speed);
        }
        float x = car.x + sx * d + sz * w, z = car.z + sz * d - sx * w;
        float y = (water ? 0 : world_height(x, z)) + .06f + (water ? 2.3f : 1.0f) * age * (1 - age);
        x -= world_origin_x();
        z -= world_origin_z();
        float a = (water ? .064f : .032f) * (1 - .6f * age);
        n = mesh_tri(v, n, MODEL_CAP, x - sz * a, y, z + sx * a, x + sz * a, y, z - sx * a, x,
                     y + a * 1.6f, z,
                     white ? .78f
                     : mud ? .36f
                           : .84f,
                     white ? .88f
                     : mud ? .23f
                           : .65f,
                     white ? .96f
                     : mud ? .14f
                           : .42f,
                     1);
    }
    return n;
}
/* Every visible driver owns one cone, even with our own lights off. */
static void active_lamps(int count) {
    for (int i = 0; i < NET_PLAYERS; i++)
        C3D_BoolUnifSet(GPU_VERTEX_SHADER, u_lamps_on + i, i < count);
}
static void headlights(float ox, float oz, float daylight) {
    Beam lamps[NET_PLAYERS];
    int count = convoy_beams(lamps, &car, peer, ox, oz);
    active_lamps(count);
    if (!count) return;
    float power = clampf((1.f - daylight) * 1.26f, .10f, 1.f);
    C3D_FVUnifSet(GPU_VERTEX_SHADER, u_lamp_color, 1.15f * power, .93f * power, .62f * power, 0);
    for (int i = 0; i < count; i++) {
        const Beam *b = &lamps[i];
        C3D_FVUnifSet(GPU_VERTEX_SHADER, u_lamp_origin + i, b->x, b->y, b->z, 0);
        C3D_FVUnifSet(GPU_VERTEX_SHADER, u_lamp_forward + i, b->forward[0], b->forward[1], b->forward[2],
                      1.f / 42.f);
        C3D_FVUnifSet(GPU_VERTEX_SHADER, u_lamp_side + i, b->side[0], b->side[1], b->side[2], 0);
        C3D_FVUnifSet(GPU_VERTEX_SHADER, u_lamp_up + i, b->up[0], b->up[1], b->up[2], 0);
    }
}
static void render(float dt) {
    if (map_open) {
        C2D_Prepare();
        C2D_TextBufClear(text_buf);
        C2D_TargetClear(target_top, INK);
        C2D_SceneBegin(target_top);
        chart();
        C2D_TargetClear(target_bot, PAPER);
        C2D_SceneBegin(target_bot);
        chart_menu(&car, choice, guide_pin, active_trip(&trip.state), cabin_tab ? &cabins : NULL);
        return;
    }
    if (album_active()) {
        C2D_Prepare();
        C2D_TextBufClear(text_buf);
        album_draw(target_top, target_bot);
        return;
    }
    float sr, sg, sb, tr, tg, tb;
    sky_and_tint(&sr, &sg, &sb, &tr, &tg, &tb);
    bool awards = board.open && board.page == AWARDS;
    bool garage = awards || (board.open && board.page == GARAGE);
    if (!gallery && !garage) weather_tint(weather, &sr, &sg, &sb, &tr, &tg, &tb);
    float ox = world_origin_x(), oz = world_origin_z();
    float heading = photo_mode ? photo_yaw : car.yaw + cam_orbit;
    float fx = sinf(heading), fz = cosf(heading);
    float tx = car.x, tz = car.z, ty = car.y + 2.66f;
    float sky_clock = time_of_day;
    bool secret = gallery && !guide.entry[gallery_kind].photos && world_animal_secret(gallery_kind);
    if (garage) {
        cam_x = car.x;
        cam_z = car.z + 5.35f;
        ty = world_height(car.x, car.z) + 5.12f;
        cam_y = ty + 1.48f;
        sr = .75f;
        sg = .83f;
        sb = .75f;
        sky_clock = .36f;
        cam_ready = false;
    } else if (fuel.open && fuel.pour) {
        // Frame the filler, even when the recipient is behind the donor.
        Truck other;
        const Truck *t = &car;
        if (fuel.sent && peer[fuel.sent]) {
            convoy_truck(&other, peer[fuel.sent]);
            t = &other;
        }
        float c = cosf(t->yaw), s = sinf(t->yaw);
        tx = t->x + c * .55f - s * 1.2f;
        tz = t->z - s * .55f - c * 1.2f;
        ty = t->y + 1.54f;
        cam_x = tx + 2.65f * c - 2.85f * s;
        cam_z = tz - 2.65f * s - 2.85f * c;
        cam_y = fmaxf(t->y + 2.7f, world_mesh_height(cam_x, cam_z) + .35f);
        cam_ready = false;
    } else if (gallery) {
        float ay = world_height(car.x, car.z);
        /* Nose is local +Z. Park the camera on that side so the face points at the lens. */
        cam_x = car.x;
        cam_z = car.z + 5.35f;
        cam_y = ay + 1.9f;
        tx = car.x;
        tz = car.z;
        ty = ay + world_field_focus(gallery_kind);
        bool desert = field.climate == BIOME_REDROCK, ice = field.climate == BIOME_FROST;
        sr = desert ? .94f : ice ? .46f : .62f;
        sg = desert ? .785f : ice ? .63f : .78f;
        sb = desert ? .60f : ice ? .78f : .86f;
        sky_clock = .36f;
        cam_ready = false;
    } else if (photo_mode && !selfie) {
        cam_x = car.x;
        cam_z = car.z;
        cam_y = car.y + 1.8f;
        tx += fx * 12 * cosf(photo_pitch);
        tz += fz * 12 * cosf(photo_pitch);
        ty = cam_y + sinf(photo_pitch) * 12;
    } else {
        /* A close orbit should show the tyre contact, even on the low side.
         * Ease down toward hub height and keep the horizon out of a roll. */
        float side = fabsf(sinf(cam_orbit));
        float close = clampf((8.05f - cam_dist) / 2.55f, 0, 1);
        float inspect = fmaxf(close, side * .85f);
        if (car.tipped) inspect = 1;
        ty -= 1.38f * inspect;
        float anchor = car.y + 1.31f;
        float span = cam_dist;
        float incline = car.tipped || car.airborne ? 0 : car.pitch * cosf(cam_orbit);
        float follow = clampf(incline, -.42f, .42f) * .55f + clampf(incline - .42f, 0, .50f) * .88f;
        float y = car.y + 2.15f + cam_dist * .21f - 1.35f * inspect - cam_dist * follow;
        if (photo_mode) {
            /* Portrait view uses the driving boom's terrain clearance. */
            float rise;
            anchor = car.y + 1.10f;
            orbit_boom(8.5f, 0, photo_pitch, &span, &rise);
            y = anchor + rise;
        } else if (raised_view) {
            float rise;
            orbit_boom(cam_dist, y - anchor, elevation, &span, &rise);
            y = anchor + rise;
        } else {
            /* Reveal the downhill shoulder above the valley. A manual
             * orbit or a close tyre inspection still takes priority. */
            float ridge = clampf((car.y - 58) / 70, 0, 1) * (1 - inspect);
            float gap = fabsf(car.x - world_rim_x(car.z));
            if (gap < 14 && fabsf(car.x - world_trail(car.z).x) > 18)
                ridge = fmaxf(ridge, (1 - inspect) * clampf((14 - gap) / 8, 0, 1));
            /* Read the next gap over the cab at a split. Manual tilt,
             * close inspection and photo framing retain their full range. */
            float pass = world_pass(car.z).x;
            float climb = clampf((world_trail(car.z).x - pass - 15) / 18, 0, 1);
            float edge = fmaxf(car.x - pass, world_spur(car.z).x - car.x);
            climb *= clampf((34 - edge) / 15, 0, 1) * (1 - inspect);
            ridge = fmaxf(ridge, climb);
            y += 1.92f * ridge + 1.72f * climb;
            ty -= .47f * ridge;
            elevation = boom_angle(atan2f(y - anchor, span), 0);
        }
        float x = car.x - fx * span, z = car.z - fz * span;
        float k = cam_ready && !photo_mode ? 1 - expf(-10 * dt) : 1;
        /* Ease the aim from the road ahead to the cab and back. */
        pivot_blend += ((raised_view || photo_mode ? 1.f : 0.f) - pivot_blend) * k;
        ty += (anchor - ty) * pivot_blend;
        cam_x += (x - cam_x) * k;
        cam_z += (z - cam_z) * k;
        cam_y += (y - cam_y) * k;
        cam_ready = true;
        /* A rock face or a column should pull the view toward the cab
         * instead of lifting it over the whole canyon. */
        float dx = cam_x - tx, dz = cam_z - tz;
        float length = fmaxf(.1f, hypotf(dx, dz));
        float slope = fminf(1.08f + 2.72f * pivot_blend, (cam_y - anchor) / length);
        Precinct precinct = world_precinct((int)floorf(tz / 1200.f));
        float north = precinct_z(precinct);
        bool court = fabsf(tx - precinct.x) < 41.f && fabsf(tz - north) < 44.f;
        bool below = under_viaduct(car.x, car.y, car.z);
        int samples = length < 9.f ? 8 : 14;
        for (int i = 1; i <= samples; i++) {
            float u = (float)i / samples, d = u * length;
            float px = tx + dx * u, pz = tz + dz * u;
            float ground = fmaxf(0, below ? world_ground_sample(px, pz).height
                                          : world_height(px, pz) + world_rock_lift(px, pz)) +
                           .72f;
            if ((below && viaduct_pier(px, pz)) ||
                (court && naos_blocked(px - precinct.x, pz - north, precinct.key)) ||
                ground > anchor + fmaxf(1.06f, slope) * d) {
                /* In a narrow notch even a 2.9 m boom can end inside the
                 * wall. Stop before the last clear sample and trade the
                 * lost horizontal distance for height above the cab. */
                float keep = fminf(length, fmaxf(.65f, d - length / samples - .24f));
                if (keep < 2.9f) {
                    slope = fmaxf(slope, 4.9f / keep);
                    ty = anchor;
                }
                cam_x = tx + dx * (keep / length);
                cam_z = tz + dz * (keep / length);
                length = keep;
                break;
            }
            slope = fmaxf(slope, (ground - anchor) / d);
        }
        cam_y = anchor + length * slope;
        /* Keep the boom under a short span while the cab is beneath it. */
        if (below && world_cut_below(car.x, car.y, car.z))
            cam_y = fminf(cam_y, car.y + 4.8f);
    }
    if (photo_mode) {
        lens_x = tx - cam_x;
        lens_y = ty - cam_y;
        lens_z = tz - cam_z;
    }
    C3D_Mtx view;
    Mtx_LookAt(&view, FVec4_New(cam_x - ox, cam_y, cam_z - oz, 1), FVec4_New(tx - ox, ty, tz - oz, 1),
               FVec4_New(0, 1, 0, 0), false);
    C3D_RenderTargetClear(target_top, C3D_CLEAR_ALL, 0xa3c5d6ff, 0);
    C3D_FrameDrawOn(target_top);
    bind_shader();
    float lens = gallery ? guide_zoom : photo_mode ? zoom : 1.f;
    C3D_Mtx frame_projection;
    if (lens > 1.f)
        Mtx_PerspTilt(&frame_projection, 2 * atanf(PHOTO_HALF_TAN / lens), C3D_AspectRatioTop, .27f,
                      2600.f, false);
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, u_projection, lens > 1.f ? &frame_projection : &projection);
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, u_modelview, &view);
    C3D_FVUnifSet(GPU_VERTEX_SHADER, u_fog_color, sr, sg, sb, 1);
    C3D_FVUnifSet(GPU_VERTEX_SHADER, u_tint, 1, 1, 1, 1);
    C3D_FVUnifSet(GPU_VERTEX_SHADER, u_fog_range, 1600, 1.f / 400, 0, 0);
    active_lamps(0);
    C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
    int n = sky_model(models, cam_x - ox, cam_y, cam_z - oz, sr, sg, sb, sky_clock);
    if (!gallery && !garage) weather_sky(models, n, weather, sr, sg, sb);
    submit(models, n);
    C3D_DepthTest(true, GPU_GREATER, GPU_WRITE_ALL);
    if (garage) {
        n = showroom(models + SKY_CAP, &board, &car, net_active() ? net_slot() : 0);
        submit(models + SKY_CAP, n);
    } else if (gallery) {
        C3D_FVUnifSet(GPU_VERTEX_SHADER, u_tint, 1, 1, 1, 1);
        C3D_FVUnifSet(GPU_VERTEX_SHADER, u_fog_range, 30, 1.f / 500.f, 0, 0);
        float angle = (world_animal_flying(gallery_kind) ? .34f : .83f) +
                      (guide_angle != 0 ? guide_angle : .32f * sinf(anim_t * .48f));
        n = world_field_model(models + SKY_CAP, MODEL_CAP, gallery_kind, anim_t, car.x,
                              world_height(car.x, car.z), car.z, angle, field.climate,
                              !guide.entry[gallery_kind].photos);
        if (n) submit(models + SKY_CAP, n);
    } else {
        float far_plane =
            1.f / ((new_hw ? 1.f / 1800 : 1.f / 900) + weather.fog * .014f + weather.cloud * .002f);
        C3D_FVUnifSet(GPU_VERTEX_SHADER, u_tint, tr, tg, tb, 1);
        C3D_FVUnifSet(GPU_VERTEX_SHADER, u_fog_range, 18, 1.f / (far_plane - 18), .82f, 0);
        headlights(ox, oz, tg);
        world_draw_eye(cam_x, cam_y, cam_z, tx - cam_x, ty - cam_y, tz - cam_z, far_plane,
                       anim_t, submit);
        Vtx *truck = models + SKY_CAP;
        Vtx *scenery = truck + (NET_PLAYERS + 1) * MODEL_CAP;
        Vtx *weather_mesh = scenery + SITE_CAP + STATION_CAP;
        Vtx *tracks = weather_mesh + WEATHER_CAP;
        int pieces = ruts_draw(tracks, ox, oz);
        if (pieces) submit(tracks, pieces);
        int sites = sites_model(scenery, car.x, car.z, anim_t);
        Vtx *service_mesh = scenery + sites;
        int added = station_model(service_mesh, car.x, car.z);
        if (fuel.pour && !photo_mode) {
            Truck target, donor;
            const Truck *source = NULL, *vehicle = &car;
            if (fuel.sent && peer[fuel.sent]) {
                convoy_truck(&target, peer[fuel.sent]);
                vehicle = &target;
                source = &car;
            } else if (!fuel.sent && fuel.source > 0 && fuel.source <= NET_PLAYERS &&
                       peer[fuel.source]) {
                convoy_truck(&donor, peer[fuel.source]);
                if (hypotf(donor.x - car.x, donor.z - car.z) < 11) source = &donor;
            }
            if (!fuel.sent || source)
                added =
                    pouring(service_mesh, added, vehicle, source, fuel.pour, fuel.source >= PUMP_SOURCE,
                            fuel.action == FILL_CANS ? book.account.cans : 0);
        }
        if (trip.state.job == JOB_RESCUE) {
            Journey location = trip.state;
            bool complete = location.stage == JOB_DONE;
            location.stage = 0;
            Site w = objective(&location);
            if (hypotf(w.x - car.x, w.z - car.z) < 128) {
                float u = complete ? 1 : location.progress / 255.f;
                float roll = 1.45f * (1 - u * u * (3 - 2 * u));
                Truck wreck = {.x = w.x,
                               .z = w.z,
                               .yaw = .26f,
                               .rig = RIG_SCOUT,
                               .roll = roll,
                               .y = world_height(w.x, w.z) + .16f * sinf(2 * roll)};
                Vtx *vehicle = truck + NET_PLAYERS * MODEL_CAP;
                n = truck_model(vehicle, &wreck, 2, !complete);
                if (!complete && location.actor && location.progress) {
                    if (location.actor == net_slot())
                        n = tow_model(vehicle, n, &car, &wreck);
                    else if (peer[location.actor]) {
                        Truck partner;
                        convoy_truck(&partner, peer[location.actor]);
                        n = tow_model(vehicle, n, &partner, &wreck);
                    }
                }
                if (photo_mode) world_photo_wreck(vehicle, n);
                submit(vehicle, n);
            }
        }
        if (!photo_mode) {
            n = truck_model_with_cans(truck, &car, net_active() ? net_slot() : 0, ping,
                                      book.account.cans);
            n = spray(truck, n);
            submit(truck, n);
        }
        // Pack the three possible peer meshes contiguously. Submit once,
        // and use the same triangles for occlusion in the viewfinder.
        Vtx *fleet = photo_mode ? truck : truck + MODEL_CAP;
        int used = photo_mode && selfie
                       ? truck_model_with_cans(fleet, &car, net_active() ? net_slot() : 0, false,
                                               book.account.cans)
                       : 0;
        for (int i = 1; i <= NET_PLAYERS; i++) {
            if (!peer[i] || hypotf(peer[i]->x - car.x, peer[i]->z - car.z) >= 125) continue;
            Truck other;
            convoy_truck(&other, peer[i]);
            n = truck_model_with_cans(fleet + used, &other, i, peer[i]->ping, peer[i]->can_count);
            if (peer[i]->pour && !(fuel.pour && fuel.sent == i)) {
                int from = peer[i]->source;
                Truck giver;
                const Truck *source = NULL;
                if (from == net_slot())
                    source = &car;
                else if (from > 0 && from <= NET_PLAYERS && peer[from]) {
                    convoy_truck(&giver, peer[from]);
                    source = &giver;
                }
                if (source && hypotf(source->x - other.x, source->z - other.z) > 11) source = NULL;
                added = pouring(service_mesh, added, &other, source, peer[i]->pour / 256.f,
                                from >= PUMP_SOURCE, from == PUMP_CANS ? peer[i]->can_count : 0);
            }
            if (!photo_mode) {
                // The receive tick between physics and drawing can replace
                // a driver or warp a truck. Never draw a stale cable.
                int j = link_state.line[i], self = net_slot();
                bool pulling = link_state.line[self] == i && contact[i] &&
                               peer[i]->id == link_state.target_id &&
                               peer[i]->warp == link_state.target_warp;
                bool attached = j && contact[i] && peer[i]->tow == j && peer[i]->tow_id == net_id(j);
                if (pulling || (attached && j == self && peer[i]->tow_warp == link_state.warp))
                    n = tow_model(fleet + used, n, &car, &other);
                else if (attached && contact[j] && peer[j] && peer[i]->tow_warp == peer[j]->warp) {
                    Truck target;
                    convoy_truck(&target, peer[j]);
                    n = tow_model(fleet + used, n, &other, &target);
                }
            }
            used += n;
        }
        if (sites + added) {
            submit(scenery, sites + added);
            if (photo_mode) world_photo_sites(scenery, sites + added);
        }
        if (used) {
            if (photo_mode) world_photo_peer(fleet, used);
            submit(fleet, used);
        }
        active_lamps(0);
        C3D_FVUnifSet(GPU_VERTEX_SHADER, u_tint, 1, 1, 1, 1);
        n = weather_model(weather_mesh, weather, cam_x - ox, cam_y, cam_z - oz, anim_t);
        if (n) submit(weather_mesh, n);
    }
    C2D_Prepare();
    C2D_TextBufClear(text_buf);
    if (awards) {
        C2D_SceneBegin(target_top);
        char title[52];
        snprintf(title, sizeof title, "ACHIEVEMENTS     %d / %d", __builtin_popcount(book.earned),
                 AWARD_COUNT);
        C2D_DrawRectSolid(10, 10, .5f, 194, 25, INK);
        label(18, 15, 178, .46f, GOLD, title, false);
        unsigned bit = 1u << board.row;
        C2D_DrawRectSolid(10, 202, .5f, 264, 28, INK);
        C2D_DrawRectSolid(10, 202, .55f, 82, 28, GOLD);
        label(12, 208, 78, .44f, INK,
              book.livery & bit   ? "FITTED"
              : book.earned & bit ? "READY"
                                  : "PREVIEW",
              true);
        label(102, 207, 162, .51f, PAPER, award_info(&challenges, board.row)->prize, false);
    } else if (garage) {
        C2D_SceneBegin(target_top);
        int row = board.row;
        const char *text = rig_spec(garage_rig(row, book.rig))->name;
        C2D_DrawRectSolid(10, 10, .5f, 126, 25, INK);
        label(16, 14, 114, .52f, PAPER, text, false);
        if (row >= 6 ? !(book.account.owned & (1u << garage_rig(row, 0)))
                     : cost(row) > badge_count(&book)) {
            C2D_DrawRectSolid(136, 10, .5f, 81, 25, GOLD);
            label(138, 15, 77, .42f, INK, "PREVIEW", true);
        }
    }
    if (!paused && !photo_mode && !meet && reward_time > 0) {
        C2D_SceneBegin(target_top);
        const Achievement *a = award_info(&challenges, reward_row);
        C2D_DrawRectSolid(60, 9, .5f, 280, 39, INK);
        C2D_DrawRectSolid(60, 9, .55f, 4, 39, GOLD);
        char text[70];
        snprintf(text, sizeof text, "+$50    /    %s", a->name);
        label(68, 11, 264, .49f, GOLD, text, true);
        snprintf(text, sizeof text, "%s    /    Trips +   >   Awards", a->prize);
        label(68, 30, 264, .40f, PAPER, text, true);
    }
    if (secret) {
        C2D_SceneBegin(target_top);
        secret_mark();
    }
    if (photo_mode && shutter > 0 && !snap_request) {
        /* A rolling pair of shutter curtains on the frame AFTER capture.
         * Keep interface graphics out of the saved BMP. */
        C2D_SceneBegin(target_top);
        float cover = clampf(fminf((.26f - shutter) * 12, shutter * 6.4f), 0, 1);
        float h = 120 * cover * cover * (3 - 2 * cover);
        u32 black = hud_rgb(12, 22, 23);
        C2D_DrawRectSolid(0, 0, .98f, 400, h, black);
        C2D_DrawRectSolid(0, 240 - h, .98f, 400, h, black);
    }
    C2D_TargetClear(target_bot, PAPER);
    C2D_SceneBegin(target_bot);
    if (fuel.open)
        fuel_draw(&fuel, &book.account, &car, net_slot(), contact, toast_t > 0 ? toast : NULL);
    else if (roster)
        meet_screen();
    else if (board.open)
        board_draw(&board, &trip, &book, &car, guest, time_of_day, toast_t > 0 ? toast : NULL,
                   &challenges);
    else if (slots_open)
        slot_screen();
    else if (gallery)
        field_guide();
    else if (photo_mode)
        viewfinder();
    else
        dashboard();
    if (snap_request) {
        if (photo_mode) {
            snap_fb = gfxGetFramebuffer(GFX_TOP, GFX_LEFT, &snap_fw, &snap_fh);
            if (!snap_fb) toast_set("Could not capture the picture.");
        }
        snap_request = false;
    }
}
static void scene_init(void) {
    vshader_dvlb = DVLB_ParseFile((u32 *)vshader_shbin, vshader_shbin_size);
    if (!vshader_dvlb) svcBreak(USERBREAK_PANIC);
    shaderProgramInit(&program);
    shaderProgramSetVsh(&program, &vshader_dvlb->DVLE[0]);
    C3D_BindProgram(&program);
    u_projection = shaderInstanceGetUniformLocation(program.vertexShader, "projection");
    u_modelview = shaderInstanceGetUniformLocation(program.vertexShader, "modelView");
    u_tint = shaderInstanceGetUniformLocation(program.vertexShader, "tint");
    u_fog_color = shaderInstanceGetUniformLocation(program.vertexShader, "fogColor");
    u_fog_range = shaderInstanceGetUniformLocation(program.vertexShader, "fogRange");
    u_lamps_on = shaderInstanceGetUniformLocation(program.vertexShader, "lampsOn");
    u_lamp_origin = shaderInstanceGetUniformLocation(program.vertexShader, "lampOrigin");
    u_lamp_forward = shaderInstanceGetUniformLocation(program.vertexShader, "lampForward");
    u_lamp_side = shaderInstanceGetUniformLocation(program.vertexShader, "lampSide");
    u_lamp_up = shaderInstanceGetUniformLocation(program.vertexShader, "lampUp");
    u_lamp_color = shaderInstanceGetUniformLocation(program.vertexShader, "lampColor");
    Mtx_PerspTilt(&projection, C3D_AngleFromDegrees(52.0f), C3D_AspectRatioTop, 0.27f, 2600.0f, false);
    text_buf = C2D_TextBufNew(2048);
    models = linearAlloc(
        (SKY_CAP + (NET_PLAYERS + 1) * MODEL_CAP + WEATHER_CAP + SITE_CAP + RUTS_CAP + STATION_CAP) *
        sizeof(Vtx));
    if (!models || !text_buf) svcBreak(USERBREAK_PANIC);
}
static void camera(void) {
    photo_mode = !photo_mode;
    selfie = false;
    if (!car.airborne && !car.tipped) car.speed = car.slide = 0;
    car.winching = false;
    cam_ready = false;
    toast_t = 0;
    if (photo_mode) {
        zoom = 1;
        review = shutter = 0;
        photo_yaw = car.yaw + cam_orbit;
        photo_pitch = 0;
    }
}
static void open_album(void) {
    if (photo_busy()) {
        toast_set("Saving photo. Open the roll shortly.");
        return;
    }
    toast_t = shutter = review = 0;
    if (!album_open(files->dir, last_photo)) toast_set("Not enough memory to open photos.");
}
static bool update(float dt) {
    collect_save(false);
    hidScanInput();
    u32 down = hidKeysDown();
    /* The buttons for Resume, Back, Host and Join double as driving controls.
     * A menu press stays consumed until release, including across a join. */
    consumed_keys &= hidKeysHeld();
    if (!(hidKeysHeld() & KEY_Y)) rescue_latched = false;
    if (!paused || (down & ~(KEY_X | KEY_TOUCH)) != 0) quit_warning = false;
    if (paused || gallery || photo_mode || meet)
        consumed_keys |= down & (KEY_A | KEY_B | KEY_Y | KEY_R | KEY_L);
    touch_x = touch_y = -1;
    if (down & KEY_TOUCH) {
        touchPosition t;
        hidTouchRead(&t);
        touch_x = t.px;
        touch_y = t.py;
    }
    ping = honk = false;
    gas = 0;
    if (toast_t > 0) toast_t -= dt;
    trip.input &= ~ACTION_PULL;
    retry_t -= dt;
    car.wetness = weather.wetness;
    car.snow = weather.snow;
    if (fuel.pour && (fuel.pour += dt / 2.35f) >= 1) fuel.pour = 0;
    if (fuel.open)
        handle_fuel(down);
    else if (roster)
        meet_input(down);
    else if (map_open)
        map_input(down, dt);
    else if (board.open)
        handle_board(down, dt);
    else if (album_active())
        album_input(down, dt);
    else if (slots_open)
        slot_input(down);
    else if (gallery) {
        circlePosition pad;
        hidCircleRead(&pad);
        float turn = pad_axis(pad.dx, 0);
        if (turn) {
            if (guide_angle == 0) guide_angle = .32f * sinf(anim_t * .48f);
            guide_angle += turn * dt * 2.7f;
        }
        guide_zoom = clampf(guide_zoom + dt * axis(hidKeysHeld(), KEY_ZR, KEY_ZL), 1.f, 1.75f);
        field_input(down);
    } else if (!meet && !photo_mode &&
               ((!paused && tap(197, 84, 117, 30)) ||
                (paused && ((down & KEY_ZR) || (!diagnostics && tap(159, 148, 154, 22)))))) {
        open_fuel();
    } else if ((!meet && !photo_mode && !paused && tap(0, 0, 126, 25)) ||
               (paused && ((down & KEY_DLEFT) || (!diagnostics && tap(8, 109, 304, 22))))) {
        paused = board.open = true;
        board.confirm = false;
        board.row = active_trip(&trip.state) ? trip.state.job - 1 : 0;
        board.page = TRIPS;
        toast_t = 0;
    } else if (paused) {
        if ((down & (KEY_A | KEY_START | KEY_B)) || tap(8, 200, 149, 34))
            paused = false;
        else if ((down & KEY_X) || tap(163, 200, 149, 34)) {
            if (quit_warning || save_game(true)) return false;
            quit_warning = true;
        } else if (!net_active() && ((down & KEY_L) || tap(218, 26, 94, 24))) {
            if (save_game(true)) {
                change_world = true;
                return false;
            }
            toast_set("Save failed. Staying in this world.");
        } else if (!diagnostics && ((down & KEY_ZL) || tap(8, 149, 146, 21))) {
            if (camera_set_inverted(!inverted)) {
                inverted = !inverted;
                toast_set(inverted ? "Circle Pad down lifts the view."
                                   : "Circle Pad up lifts the view.");
            } else
                toast_set("Could not save camera setting.");
        } else if (down & KEY_SELECT)
            diagnostics = !diagnostics;
        else if ((down & KEY_Y) || tap(8, 73, net_active() ? 304 : 149, 33))
            convoy(true);
        else if (!net_active() && ((down & KEY_R) || tap(163, 73, 149, 33)))
            convoy(false);
        else if ((down & KEY_DRIGHT) || tap(101, 172, 119, 24))
            open_album();
        else if ((down & KEY_DDOWN) || tap(224, 172, 88, 24))
            open_slots();
        else if ((down & KEY_DUP) || tap(8, 172, 89, 24)) {
            field_open(&field, biome_world(), gallery_kind);
            gallery_kind = field.ids[field.cursor];
            guide_zoom = 1;
            guide_angle = 0;
            gallery = true;
        }
    } else if (photo_mode) {
        circlePosition pad, c;
        hidCircleRead(&pad);
        hidCstickRead(&c);
        u32 held = hidKeysHeld();
        float dx = camera_axis(pad.dx, c.dx, axis(held, KEY_DRIGHT, KEY_DLEFT));
        float dy = camera_axis(inverted ? -pad.dy : pad.dy, c.dy, 0);
        bool center = (held & KEY_L) && (held & KEY_R);
        dx = clampf(dx + camera_pair(held & KEY_L, held & KEY_R), -1, 1);
        float old_zoom = zoom;
        zoom = camera_zoom(zoom, camera_pair(held & KEY_ZL, held & KEY_ZR),
                           axis(held, KEY_DUP, KEY_DDOWN), dt);
        if ((down & KEY_Y) || tap(6, 175, 126, 24)) {
            selfie = !selfie;
            center = true;
            zoom = 1;
            cam_ready = false;
        }
        if (center) {
            photo_yaw = car.yaw + (selfie ? 2.52f : 0);
            photo_pitch = selfie ? .24f : 0;
        } else {
            photo_yaw -= dx * dt * 1.5f / zoom;
            photo_pitch = selfie ? boom_angle(photo_pitch, dy * dt * 1.25f / zoom)
                                 : aim_pitch(photo_pitch, dy * dt * .96f / zoom);
        }
        review = fmaxf(0, review - dt);
        shutter = fmaxf(0, shutter - dt);
        if ((zoom != old_zoom || dx || dy || center) && review > 0) {
            review = 0;
            toast_t = 0;
        }
        if ((down & (KEY_B | KEY_START)) || tap(244, 204, 70, 30))
            camera();
        else if ((down & KEY_X) || tap(144, 204, 94, 30))
            open_album();
        else if (!shutter && !photo_busy() && ((down & KEY_A) || tap(6, 204, 132, 30))) {
            snap_request = true;
            shutter = .26f;
            review = 0;
            sound_shutter();
        }
    } else if (down & KEY_START) {
        paused = true;
        toast_t = 0;
    } else if (!meet && tap(MAP_X, MAP_Y, MAP_W, MAP_H)) {
        map_open = paused = true;
        page = (AtlasView){car.x, car.z, 2};
        cabin_tab = false;
        cabin_map_open(&cabins, page);
        float best = INFINITY;
        for (int i = 0; i < TRAIL_COUNT; i++) {
            Site p = trailhead_at(trailhead_near(i, car.z), 0);
            float distance = hypotf(car.x - p.x, car.z - p.z);
            if (distance < best) {
                choice = i;
                best = distance;
            }
        }
        if (guide_pin.line >= 0) choice = guide_pin.line;
        toast_t = 0;
    } else if (!meet && tap(4, 204, 74, 30))
        camera();
    else if (!meet) {
        drive(dt, down);
        ruts_step(&car, dt);
        {
            int phase = day_phase(time_of_day);
            if (!guest) time_of_day = advance_day(time_of_day, dt);
            if (phase != 3 && day_phase(time_of_day) == 3 && !car.lights)
                toast_set("Night fell. Tap Lights.");
            else if (phase == 3 && day_phase(time_of_day) == 0)
                toast_set("Dawn.");
        }
        autosave_t += dt;
    }
    mark_stage("Drive", svcGetSystemTick());
    network(dt);
    mark_stage("Radio", svcGetSystemTick());
    expedition(dt);
    check_achievements(0);
    if (!paused && !photo_mode && !meet) {
        reward_time = fmaxf(0, reward_time - dt);
        if (!reward_time && unlocked) {
            reward_row = __builtin_ctz(unlocked);
            unlocked &= unlocked - 1;
            reward_time = 3.5f;
        }
    }
    queue_save();
    mark_stage("Tasks/SD", svcGetSystemTick());
    weather = weather_at(time_of_day, car.y, world_seed());
    if ((!paused || gallery || board.open) && !album_active()) anim_t += dt;
    sound_weather(paused ? 0 : weather.rain, paused ? 0 : weather.flash);
    sound_update(paused ? 0 : car.speed, gas, car.low, car.depth, honk,
                 (car.winching || link_state.towing || (trip.input & ACTION_PULL)) && !paused);
    return true;
}
/* Present both screens before SD reads and the initial terrain build.
 * A stage label also identifies how far startup got on real hardware. */
static void loading(const char *stage) {
    if (!C3D_FrameBegin(C3D_FRAME_SYNCDRAW)) return;
    C2D_Prepare();
    C2D_TextBufClear(text_buf);
    C2D_TargetClear(target_top, INK);
    C2D_SceneBegin(target_top);
    C2D_DrawTriangle(150, 96, GOLD, 184, 49, GOLD, 220, 96, GOLD, .44f);
    C2D_DrawTriangle(186, 96, PAPER, 217, 61, PAPER, 251, 96, PAPER, .45f);
    label(0, 110, 400, .95f, PAPER, "SLOW TRAIL", true);
    label(0, 149, 400, .48f, GOLD, "FUEL TRAILS   /   12.0", true);
    C2D_TargetClear(target_bot, PAPER);
    C2D_SceneBegin(target_bot);
    label(0, 103, 320, .56f, INK, stage, true);
    C3D_FrameEnd(0);
}
/* The title is entered only after the save worker and previous frame have
 * drained. Reopen all per-world data even if the same slot is picked. */
static void play_world(int index, bool chart_available) {
    files = &world_files[index];
    home_seed = solo.seed;
    inverted = camera_inverted();
    change_world = guest = meet = paused = roster = gallery = diagnostics = false;
    have_atlas = slots_open = quit_warning = rescue_latched = by_camp = false;
    tracking = foreground_save = book_dirty = parts_dirty = false;
    frame_ms = peak_frame = peak_save = autosave_t = toast_t = retry_t = anim_t = 0;
    peak_stage = "-";
    cam_dist = 8.05f;
    last_photo = gallery_kind = saved_parts = current_slot = confirmation = 0;
    guide = (Guide){0};
    book = (Logbook){.account = START_ACCOUNT};
    fuel = (Fuel){0};
    meter = (Meter){0};
    fuel_dirty = false;
    memset(convoy_pay, 0, sizeof convoy_pay);
    received_pay = 0;
    challenges = (Challenges){.region = index};
    reward_time = unlocked = 0;
    board = (Board){.pin = -1};
    if (!chart_available) toast_set("Map background unavailable.");
    loading("Opening logbook...");
    if (guide_load(files->guide, &guide)) {
        for (int i = 0; i < ANIMAL_KINDS; i++)
            if (guide.entry[i].photos) {
                gallery_kind = i;
                break;
            }
    }
    SaveStatus ledger = book_inspect(files->book, &book);
    if (ledger == SAVE_RECOVERED) toast_set("Logbook restored from backup.");
    if (ledger == SAVE_BLOCKED) {
        loading("Logbook unreadable. Check SD. Press B.");
        while (aptMainLoop()) {
            hidScanInput();
            if (hidKeysDown() & KEY_B) {
                change_world = true;
                break;
            }
            gspWaitForVBlank();
        }
        return;
    }
    loading("Building terrain...");
    trip_resume(&trip, &book, solo.seed);
    restore(&solo);
    /* The button to create or resume also drives. Wait for a release. */
    hidScanInput();
    consumed_keys = hidKeysHeld() & (KEY_A | KEY_B | KEY_Y | KEY_L | KEY_R);
    if (!parts_load(files->parts, &saved_parts)) toast_set("Check the SD card. Upgrade read failed.");
    car.parts = saved_parts;
    check_achievements(0);
    if (unlocked && toast_t <= 0) toast_set("Rewards ready. Tap Trips + then Awards.");
    unlocked = 0;
    weather = weather_at(time_of_day, car.y, world_seed());
    loading("Starting the drive...");
    sound_start();
    if (!active_trip(&trip.state) && toast_t <= 0)
        toast_set("A gas   B brake    Tap FUEL for cans and jobs");
    aptHookCookie hook;
    aptHook(&hook, on_apt, NULL);
    u64 prev = svcGetSystemTick();
    bool running = true;
    while (aptMainLoop()) {
        if (!C3D_FrameBegin(C3D_FRAME_SYNCDRAW)) continue;
        u64 now = svcGetSystemTick();
        float elapsed = (float)(now - prev) / SYSCLOCK_ARM11;
        prev = now;
        begin_timing(now);
        float dt = clampf(elapsed, 0, .1f);
        pump_photo(false);
        running = update(dt);
        mark_stage("Audio", svcGetSystemTick());
        if (running) {
            world_update(car.x, car.z);
            if (!meet && !car.airborne && survey_visit(car.x, car.z)) atlas_reveal(car.x, car.z);
            if (!paused && !meet && !album_active()) {
                world_wildlife_step(dt, car.speed);
                if (!photo_mode)
                    world_animal_contact(dt, anim_t, car.x, car.y, car.z, car.yaw, car.speed, car.slide);
                for (int i = 1; i <= NET_PLAYERS; i++) {
                    const NetPose *t = contact[i];
                    if (t && !(t->flags & (NET_STAGING | NET_FIXED)))
                        world_animal_contact(dt, anim_t, t->x, t->y, t->z, t->yaw, t->speed, t->slide);
                }
            }
            mark_stage("World", svcGetSystemTick());
            render(dt);
            mark_stage("Draw", svcGetSystemTick());
        }
        C3D_FrameEnd(0);
        if (!running) break;
    }
    aptUnhook(&hook);
    /* APT can end the loop immediately after the capture frame. Finish its
     * display transfer before draining and saving this world's records. */
    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
    collect_save(true);
    if (running)
        save_game(false);
    else
        pump_photo(true);
    net_close();
    sound_stop();
    album_close();
    world_free();
    C3D_FrameEnd(0);
}
int main(void) {
    gfxInitDefault();
    if (!C3D_Init(C3D_DEFAULT_CMDBUF_SIZE * 2) || !C2D_Init(C2D_DEFAULT_MAX_OBJECTS))
        svcBreak(USERBREAK_PANIC);
    target_top = C3D_RenderTargetCreate(240, 400, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
    target_bot = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);
    if (!target_top || !target_bot) svcBreak(USERBREAK_PANIC);
    C3D_RenderTargetSetOutput(target_top, GFX_TOP, GFX_LEFT, DISPLAY_TRANSFER_FLAGS);
    APT_CheckNew3DS(&new_hw);
    if (new_hw) osSetSpeedupEnable(true);
    scene_init();
    loading("Reading worlds...");
    bool chart_available = chart_init();
    int focus = 0;
    do {
        focus = choose_world(target_top, target_bot, text_buf, focus, new_hw, &solo);
        if (focus < 0) break;
        play_world(focus, chart_available);
    } while (change_world);
    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
    chart_free();
    linearFree(models);
    C3D_FrameEnd(0);
    C2D_TextBufDelete(text_buf);
    shaderProgramFree(&program);
    DVLB_Free(vshader_dvlb);
    C2D_Fini();
    C3D_Fini();
    gfxExit();
    return 0;
}
