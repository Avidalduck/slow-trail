#include <3ds.h>
#include <citro3d.h>
#include <citro2d.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <sys/stat.h>

#include "world.h"
#include "net.h"
#include "mesh.h"
#include "vshader_shbin.h"

#define DISPLAY_TRANSFER_FLAGS                                                                          \
    (GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) |                    \
     GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8) |      \
     GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO))

#include "model.h"
#include "controls.h"
#include "save.h"
#include "sound.h"

#define SAVE_PATH "sdmc:/3ds/slowtrail/alpine.bin"
#define GUIDE_PATH "sdmc:/3ds/slowtrail/guide.bin"
#define TRAIL_MAX 120
#define MAP_X 6
#define MAP_Y 29
#define MAP_W 184
#define MAP_H 144
#define CAMP_X 197
#define CAMP_Y 104
#define CAMP_H 23
#define DRIVE_HINT "Pad steer    A gas    B brake    B again to reverse"

typedef struct {
    float x, z, dist;
} CabinRow;
static Truck car;
static DriveModes drive_modes;
static NetPose peer;
static SaveData solo;
static bool guest, present, meet, ping, honk, new_hw, diagnostics;
static bool paused, photo_mode, cam_ready, by_camp, gallery;
static u32 consumed_keys;
static int gallery_kind;
static Guide guide;
static double time_of_day = .35;
static float anim_t, autosave_t, toast_t;
static float cam_x, cam_y, cam_z, cam_orbit, cam_dist = 8.05f, photo_yaw, photo_pitch;
static float trail_x[TRAIL_MAX], trail_z[TRAIL_MAX], gas;
static int trail_count, trail_head;
static char toast[96];
static int snap_kind, snap_request;
static float snap_range;
static u8 *snap_fb;
static u16 snap_fw, snap_fh;
static char photo_msg[80];
static int touch_x, touch_y;
static float frame_ms, peer_spin;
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
    snprintf(toast, sizeof toast, "%s", msg);
    toast_t = 3.4f;
}
static u32 hud_rgb(u8 r, u8 g, u8 b) {
    return C2D_Color32(r, g, b, 255);
}
static bool tap(int x, int y, int w, int h) {
    return touch_x >= x && touch_x < x + w && touch_y >= y && touch_y < y + h;
}
static int axis(u32 held, u32 positive, u32 negative) {
    return !!(held & positive) - !!(held & negative);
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
    drive_modes = (DriveModes){0};
    cam_ready = false;
    cam_orbit = 0;
    trail_head = trail_count = 0;
    remember_trail();
    photo_mode = false;
    world_warm(car.x, car.z);
}
static void restore(const SaveData *s) {
    world_free();
    world_init(s->seed, new_hw);
    world_set_cabins(s->cabin_x, s->cabin_z, s->cabin_count);
    car = (Truck){.low = s->low_gear, .distance = s->distance};
    park(&car, s->x, s->z, s->yaw);
    time_of_day = s->time_of_day;
    reset_view();
}
static bool save_game(void) {
    if (guest) return true;
    mkdir("sdmc:/3ds", 0777);
    mkdir("sdmc:/3ds/slowtrail", 0777);
    SaveData save = snapshot(&car, time_of_day);
    if (save_write(SAVE_PATH, &save)) return true;
    toast_set("SD save failed. Check free space.");
    return false;
}
static void close_room(void) {
    net_close();
    if (guest) restore(&solo);
    guest = present = meet = false;
}
static void convoy(bool host) {
    if (net_active()) {
        close_room();
        toast_set("Back in solo drive.");
        return;
    }
    uint32_t seed = 0;
    if (host) {
        if (!net_host(world_seed())) {
            toast_set(net_status());
            return;
        }
        toast_set("Room open. Choose Join on the other system.");
    } else {
        if (!save_game()) return;
        if (!net_join(&seed)) {
            toast_set(net_status());
            return;
        }
        solo = snapshot(&car, time_of_day);
        guest = meet = true;
        world_free();
        world_init(seed, new_hw);
        car = (Truck){0};
        park(&car, 0, 0, 0);
        reset_view();
        toast_set("Joining the lead truck...");
    }
    paused = false;
}
static void regroup(void) {
    float x = peer.x - sinf(peer.yaw) * 5, z = peer.z - cosf(peer.yaw) * 5;
    park(&car, x, z, peer.yaw);
    reset_view();
    if (car.depth > .85f || world_obstacle(x, z)) {
        park(&car, peer.x, peer.z, peer.yaw);
        if (car.depth > .85f || world_obstacle(car.x, car.z)) recover(&car);
        reset_view();
    }
    toast_set("Regrouped with the convoy.");
}
static void network(float dt) {
    if (!net_active()) return;
    const NetPose pose = {car.x, car.y, car.z, car.yaw, car.speed, ping, car.pitch, car.roll};
    net_tick(dt, &pose);
    if (!net_active()) {
        toast_set(net_status());
        close_room();
        return;
    }
    bool old = present, was_ping = old && peer.ping;
    present = net_remote(&peer);
    if (present) peer_spin = fmodf(peer_spin + dt * peer.speed / .42f, 6.2831853f);
    if (present && meet) {
        regroup();
        meet = false;
    }
    if (present && peer.ping && !was_ping) {
        honk = true;
        toast_set("Convoy call. Tap Meet to catch up.");
    } else if (!guest && present && !old)
        toast_set("A second truck joined your drive.");
    else if (old && !present)
        toast_set("Truck out of contact.");
}
static int camps(CabinRow rows[3]) {
    int n = 0;
    for (int i = 0; i < world_cabin_count(); i++) {
        float x, z;
        world_cabin_at(i, &x, &z);
        CabinRow a = {x, z, hypotf(x - car.x, z - car.z)};
        int k = 0;
        while (k < n && rows[k].dist < a.dist)
            k++;
        if (k == 3) continue;
        if (n < 3) n++;
        for (int j = n - 1; j > k; j--)
            rows[j] = rows[j - 1];
        rows[k] = a;
    }
    return n;
}
static void drive(float dt, u32 down) {
    u32 held = hidKeysHeld() & ~consumed_keys;
    circlePosition pad, c;
    hidCircleRead(&pad);
    hidCstickRead(&c);
    float dx = abs(c.dx) > 18 ? c.dx / 156.f : 0, dy = abs(c.dy) > 18 ? c.dy / 156.f : 0;
    cam_orbit += dt * (dx * 2.4f + axis(held, KEY_R, KEY_L) * 1.55f);
    if ((held & KEY_L) && (held & KEY_R)) cam_orbit = 0;
    cam_dist = clampf(cam_dist + dt * 7 * (axis(held, KEY_ZR, KEY_ZL) - dy), 5.5f, 16);
    if (tap(82, 204, 74, 30)) {
        car.lights = !car.lights;
        toast_set(car.lights ? "Lights on." : "Lights off.");
    }
    if (down & KEY_SELECT) {
        car.low = !car.low;
        toast_set(car.low ? "Low range. Tap D-pad Up for crawl." : "High range for open ground.");
    }
    if (down & KEY_X) {
        recover(&car);
        reset_view();
        toast_set("Recovered on the trail.");
        return;
    }
    if (tap(CAMP_X, CAMP_Y, 117, CAMP_H * 3)) {
        CabinRow rows[3];
        int k = (touch_y - CAMP_Y) / CAMP_H;
        if (k < camps(rows)) {
            TrailPoint road = world_trail(rows[k].z);
            park(&car, road.x, rows[k].z, atanf(road.dx_dz));
            reset_view();
            toast_set("Parked by the cabin.");
            autosave_t = 20;
            return;
        }
    }
    if (tap(160, 204, 74, 32)) {
        ping = honk = true;
        if (net_active()) toast_set("Convoy call sent.");
    }
    if (tap(238, 204, 78, 32)) {
        if (present) {
            regroup();
            return;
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
        if (world_cabin_count() > count) toast_set("Cabin found. Tap its name to return.");
        if ((down & KEY_A) && (held & KEY_B) && fabsf(car.speed) < .25f) {
            /* Keep braking if A is released first. Ignore gas if B is released first. */
            consumed_keys |= held & (KEY_A | KEY_Y);
            time_of_day = fmod(time_of_day + .25, 1);
            toast_set("Rested at the cabin.");
            autosave_t = 20;
        }
    }
    DrivePad buttons = {.circle_x = pad.dx,
                        .dpad_x = axis(held, KEY_DRIGHT, KEY_DLEFT),
                        .a = held & KEY_A,
                        .b = held & KEY_B,
                        .y = held & KEY_Y,
                        .b_pressed = down & KEY_B,
                        .up_pressed = down & KEY_DUP};
    Controls controls = drive_controls(&drive_modes, buttons, &car, cabin, dt);
    if (buttons.up_pressed) {
        if (!car.low)
            toast_set("Press Select for low range before crawl.");
        else
            toast_set(drive_modes.crawl ? "Crawl on. Hold A for a slow approach." : "Crawl off.");
    }
    gas = controls.throttle;
    DriveResult r = drive_step(&car, controls, dt);
    if (r == SUBMERGED) toast_set("Deep water. Look for the ford on the map.");
    if (r == NO_ANCHOR && (down & KEY_Y)) toast_set("No tree within 23 m.");
    if (r == BLOCKED && toast_t <= 0) toast_set("Stopped. Press B to reverse or X to recover.");
    if (car.tipped && toast_t <= 0) toast_set("Rolled over. Press X to recover.");
    if (car.grade > .32f && !car.low && gas > 0 && toast_t <= 0)
        toast_set("Steep ground. Select shifts to low.");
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

static int save_photo_bmp(u8 *fb, u16 fw, u16 fh) {
    char path[64];
    FILE *file;
    u8 hdr[54];
    u8 row[400 * 3];
    u32 size, off, dib, wide, tall;
    u16 planes, bpp;
    int n, y, x;
    int portrait;

    if (!fb) return 0;
    portrait = (fw == 240 && fh >= 400);
    if (!portrait && !(fw >= 400 && fh == 240)) return 0;

    mkdir("sdmc:/3ds", 0777);
    mkdir("sdmc:/3ds/slowtrail", 0777);
    n = photo_path("sdmc:/3ds/slowtrail", path, sizeof path);
    if (!n) return 0;
    file = fopen(path, "wb");
    if (!file) return 0;

    memset(hdr, 0, sizeof(hdr));
    hdr[0] = 'B';
    hdr[1] = 'M';
    size = 54u + 400u * 240u * 3u;
    off = 54u;
    dib = 40u;
    wide = 400u;
    tall = 240u;
    planes = 1;
    bpp = 24;
    memcpy(hdr + 2, &size, 4);
    memcpy(hdr + 10, &off, 4);
    memcpy(hdr + 14, &dib, 4);
    memcpy(hdr + 18, &wide, 4);
    memcpy(hdr + 22, &tall, 4);
    memcpy(hdr + 26, &planes, 2);
    memcpy(hdr + 28, &bpp, 2);
    bool ok = fwrite(hdr, 1, 54, file) == 54;

    GSPGPU_InvalidateDataCache(fb, (u32)fw * (u32)fh * 3u);
    for (y = 0; ok && y < 240; y++) {
        for (x = 0; x < 400; x++) {
            u32 o = portrait ? ((u32)y + (u32)x * 240u) * 3u : ((u32)y * (u32)fw + (u32)x) * 3u;
            row[x * 3] = fb[o];
            row[x * 3 + 1] = fb[o + 1];
            row[x * 3 + 2] = fb[o + 2];
        }
        ok = fwrite(row, 1, sizeof row, file) == sizeof row;
    }
    if (fclose(file) || !ok) {
        remove(path);
        return 0;
    }
    if (snap_range > 0) {
        bool first = !guide.entry[snap_kind].photos;
        if (guide_record(GUIDE_PATH, &guide, snap_kind, snap_range)) {
            gallery_kind = snap_kind;
            snprintf(photo_msg, sizeof photo_msg, "%s    %s    %.1f m",
                     first ? "New entry" : "Photo saved", world_animal_note(snap_kind), snap_range);
        } else
            snprintf(photo_msg, sizeof photo_msg, "Photo saved. Field guide write failed.");
    } else {
        snprintf(photo_msg, sizeof(photo_msg), "Saved pic%02d.bmp. Just the valley.", n);
    }
    return 1;
}

static void submit(const Vtx *data, int count) {
    C3D_BufInfo *buf = C3D_GetBufInfo();
    BufInfo_Init(buf);
    BufInfo_Add(buf, data, sizeof(Vtx), 2, 0x10);
    C3D_DrawArrays(GPU_TRIANGLES, 0, count);
}
#define INK hud_rgb(25, 49, 47)
#define PAPER hud_rgb(248, 237, 208)
#define GOLD hud_rgb(255, 191, 91)
#define HAZE hud_rgb(191, 206, 179)
#define RUST hud_rgb(187, 66, 30)
#define SEA hud_rgb(54, 140, 159)
#define MX (MAP_X + MAP_W / 2)
#define MY (MAP_Y + MAP_H / 2)
#define SCALE .41f

static void label(float x, float y, float width, float size, u32 color, const char *s, bool center) {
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
static void button(int x, int y, int w, int h, const char *s, u32 color, u32 ink) {
    C2D_DrawRectSolid(x, y, .34f, w, h, color);
    label(x + 3, y + (h - 15) * .5f, w - 6, .47f, ink, s, true);
}
static void marker(float x, float y, float a, u32 color) {
    float dx = -sinf(a), dy = -cosf(a);
    C2D_DrawTriangle(x + dx * 8, y + dy * 8, color, x - dx * 5 + dy * 5, y - dy * 5 - dx * 5, color,
                     x - dx * 5 - dy * 5, y - dy * 5 + dx * 5, color, .75f);
}
static float mapx(float x) {
    return MX - (x - car.x) * SCALE;
}
static float mapy(float z) {
    return MY - (z - car.z) * SCALE;
}
static bool inside(float x, float y) {
    return x >= MAP_X + 3 && x < MAP_X + MAP_W - 3 && y >= MAP_Y + 3 && y < MAP_Y + MAP_H - 3;
}
static void chart(void) {
    static u32 swatch[18][23], key;
    static int px, pz;
    static bool valid;
    int cx = (int)floorf(car.x / 10), cz = (int)floorf(car.z / 10);
    bool update = !valid || cx != px || cz != pz || key != world_seed();
    px = cx;
    pz = cz;
    key = world_seed();
    valid = true;
    for (int j = 0; j < 18; j++)
        for (int i = 0; i < 23; i++) {
            if (update) {
                float h = world_height(cx * 10 + 5 + (11 - i) * 8 / SCALE,
                                       cz * 10 + 5 + (8.5f - j) * 8 / SCALE);
                int band = (int)clampf(h / 22, 0, 10);
                int snow = (int)clampf((h - 240) / 18, 0, 12);
                swatch[j][i] = h < 0     ? SEA
                               : h > 240 ? hud_rgb(170 + 5 * snow, 171 + 5 * snow, 158 + 6 * snow)
                                         : hud_rgb(180 - band * 11, 193 - band * 7, 139 - band * 5);
            }
            C2D_DrawRectSolid(MAP_X + i * 8, MAP_Y + j * 8, .12f, 8, 8, swatch[j][i]);
        }
    for (int j = 0; j < MAP_H - 2; j += 3) {
        float y = MAP_Y + j, z = car.z + (MY - y) / SCALE;
        float x = mapx(world_trail(z).x), x1 = mapx(world_trail(z - 3 / SCALE).x);
        if (x > MAP_X + 2 && x < MAP_X + MAP_W - 2 && x1 > MAP_X + 2 && x1 < MAP_X + MAP_W - 2)
            C2D_DrawLine(x, y, PAPER, x1, y + 3, PAPER, 3, .28f);
    }
    for (int j = 0; j < MAP_H - 2; j += 3) {
        float y = MAP_Y + j, z = car.z + (MY - y) / SCALE;
        TrailPoint high = world_pass(z);
        if (world_trail(z).x - high.x < 3) continue;
        float x = mapx(high.x), x1 = mapx(world_pass(z - 3 / SCALE).x);
        if (x > MAP_X + 2 && x < MAP_X + MAP_W - 2 && x1 > MAP_X + 2 && x1 < MAP_X + MAP_W - 2)
            C2D_DrawLine(x, y, GOLD, x1, y + 3, GOLD, 3, .29f);
    }
    /* Leave the ridge to be found from the ground. Show short dashes
     * nearby so the driver can plan the next turn over a blind crest. */
    for (int j = 0; j < MAP_H - 2; j += 6) {
        float y = MAP_Y + j, z = car.z + (MY - y) / SCALE;
        if (fabsf(z - car.z) > 80) continue;
        float ridge = world_spur(z).x;
        if (fabsf(ridge - car.x) > 80 || world_pass(z).x - ridge < 6) continue;
        float x = mapx(ridge), x1 = mapx(world_spur(z - 3 / SCALE).x);
        C2D_DrawLine(x, y, RUST, x1, y + 3, RUST, 1.5f, .30f);
    }
    float ford = world_ford_z(car.z), fx = mapx(world_river_x(ford)), fy = mapy(ford);
    if (inside(fx, fy)) {
        float junction = mapx(world_trail(ford).x);
        for (float u = fmaxf(fx + 5, MAP_X + 2); u < fminf(junction, MAP_X + MAP_W - 3); u += 5)
            C2D_DrawRectSolid(u, fy, .38f, 3, 1, PAPER);
        C2D_DrawRectSolid(fx - 5, fy - 2, .4f, 10, 4, GOLD);
        float ly = fy < MAP_Y + 18 ? fy + 4 : fy - 15;
        label(clampf(fx - 14, MAP_X, MAP_X + MAP_W - 34), ly, 34, .37f, INK, "FORD", true);
    }
    int first = (int)floorf((car.z - 180 - 24) / 300);
    for (int i = first; i <= first + 2; i++) {
        float z = 24 + i * 300, x = mapx(world_trail(z).x - 11), y = mapy(z);
        if (!inside(x, y)) continue;
        C2D_DrawRectSolid(x - 3, y - 2, .44f, 6, 6, PAPER);
        C2D_DrawTriangle(x - 5, y - 2, RUST, x, y - 7, RUST, x + 5, y - 2, RUST, .46f);
    }
    for (int i = 0; i < trail_count; i++) {
        float x = mapx(trail_x[i]), y = mapy(trail_z[i]);
        if (inside(x, y)) C2D_DrawRectSolid(x - 1, y - 1, .5f, 2, 2, INK);
    }
    C2D_DrawRectSolid(MAP_X + 6, MAP_Y + MAP_H - 7, .55f, 41, 2, INK);
    draw_text(MAP_X + 7, MAP_Y + MAP_H - 21, .36f, INK, "100 m");
    if (present) {
        float x = mapx(peer.x), y = mapy(peer.z);
        float k = fmaxf(1, fmaxf(fabsf(x - MX) / 82, fabsf(y - MY) / 62));
        marker(MX + (x - MX) / k, MY + (y - MY) / k, peer.yaw,
               peer.ping ? GOLD
               : guest   ? RUST
                         : hud_rgb(6, 72, 137));
    }
    marker(MX, MY, car.yaw, guest ? hud_rgb(6, 72, 137) : RUST);
}
/* The two-column index always uses the same numbers, even before discovery. */
static int guide_x(int i) {
    return 6 + 156 * (i % 2);
}
static int guide_y(int i) {
    return 28 + 21 * (i / 2);
}
static void field_guide(void) {
    char text[96];
    int n = world_animal_count(), found = 0;
    C2D_DrawRectSolid(0, 0, .12f, 320, 24, INK);
    draw_text(10, 3, .52f, PAPER, "FIELD GUIDE");
    for (int i = 0; i < n; i++) {
        bool known = guide.entry[i].photos > 0;
        found += known;
        int x = guide_x(i), y = guide_y(i);
        bool selected = i == gallery_kind;
        C2D_DrawRectSolid(x, y, .34f, 152, 19, selected ? GOLD : known ? INK : HAZE);
        snprintf(text, sizeof text, "%02d", i + 1);
        label(x + 5, y + 2, 21, .42f, known && !selected ? GOLD : RUST, text, false);
        label(x + 29, y + 2, 119, .45f, known && !selected ? PAPER : INK,
              known ? world_animal_note(i) : "???", false);
    }
    snprintf(text, sizeof text, "%d / %d    photographed", found, n);
    label(148, 5, 164, .42f, GOLD, text, true);
    const Entry *e = &guide.entry[gallery_kind];
    if (e->photos) {
        snprintf(text, sizeof text, "%s    /    Photos %u    /    Closest %.1f m",
                 world_animal_rarity(gallery_kind), (unsigned)e->photos, e->closest_cm * .01f);
        label(8, 156, 304, .46f, RUST, text, false);
        label(8, 176, 304, .44f, INK, world_animal_fact(gallery_kind), false);
    } else {
        label(8, 156, 304, .46f, RUST, "Not yet photographed", false);
        label(8, 176, 304, .44f, INK, "Use Camera within 30 m. Aim and press A.", false);
    }
    button(6, 204, 308, 30, "L / R    Browse           B    Close", INK, PAPER);
}
static void dashboard(void) {
    char s[96];
    C2D_DrawRectSolid(0, 0, .12f, 320, 24, INK);
    C2D_DrawTriangle(7, 17, GOLD, 14, 5, GOLD, 21, 17, GOLD, .44f);
    C2D_DrawTriangle(16, 17, PAPER, 22, 9, PAPER, 28, 17, PAPER, .44f);
    draw_text(34, 3, .54f, PAPER, "SLOW TRAIL");
    snprintf(s, sizeof s, "%s    /    %s", time_name(time_of_day), net_active() ? net_status() : "Solo");
    label(151, 5, 161, .43f, GOLD, s, true);
    if (paused) {
        draw_text(9, 30, .59f, INK, "Local play");
        label(10, 52, 302, .43f, INK,
              net_active() ? "Leave to return to solo. Each system needs a copy."
                           : "Host here, then choose Join on the second system.",
              false);
        if (net_active())
            button(8, 73, 304, 33, "Y    Leave convoy", RUST, PAPER);
        else {
            button(8, 73, 149, 33, "Y    Host", INK, GOLD);
            button(163, 73, 149, 33, "R    Join", INK, GOLD);
        }
        label(9, 112, 301, .43f, RUST, toast_t > 0 ? toast : "Two drivers   /   Local wireless", false);
        if (diagnostics) {
            snprintf(s, sizeof s, "%.1f ms   GPU %.1f ms   CMD %.0f%%", frame_ms, C3D_GetDrawingTime(),
                     100 * C3D_GetCmdBufUsage());
            label(9, 133, 301, .45f, INK, s, false);
            snprintf(s, sizeof s, "%d tris   %d tiles   %lu KB free", world_tris(), world_ready_count(),
                     (unsigned long)linearSpaceFree() / 1024);
            label(9, 150, 301, .45f, INK, s, false);
        } else {
            label(9, 133, 302, .44f, INK, "Pad steer    A gas    B brake / reverse    Y winch", false);
            label(9, 150, 302, .44f, INK, "X recover    Select gear    L/R orbit    ZL/ZR zoom", false);
        }
        button(8, 172, 304, 24, "Up    Field guide", INK, GOLD);
        button(8, 200, 149, 34, "A   Resume", INK, PAPER);
        button(163, 200, 149, 34, guest ? "X   Quit" : "X   Save & quit", RUST, PAPER);
        return;
    }
    chart();
    snprintf(s, sizeof s, "%02d km/h", (int)(fabsf(car.speed) * 3.6f + .5f));
    label(CAMP_X, 27, 117, .69f, INK, s, false);
    const char *gear = car.speed < -.1f ? "REV" : drive_modes.crawl ? "CRAWL" : car.low ? "LOW" : "HIGH";
    snprintf(s, sizeof s, "%s   %dm", gear, (int)car.y);
    label(CAMP_X, 52, 117, .46f, RUST, s, false);
    if (present)
        snprintf(s, sizeof s, "Peer  %.0f m", hypotf(car.x - peer.x, car.z - peer.z));
    else
        snprintf(s, sizeof s, "%.2f km", car.distance / 1000.f);
    label(CAMP_X, 68, 117, .45f, INK, s, false);
    snprintf(s, sizeof s, "CAMPS   %d", world_cabin_count());
    label(CAMP_X, 87, 117, .4f, INK, s, false);
    CabinRow rows[3];
    int count = camps(rows);
    for (int i = 0; i < count; i++) {
        int id = (int)roundf((rows[i].z - 24) / 300);
        if (id == 0)
            snprintf(s, sizeof s, "Home   %.0f m", rows[i].dist);
        else
            snprintf(s, sizeof s, "%c%02d   %.0f m", id < 0 ? 'S' : 'N', abs(id), rows[i].dist);
        button(CAMP_X, CAMP_Y + i * CAMP_H, 117, CAMP_H - 2, s, HAZE, INK);
    }
    const char *hint = DRIVE_HINT;
    if (day_phase(time_of_day) == 3 && !car.lights) hint = "Night. Tap Lights for the headlamps.";
    if (car.depth > .05f)
        hint = car.low ? "Fording   /   Keep a steady throttle" : "Fording   /   Select for low range";
    if (car.winching) hint = "Pulling cable. Release Y to stop.";
    float split = world_trail(car.z).x - world_pass(car.z).x;
    if (split > 1 && split < 29 && fabsf(car.x - nearest_trail(car.x, car.z).x) < 14)
        hint = "Gold fork   /   Climb to the snow pass";
    if (car.y > 320) hint = "High pass   /   Camera for the summit view";
    TrailPoint ridge = world_spur(car.z), pass = world_pass(car.z);
    if (pass.x - ridge.x > 2 && pass.x - ridge.x < 22 && fabsf(car.x - pass.x) < 8)
        hint = "Faint track to the ridge   /   Try low range";
    if (car.rock > .06f && !car.low) hint = "Rocks   /   Select low, then Up for crawl";
    if (by_camp && fabsf(car.speed) < .25f) hint = "Cabin   /   B + A to rest";
    if (car.tipped) hint = "Rolled over. Press X to recover.";
    if (photo_mode) {
        int kind = 0;
        float cp = cosf(photo_pitch);
        float range = world_photo_range(car.x, car.y + 1.8f, car.z, sinf(photo_yaw) * cp,
                                        sinf(photo_pitch), cosf(photo_yaw) * cp, anim_t, &kind);
        if (snap_request) {
            snap_kind = kind;
            snap_range = range;
        }
        if (range > 0)
            snprintf(s, sizeof s, "A snap    %s    %.1f m",
                     guide.entry[kind].photos ? world_animal_note(kind) : "New species!", range);
        else
            snprintf(s, sizeof s, "Pad aim    A snap    B back");
        hint = s;
    }
    label(7, 180, 306, .46f, INK, toast_t > 0 ? toast : hint, false);
    if (photo_mode)
        button(6, 204, 308, 30, "Close camera", INK, GOLD);
    else {
        button(4, 204, 74, 30, "Camera", INK, PAPER);
        button(82, 204, 74, 30, car.lights ? "Lights on" : "Lights", car.lights ? GOLD : INK,
               car.lights ? INK : PAPER);
        button(160, 204, 74, 30, present ? "Call" : "Horn", INK, PAPER);
        button(238, 204, 78, 30, present ? "Meet" : "Local", RUST, PAPER);
    }
}
/* Gravel and ford spray move in short parabolic arcs, one burst per
 * tyre. No lifetime allocations and no per-frame texture uploads. */
static int spray(Vtx *v, int n) {
    float speed = fabsf(car.speed);
    if (speed < 2.5f || car.tipped || car.airborne) return n;
    bool water = car.depth > .06f;
    if (!water && world_sample(car.x, car.z).trail < .45f) return n;
    float sx = sinf(car.yaw), sz = cosf(car.yaw);
    int count = water ? 30 : 14;
    for (int i = 0; i < count; i++) {
        float age = fmodf(anim_t * 2.8f + i * .618f, 1);
        float w = (i % 2 ? 1 : -1) * (.82f + age * (water ? .9f : .29f));
        float d = -copysignf(1.15f + age * speed * .21f, car.speed);
        float x = car.x + sx * d + sz * w, z = car.z + sz * d - sx * w;
        float y = (water ? 0 : world_height(x, z)) + .06f + (water ? 2.3f : 1.0f) * age * (1 - age);
        x -= world_origin_x();
        z -= world_origin_z();
        float a = (water ? .064f : .032f) * (1 - .6f * age);
        n = mesh_tri(v, n, MODEL_CAP, x - sz * a, y, z + sx * a, x + sz * a, y, z - sx * a, x,
                     y + a * 1.6f, z, water ? .71f : .84f, water ? .88f : .65f, water ? .96f : .42f, 1);
    }
    return n;
}
/* One merged low beam for both lamps. Use the truck's axes, independent of
 * camera orbit. The vertical axis is scaled to keep the pool wide and low. */
static void headlights(float ox, float oz, float daylight) {
    if (!car.lights || car.tipped) return;
    float sy = sinf(car.yaw), cy = cosf(car.yaw);
    float sr = sinf(car.roll), cr = cosf(car.roll);
    float sp = sinf(car.pitch - .04f), cp = cosf(car.pitch - .04f);
    float power = clampf((1.f - daylight) * 1.26f, .10f, 1.f);
    C3D_BoolUnifSet(GPU_VERTEX_SHADER, u_lamps_on, true);
    C3D_FVUnifSet(GPU_VERTEX_SHADER, u_lamp_origin, car.x - ox, car.y + .87f, car.z - oz, 0);
    C3D_FVUnifSet(GPU_VERTEX_SHADER, u_lamp_forward, cp * sy - sp * sr * cy, sp * cr,
                  cp * cy + sp * sr * sy, 1.f / 42.f);
    C3D_FVUnifSet(GPU_VERTEX_SHADER, u_lamp_side, cr * cy, sr, -cr * sy, 0);
    C3D_FVUnifSet(GPU_VERTEX_SHADER, u_lamp_up, 1.6f * (-sp * sy - cp * sr * cy), 1.6f * cp * cr,
                  1.6f * (-sp * cy + cp * sr * sy), 0);
    C3D_FVUnifSet(GPU_VERTEX_SHADER, u_lamp_color, 1.15f * power, .93f * power, .62f * power, 0);
}
static void render(float dt) {
    float sr, sg, sb, tr, tg, tb;
    sky_and_tint(&sr, &sg, &sb, &tr, &tg, &tb);
    float ox = world_origin_x(), oz = world_origin_z();
    float heading = photo_mode ? photo_yaw : car.yaw + cam_orbit;
    float fx = sinf(heading), fz = cosf(heading);
    float tx = car.x, tz = car.z, ty = car.y + 2.66f;
    float sky_clock = time_of_day;
    if (gallery) {
        float ay = world_height(car.x, car.z);
        /* Nose is local +Z. Park the camera on that side so the face points at the lens. */
        cam_x = car.x;
        cam_z = car.z + 5.15f;
        cam_y = ay + 1.9f;
        tx = car.x;
        tz = car.z;
        ty = ay + 1.35f;
        sr = .62f;
        sg = .78f;
        sb = .86f;
        sky_clock = .36f;
        cam_ready = false;
    } else if (photo_mode) {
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
        float x = car.x - fx * cam_dist, z = car.z - fz * cam_dist;
        float y = car.y + 2.15f + cam_dist * .21f - 1.35f * inspect -
                  (car.tipped || car.airborne ? 0 : clampf(car.pitch, -.42f, .42f) * cosf(cam_orbit)) *
                      cam_dist * .55f;
        float k = cam_ready ? 1 - expf(-10 * dt) : 1;
        cam_x += (x - cam_x) * k;
        cam_z += (z - cam_z) * k;
        cam_y += (y - cam_y) * k;
        cam_ready = true;
        for (int i = 1; i <= 5; i++) {
            float u = i * .2f;
            float ground = world_height(tx + (cam_x - tx) * u, tz + (cam_z - tz) * u) + .75f;
            cam_y = fmaxf(cam_y, ty + (ground - ty) / u);
        }
        heading = atan2f(tx - cam_x, tz - cam_z);
    }
    C3D_Mtx view;
    Mtx_LookAt(&view, FVec4_New(cam_x - ox, cam_y, cam_z - oz, 1), FVec4_New(tx - ox, ty, tz - oz, 1),
               FVec4_New(0, 1, 0, 0), false);
    C3D_RenderTargetClear(target_top, C3D_CLEAR_ALL, 0xa3c5d6ff, 0);
    C3D_FrameDrawOn(target_top);
    bind_shader();
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, u_projection, &projection);
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, u_modelview, &view);
    C3D_FVUnifSet(GPU_VERTEX_SHADER, u_fog_color, sr, sg, sb, 1);
    C3D_FVUnifSet(GPU_VERTEX_SHADER, u_tint, 1, 1, 1, 1);
    C3D_FVUnifSet(GPU_VERTEX_SHADER, u_fog_range, 1600, 1.f / 400, 0, 0);
    C3D_BoolUnifSet(GPU_VERTEX_SHADER, u_lamps_on, false);
    C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
    int n = sky_model(models, cam_x - ox, cam_y, cam_z - oz, sr, sg, sb, sky_clock);
    submit(models, n);
    C3D_DepthTest(true, GPU_GREATER, GPU_WRITE_ALL);
    if (gallery) {
        C3D_FVUnifSet(GPU_VERTEX_SHADER, u_tint, 1, 1, 1, 1);
        C3D_FVUnifSet(GPU_VERTEX_SHADER, u_fog_range, 30, 1.f / 500.f, 0, 0);
        float angle = (world_animal_flying(gallery_kind) ? .34f : .77f) + .40f * sinf(anim_t * .48f);
        n = (guide.entry[gallery_kind].photos ? world_gallery : world_mystery)(
            models + SKY_CAP, MODEL_CAP, gallery_kind, anim_t, car.x, world_height(car.x, car.z), car.z,
            angle);
        if (n) submit(models + SKY_CAP, n);
    } else {
        float far_plane = new_hw ? 1800 : 900;
        C3D_FVUnifSet(GPU_VERTEX_SHADER, u_tint, tr, tg, tb, 1);
        C3D_FVUnifSet(GPU_VERTEX_SHADER, u_fog_range, 18, 1.f / (far_plane - 18), 0, 0);
        headlights(ox, oz, tg);
        world_draw(cam_x, cam_z, sinf(heading), cosf(heading), far_plane, anim_t, submit);
        Vtx *truck = models + SKY_CAP;
        if (!photo_mode) {
            n = truck_model(truck, &car, guest, ping);
            n = spray(truck, n);
            submit(truck, n);
        }
        if (present && hypotf(peer.x - car.x, peer.z - car.z) < 125) {
            Truck other = {0};
            park(&other, peer.x, peer.z, peer.yaw);
            other.spin = peer_spin;
            other.y = peer.y;
            other.pitch = peer.pitch;
            other.roll = peer.roll;
            truck += MODEL_CAP;
            n = truck_model(truck, &other, !guest, peer.ping);
            submit(truck, n);
        }
    }
    C2D_Prepare();
    C2D_TargetClear(target_bot, PAPER);
    C2D_SceneBegin(target_bot);
    C2D_TextBufClear(text_buf);
    if (gallery)
        field_guide();
    else
        dashboard();
    if (snap_request) {
        snap_fb = gfxGetFramebuffer(GFX_TOP, GFX_LEFT, &snap_fw, &snap_fh);
        snap_request = 0;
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
    models = linearAlloc((SKY_CAP + 2 * MODEL_CAP) * sizeof(Vtx));
    if (!models || !text_buf) svcBreak(USERBREAK_PANIC);
}
static void camera(void) {
    photo_mode = !photo_mode;
    if (!car.airborne && !car.tipped) car.speed = car.slide = 0;
    car.winching = false;
    cam_ready = false;
    toast_t = 0;
    if (photo_mode) {
        /* A long press on the camera shortcut should not pitch the lens down. */
        consumed_keys |= hidKeysHeld() & KEY_DDOWN;
        photo_yaw = car.yaw + cam_orbit;
        photo_pitch = 0;
    }
}
static bool update(float dt) {
    hidScanInput();
    u32 down = hidKeysDown();
    /* The buttons for Resume, Back, Host and Join double as driving controls.
     * A menu press stays consumed until release, including across a join. */
    consumed_keys &= hidKeysHeld();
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
    if (gallery) {
        int count = world_animal_count();
        if ((down & (KEY_B | KEY_START)) || tap(6, 204, 308, 30))
            gallery = false;
        else if (down & KEY_DUP)
            gallery_kind = (gallery_kind + count - 2) % count;
        else if (down & KEY_DDOWN)
            gallery_kind = (gallery_kind + 2) % count;
        else if (down & (KEY_L | KEY_DLEFT))
            gallery_kind = (gallery_kind + count - 1) % count;
        else if (down & (KEY_R | KEY_DRIGHT))
            gallery_kind = (gallery_kind + 1) % count;
        else {
            int i;
            for (i = 0; i < count; i++)
                if (tap(guide_x(i), guide_y(i), 152, 19)) gallery_kind = i;
        }
    } else if (paused) {
        if ((down & (KEY_A | KEY_START | KEY_B)) || tap(8, 200, 149, 34))
            paused = false;
        else if ((down & KEY_X) || tap(163, 200, 149, 34)) {
            if (save_game()) return false;
        } else if (down & KEY_SELECT)
            diagnostics = !diagnostics;
        else if ((down & KEY_Y) || tap(8, 73, net_active() ? 304 : 149, 33))
            convoy(true);
        else if ((down & KEY_R) || tap(163, 73, 149, 33))
            convoy(false);
        else if ((down & KEY_DUP) || tap(8, 172, 304, 24))
            gallery = true;
    } else if (photo_mode) {
        circlePosition pad;
        hidCircleRead(&pad);
        u32 held = hidKeysHeld() & ~consumed_keys;
        float dx = pad_axis(pad.dx, axis(held, KEY_DRIGHT, KEY_DLEFT));
        float dy = pad_axis(pad.dy, axis(held, KEY_DUP, KEY_DDOWN));
        photo_yaw -= dx * dt * 1.5f;
        photo_pitch = clampf(photo_pitch + dy * dt * .9f, -.55f, .85f);
        if ((down & (KEY_B | KEY_START)) || tap(6, 204, 308, 30))
            camera();
        else if (down & KEY_A) {
            snap_request = 1;
        }
    } else if (down & KEY_START) {
        paused = true;
        toast_t = 0;
    } else if ((down & KEY_DDOWN) || tap(4, 204, 74, 30))
        camera();
    else if (!meet) {
        drive(dt, down);
        {
            int phase = day_phase(time_of_day);
            time_of_day = advance_day(time_of_day, dt);
            if (phase != 3 && day_phase(time_of_day) == 3 && !car.lights)
                toast_set("Night fell. Tap Lights.");
            else if (phase == 3 && day_phase(time_of_day) == 0)
                toast_set("Dawn.");
        }
        autosave_t += dt;
        if (autosave_t > 20) {
            save_game();
            autosave_t = 0;
        }
    }
    network(dt);
    if (!paused || gallery) anim_t += dt;
    sound_update(paused ? 0 : car.speed, gas, car.low, car.depth, honk, car.winching && !paused);
    return true;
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
    if (guide_load(GUIDE_PATH, &guide)) {
        for (int i = 0; i < ANIMAL_KINDS; i++)
            if (guide.entry[i].photos) {
                gallery_kind = i;
                break;
            }
    }
    if (save_load(SAVE_PATH, &solo))
        restore(&solo);
    else {
        world_init(71, new_hw);
        park(&car, 0, 0, 0);
        reset_view();
    }
    sound_start();
    toast_set(DRIVE_HINT);
    u64 prev = svcGetSystemTick();
    bool running = true;
    while (aptMainLoop()) {
        if (!C3D_FrameBegin(C3D_FRAME_SYNCDRAW)) continue;
        u64 now = svcGetSystemTick();
        float elapsed = (float)(now - prev) / SYSCLOCK_ARM11;
        prev = now;
        frame_ms += .06f * (elapsed * 1000 - frame_ms);
        float dt = clampf(elapsed, 0, .1f);
        if (snap_fb) {
            toast_set(save_photo_bmp(snap_fb, snap_fw, snap_fh) ? photo_msg
                                                                : "Could not save the picture.");
            snap_fb = NULL;
        }
        running = update(dt);
        if (running) {
            world_update(car.x, car.z);
            if (!paused && !meet) world_wildlife_step(dt, car.speed);
            render(dt);
        }
        C3D_FrameEnd(0);
        if (!running) break;
    }
    if (running) save_game();
    net_close();
    sound_stop();
    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
    world_free();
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
