#include <3ds.h>
#include <citro3d.h>
#include <citro2d.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <sys/stat.h>

#include "world.h"
#include "mesh.h"
#include "vshader_shbin.h"

#define DISPLAY_TRANSFER_FLAGS \
    (GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) | \
    GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8) | \
    GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO))

#define SAVE_MAGIC 0x534C5452u
#define SAVE_VERSION 1
#define SAVE_PATH "sdmc:/3ds/slowtrail/save.bin"
#define TRUCK_MAX 1100
#define CAM_X 164.0f
#define CAM_Y 214.0f
#define CAM_W 150.0f
#define CAM_H 22.0f
#define TRAIL_MAX 160
#define MAP_X 6.0f
#define MAP_Y 20.0f
#define MAP_S 150.0f
#define LIST_X 164.0f
#define LIST_Y 112.0f
#define LIST_W 150.0f
#define LIST_H 15.0f

typedef struct {
    u32 magic;
    u32 version;
    u32 seed;
    float x, z, yaw, time_of_day, distance;
    u8 low_gear;
    u8 cabin_count;
    u8 pad[2];
    float cabin_x[MAX_CABINS];
    float cabin_z[MAX_CABINS];
} SaveData;

typedef struct {
    float x, z, dist;
    float sx, sy;
    int used;
} CabinRow;

static DVLB_s* vshader_dvlb;
static shaderProgram_s program;
static int u_projection, u_modelview, u_tint, u_fog_color, u_cam, u_fog_range;
static C3D_Mtx projection;
static C3D_RenderTarget* target_top;
static C3D_RenderTarget* target_bot;
static C2D_TextBuf text_buf;
static Vtx truck_scratch[TRUCK_MAX];
static Vtx* truck_vbo;

static float pos_x, pos_z, pos_y, yaw, speed;
static float cam_x, cam_y, cam_z, cam_orbit, cam_dist;
static int cam_ready;
static int low_gear;
static float time_of_day;
static float distance_m;
static int winching;
static float winch_x, winch_z;
static int paused;
static char toast[96];
static float toast_t;
static int hill_hint;
static float trail_x[TRAIL_MAX];
static float trail_z[TRAIL_MAX];
static int trail_count;
static int trail_head;
static float autosave_t;
static float sus_v;
static float body_pitch, body_roll, pitch_v, roll_v;
static float wheel_spin;
static float wheel_drop;
static float anim_t;
static int photo_mode;
static float photo_yaw, photo_pitch;
static int snap_request;
static u8* snap_fb;
static u16 snap_fw, snap_fh;
static int snap_kind;
static int snap_hit;
static char photo_msg[80];

static u32 hud_rgb(u8 r, u8 g, u8 b)
{
    return C2D_Color32(r, g, b, 0xFF);
}

static int finite_f(float v)
{
    return v == v && v < 1000000.0f && v > -1000000.0f;
}

static float clampf(float v, float lo, float hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static void toast_set(const char* text)
{
    strncpy(toast, text, sizeof(toast) - 1);
    toast[sizeof(toast) - 1] = 0;
    toast_t = 3.2f;
}

static void xform_truck(float lx, float ly, float lz, float pitch, float roll,
    float* ox, float* oy, float* oz)
{
    float cp = cosf(pitch), sp = sinf(pitch);
    float cr = cosf(roll), sr = sinf(roll);
    float cy = cosf(yaw), sy = sinf(yaw);
    float y1 = ly * cp + lz * sp;
    float z1 = -ly * sp + lz * cp;
    float x2 = lx * cr - y1 * sr;
    float y2 = lx * sr + y1 * cr;
    *ox = x2 * cy + z1 * sy + pos_x;
    *oy = y2 + pos_y;
    *oz = -x2 * sy + z1 * cy + pos_z;
}

static int emit_box(Vtx* dst, int n, float pitch, float roll,
    float cx, float cy, float cz, float hx, float hy, float hz,
    float r, float g, float b)
{
    Vtx local[36];
    int count = mesh_box(local, 0, 36, cx, cy, cz, hx, hy, hz, r, g, b, 1.0f);
    int i;
    for (i = 0; i < count; i++) {
        float ox, oy, oz;
        xform_truck(local[i].x, local[i].y, local[i].z, pitch, roll, &ox, &oy, &oz);
        n = mesh_vert(dst, n, TRUCK_MAX, ox, oy, oz, local[i].r, local[i].g, local[i].b, 1.0f);
    }
    return n;
}

static int emit_rope(Vtx* dst, int n, float x0, float y0, float z0, float x1, float y1, float z1)
{
    float dx = x1 - x0;
    float dz = z1 - z0;
    float len = sqrtf(dx * dx + dz * dz);
    float px, pz;
    if (len < 0.001f) return n;
    px = -dz / len * 0.05f;
    pz = dx / len * 0.05f;
    n = mesh_quad(dst, n, TRUCK_MAX,
        x0 - px, y0, z0 - pz, x0 + px, y0, z0 + pz,
        x1 + px, y1, z1 + pz, x1 - px, y1, z1 - pz,
        0.35f, 0.26f, 0.14f, 1);
    n = mesh_quad(dst, n, TRUCK_MAX,
        x0, y0 - 0.05f, z0, x0, y0 + 0.05f, z0,
        x1, y1 + 0.05f, z1, x1, y1 - 0.05f, z1,
        0.45f, 0.34f, 0.16f, 1);
    return n;
}

static int emit_wheel(Vtx* dst, int n, float pitch, float roll, float cx, float cz)
{
    const int sides = 6;
    float cy = 0.34f - wheel_drop;
    float radius = 0.30f;
    float half = 0.11f;
    int i;
    for (i = 0; i < sides; i++) {
        float a0 = wheel_spin + (float)i * 1.04719755f;
        float a1 = a0 + 1.04719755f;
        float y0 = cy + cosf(a0) * radius;
        float z0 = cz + sinf(a0) * radius;
        float y1 = cy + cosf(a1) * radius;
        float z1 = cz + sinf(a1) * radius;
        float shade = (i & 1) ? 0.16f : 0.09f;
        float ox, oy, oz;
        Vtx q[6];
        int count, v;
        count = mesh_quad(q, 0, 6,
            cx - half, y0, z0, cx + half, y0, z0,
            cx + half, y1, z1, cx - half, y1, z1,
            shade, shade, shade + 0.01f, 1);
        for (v = 0; v < count; v++) {
            xform_truck(q[v].x, q[v].y, q[v].z, pitch, roll, &ox, &oy, &oz);
            n = mesh_vert(dst, n, TRUCK_MAX, ox, oy, oz, q[v].r, q[v].g, q[v].b, 1);
        }
        count = mesh_tri(q, 0, 6,
            cx + ((cx > 0.0f) ? half : -half), y0, z0,
            cx + ((cx > 0.0f) ? half : -half), y1, z1,
            cx + ((cx > 0.0f) ? half : -half), cy, cz,
            0.55f, 0.22f, 0.14f, 1);
        for (v = 0; v < count; v++) {
            xform_truck(q[v].x, q[v].y, q[v].z, pitch, roll, &ox, &oy, &oz);
            n = mesh_vert(dst, n, TRUCK_MAX, ox, oy, oz, q[v].r, q[v].g, q[v].b, 1);
        }
    }
    return n;
}

static int build_truck(float pitch, float roll)
{
    int n = 0;
    n = emit_box(truck_scratch, n, pitch, roll, 0.0f, 0.46f, 0.02f, 0.46f, 0.10f, 1.05f, 0.28f, 0.16f, 0.12f);
    n = emit_box(truck_scratch, n, pitch, roll, 0.0f, 0.74f, -0.02f, 0.50f, 0.20f, 0.78f, 0.74f, 0.24f, 0.16f);
    n = emit_box(truck_scratch, n, pitch, roll, 0.0f, 0.78f, 0.78f, 0.46f, 0.12f, 0.32f, 0.62f, 0.20f, 0.14f);
    n = emit_box(truck_scratch, n, pitch, roll, 0.0f, 1.16f, -0.18f, 0.46f, 0.26f, 0.40f, 0.93f, 0.88f, 0.78f);
    n = emit_box(truck_scratch, n, pitch, roll, 0.0f, 1.44f, -0.16f, 0.50f, 0.05f, 0.46f, 0.52f, 0.16f, 0.12f);
    n = emit_box(truck_scratch, n, pitch, roll, 0.0f, 1.18f, 0.24f, 0.38f, 0.16f, 0.03f, 0.55f, 0.72f, 0.78f);
    n = emit_box(truck_scratch, n, pitch, roll, 0.0f, 0.86f, -0.92f, 0.48f, 0.16f, 0.32f, 0.48f, 0.18f, 0.12f);
    n = emit_box(truck_scratch, n, pitch, roll, -0.46f, 0.98f, -0.92f, 0.04f, 0.10f, 0.30f, 0.40f, 0.16f, 0.12f);
    n = emit_box(truck_scratch, n, pitch, roll, 0.46f, 0.98f, -0.92f, 0.04f, 0.10f, 0.30f, 0.40f, 0.16f, 0.12f);
    n = emit_box(truck_scratch, n, pitch, roll, 0.0f, 0.40f, 1.12f, 0.48f, 0.08f, 0.06f, 0.18f, 0.16f, 0.16f);
    n = emit_box(truck_scratch, n, pitch, roll, 0.0f, 0.48f, 1.08f, 0.10f, 0.08f, 0.08f, 0.25f, 0.25f, 0.28f);
    n = emit_box(truck_scratch, n, pitch, roll, -0.28f, 0.62f, 1.08f, 0.08f, 0.06f, 0.03f, 0.95f, 0.90f, 0.55f);
    n = emit_box(truck_scratch, n, pitch, roll, 0.28f, 0.62f, 1.08f, 0.08f, 0.06f, 0.03f, 0.95f, 0.90f, 0.55f);
    n = emit_box(truck_scratch, n, pitch, roll, -0.52f, 1.05f, 0.10f, 0.06f, 0.05f, 0.08f, 0.15f, 0.15f, 0.16f);
    n = emit_box(truck_scratch, n, pitch, roll, 0.52f, 1.05f, 0.10f, 0.06f, 0.05f, 0.08f, 0.15f, 0.15f, 0.16f);
    n = emit_box(truck_scratch, n, pitch, roll, 0.0f, 0.95f, -1.22f, 0.16f, 0.16f, 0.06f, 0.12f, 0.12f, 0.12f);
    n = emit_wheel(truck_scratch, n, pitch, roll, -0.56f, 0.72f);
    n = emit_wheel(truck_scratch, n, pitch, roll, 0.56f, 0.72f);
    n = emit_wheel(truck_scratch, n, pitch, roll, -0.56f, -0.72f);
    n = emit_wheel(truck_scratch, n, pitch, roll, 0.56f, -0.72f);
    if (winching) {
        float rx, ry, rz;
        xform_truck(0.0f, 1.15f, 0.4f, pitch, roll, &rx, &ry, &rz);
        n = emit_rope(truck_scratch, n, rx, ry, rz, winch_x, world_height(winch_x, winch_z) + 1.5f, winch_z);
    }
    return n;
}

static void sample_stick(float* steer, float* throttle)
{
    circlePosition pad;
    u32 held = hidKeysHeld();
    hidCircleRead(&pad);
    *steer = (float)pad.dx / 156.0f;
    *throttle = (float)pad.dy / 156.0f;
    if (held & KEY_DRIGHT) *steer += 1.0f;
    if (held & KEY_DLEFT) *steer -= 1.0f;
    if (held & KEY_DUP) *throttle += 1.0f;
    if (held & KEY_DDOWN) *throttle -= 1.0f;
    *steer = clampf(*steer, -1.0f, 1.0f);
    *throttle = clampf(*throttle, -1.0f, 1.0f);
    if (fabsf(*steer) < 0.12f) *steer = 0.0f;
    if (fabsf(*throttle) < 0.12f) *throttle = 0.0f;
}

static void remember_trail(void)
{
    float lx, lz, dx, dz;
    if (trail_count > 0) {
        int last = (trail_head + TRAIL_MAX - 1) % TRAIL_MAX;
        dx = pos_x - trail_x[last];
        dz = pos_z - trail_z[last];
        if (dx * dx + dz * dz < 14.0f * 14.0f) return;
    }
    lx = pos_x;
    lz = pos_z;
    trail_x[trail_head] = lx;
    trail_z[trail_head] = lz;
    trail_head = (trail_head + 1) % TRAIL_MAX;
    if (trail_count < TRAIL_MAX) trail_count++;
}

static void drive(float dt)
{
    u32 down = hidKeysDown();
    u32 held = hidKeysHeld();
    float steer, throttle;
    float facing_x = sinf(yaw);
    float facing_z = cosf(yaw);
    float prev_x = pos_x;
    float prev_z = pos_z;
    float front_h, back_h, grade;
    float max_spd, accel, target, slide;
    circlePosition cstick;

    sample_stick(&steer, &throttle);
    hidCstickRead(&cstick);
    cam_orbit += ((float)cstick.dx / 156.0f) * dt * 2.4f;
    cam_dist -= ((float)cstick.dy / 156.0f) * dt * 7.0f;
    if (held & KEY_L) cam_orbit -= dt * 1.4f;
    if (held & KEY_R) cam_orbit += dt * 1.4f;
    if (held & KEY_ZL) cam_dist -= dt * 8.0f;
    if (held & KEY_ZR) cam_dist += dt * 8.0f;
    cam_dist = clampf(cam_dist, 5.5f, 16.0f);

    if (down & KEY_SELECT) {
        low_gear = !low_gear;
        toast_set(low_gear ? "Low gear. Better on hills." : "High gear. More speed.");
    }

    front_h = world_height(pos_x + facing_x * 1.3f, pos_z + facing_z * 1.3f);
    back_h = world_height(pos_x - facing_x * 1.3f, pos_z - facing_z * 1.3f);
    grade = (front_h - back_h) / 2.6f;

    if (held & KEY_Y) {
        if (!winching) {
            if (world_nearest_tree(pos_x, pos_z, 20.0f, &winch_x, &winch_z)) {
                winching = 1;
                toast_set("Winch hooked to a tree.");
            } else if (down & KEY_Y) {
                toast_set("No tree close enough.");
            }
        }
    } else {
        winching = 0;
    }

    if (winching) {
        float dx = winch_x - pos_x;
        float dz = winch_z - pos_z;
        float dist = sqrtf(dx * dx + dz * dz);
        speed = 0.0f;
        if (dist > 1.8f) {
            pos_x += dx / dist * 9.0f * dt;
            pos_z += dz / dist * 9.0f * dt;
        }
    } else {
        max_spd = low_gear ? 8.5f : 17.5f;
        accel = low_gear ? 12.0f : 7.5f;
        if (world_height(pos_x, pos_z) < WATER_Y + 0.15f) {
            max_spd *= 0.4f;
            accel *= 0.55f;
        }
        target = throttle * (throttle < 0.0f ? 6.0f : max_spd);
        if (!low_gear && throttle > 0.0f && grade > 0.22f) target *= 0.35f;
        if (throttle > 0.0f && grade > 0.42f) target *= 0.25f;
        if (held & KEY_B) target = 0.0f;
        {
            float diff = target - speed;
            float step = accel * dt;
            if (fabsf(diff) <= step) speed = target;
            else speed += (diff > 0.0f ? step : -step);
        }
        slide = low_gear ? 4.0f : 10.0f;
        speed += -grade * slide * dt;
        speed = clampf(speed, -6.0f, max_spd);
        if (!low_gear && throttle > 0.5f && speed < 1.2f && grade > 0.25f && !hill_hint) {
            toast_set("Steep ground. Press Select for low gear.");
            hill_hint = 1;
        }
        /* Stick right is +steer. At yaw 0 the nose points +Z and the camera looks along +Z,
           so screen-right is world -X. A right stick must decrease yaw. Reverse keeps the
           extra sign so the nose swings the other way while backing up. */
        yaw -= steer * dt * 1.7f * (0.30f + clampf(fabsf(speed), 0.0f, 10.0f) / 10.0f) * (speed < -0.2f ? -1.0f : 1.0f);
        pos_x += sinf(yaw) * speed * dt;
        pos_z += cosf(yaw) * speed * dt;
    }

    if (down & KEY_X) {
        pos_x -= sinf(yaw) * 4.0f;
        pos_z -= cosf(yaw) * 4.0f;
        speed = 0.0f;
        winching = 0;
        toast_set("Backed out.");
    }

    if (world_height(pos_x, pos_z) < WATER_Y - 0.85f) {
        pos_x = prev_x;
        pos_z = prev_z;
        speed = 0.0f;
        toast_set("Too deep. Follow the dirt track.");
    }

    {
        float ground = world_height(pos_x, pos_z);
        float rest = ground + 0.12f;
        float err = rest - pos_y;
        if (fabsf(err) > 4.0f) {
            pos_y = rest;
            sus_v = 0.0f;
        } else {
            float damp = 8.5f * dt;
            if (damp > 0.45f) damp = 0.45f;
            sus_v += err * 52.0f * dt;
            sus_v -= sus_v * damp;
            pos_y += sus_v * dt;
            if (pos_y < ground) {
                pos_y = ground;
                if (sus_v < 0.0f) sus_v = -sus_v * 0.1f;
            }
        }
        wheel_drop = clampf(pos_y - rest, -0.04f, 0.20f);
    }
    wheel_spin += speed * dt / 0.30f;
    distance_m += fabsf(speed) * dt;
    remember_trail();

    {
        float cx, cz;
        if (world_touch_cabin(pos_x, pos_z, 6.5f, &cx, &cz)) {
            int before = world_cabin_count();
            world_remember_cabin(cx, cz);
            if (world_cabin_count() > before) toast_set("Cabin found. Touch it on the map list to return.");
            if (down & KEY_A) {
                time_of_day += 0.25f;
                if (time_of_day >= 1.0f) time_of_day -= 1.0f;
                toast_set("You rest, and the light changes.");
                autosave_t = 20.0f;
            }
        }
    }
}

static void fill_rows(CabinRow rows[6], float map_scale)
{
    int i, r, count;
    for (r = 0; r < 6; r++) rows[r].used = 0;
    count = world_cabin_count();
    for (i = 0; i < count; i++) {
        float cx, cz, dx, dz, dist;
        CabinRow row;
        int slot = 0;
        world_cabin_at(i, &cx, &cz);
        dx = cx - pos_x;
        dz = cz - pos_z;
        dist = sqrtf(dx * dx + dz * dz);
        row.x = cx;
        row.z = cz;
        row.dist = dist;
        row.used = 1;
        row.sx = 0;
        row.sy = 0;
        for (r = 0; r < 6; r++) {
            if (!rows[r].used || dist < rows[r].dist) {
                slot = r;
                break;
            }
            slot = r + 1;
        }
        if (slot >= 6) continue;
        for (r = 5; r > slot; r--) rows[r] = rows[r - 1];
        rows[slot] = row;
    }
    for (r = 0; r < 6; r++) {
        rows[r].sx = LIST_X;
        rows[r].sy = LIST_Y + (float)r * LIST_H;
        (void)map_scale;
    }
}

static void try_fast_travel(void)
{
    touchPosition touch;
    CabinRow rows[6];
    int r;
    if (!(hidKeysDown() & KEY_TOUCH)) return;
    hidTouchRead(&touch);
    fill_rows(rows, 1.0f);
    for (r = 0; r < 6; r++) {
        if (!rows[r].used) continue;
        if ((float)touch.px >= rows[r].sx && (float)touch.px <= rows[r].sx + LIST_W &&
            (float)touch.py >= rows[r].sy && (float)touch.py <= rows[r].sy + LIST_H) {
            pos_x = rows[r].x;
            pos_z = rows[r].z + 5.0f;
            pos_y = world_height(pos_x, pos_z) + 0.12f;
            sus_v = 0.0f;
            speed = 0.0f;
            winching = 0;
            cam_ready = 0;
            toast_set("Back at a cabin.");
            autosave_t = 20.0f;
            world_update(pos_x, pos_z);
            return;
        }
    }
}

static int load_game(SaveData* save)
{
    FILE* file = fopen(SAVE_PATH, "rb");
    size_t n;
    if (!file) return 0;
    n = fread(save, 1, sizeof(*save), file);
    fclose(file);
    if (n != sizeof(*save)) return 0;
    if (save->magic != SAVE_MAGIC || save->version != SAVE_VERSION) return 0;
    if (save->cabin_count > MAX_CABINS) return 0;
    if (!finite_f(save->x) || !finite_f(save->z) || !finite_f(save->yaw)) return 0;
    if (!finite_f(save->time_of_day) || !finite_f(save->distance)) return 0;
    return 1;
}

static void save_game(void)
{
    SaveData save;
    FILE* file;
    int i, count;
    memset(&save, 0, sizeof(save));
    save.magic = SAVE_MAGIC;
    save.version = SAVE_VERSION;
    save.seed = world_seed();
    save.x = pos_x;
    save.z = pos_z;
    save.yaw = yaw;
    save.time_of_day = time_of_day;
    save.distance = distance_m;
    save.low_gear = (u8)(low_gear ? 1 : 0);
    count = world_cabin_count();
    if (count > MAX_CABINS) count = MAX_CABINS;
    save.cabin_count = (u8)count;
    for (i = 0; i < count; i++) world_cabin_at(i, &save.cabin_x[i], &save.cabin_z[i]);
    mkdir("sdmc:/3ds", 0777);
    mkdir("sdmc:/3ds/slowtrail", 0777);
    file = fopen(SAVE_PATH, "wb");
    if (!file) return;
    fwrite(&save, 1, sizeof(save), file);
    fclose(file);
}

static void blend_keys(float t, const float* times, const float colors[][3], int count, float* r, float* g, float* b)
{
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

static const char* time_name(float t)
{
    if (t < 0.18f) return "Dawn";
    if (t < 0.62f) return "Day";
    if (t < 0.78f) return "Dusk";
    return "Night";
}

static void sky_and_tint(float* sr, float* sg, float* sb, float* tr, float* tg, float* tb)
{
    static const float times[5] = { 0.00f, 0.16f, 0.40f, 0.74f, 1.00f };
    static const float sky[5][3] = {
        { 0.95f, 0.62f, 0.42f },
        { 0.98f, 0.72f, 0.50f },
        { 0.55f, 0.74f, 0.90f },
        { 0.86f, 0.40f, 0.28f },
        { 0.07f, 0.09f, 0.16f }
    };
    static const float tint[5][3] = {
        { 1.00f, 0.78f, 0.62f },
        { 1.00f, 0.86f, 0.74f },
        { 1.00f, 1.00f, 1.00f },
        { 1.00f, 0.68f, 0.52f },
        { 0.42f, 0.48f, 0.72f }
    };
    float wrapped = time_of_day;
    if (wrapped >= 1.0f) wrapped = 0.99f;
    blend_keys(wrapped, times, sky, 5, sr, sg, sb);
    blend_keys(wrapped, times, tint, 5, tr, tg, tb);
    /* The night key sits at the wrap. Blend the last step back toward dawn. */
    if (time_of_day > 0.90f) {
        float u = (time_of_day - 0.90f) / 0.10f;
        *sr = *sr + (0.95f - *sr) * u;
        *sg = *sg + (0.62f - *sg) * u;
        *sb = *sb + (0.42f - *sb) * u;
        *tr = *tr + (1.00f - *tr) * u;
        *tg = *tg + (0.78f - *tg) * u;
        *tb = *tb + (0.62f - *tb) * u;
    }
}

static void bind_shader(void)
{
    C3D_AttrInfo* attr;
    int i;
    C3D_BindProgram(&program);
    attr = C3D_GetAttrInfo();
    AttrInfo_Init(attr);
    AttrInfo_AddLoader(attr, 0, GPU_FLOAT, 3);
    AttrInfo_AddLoader(attr, 1, GPU_FLOAT, 4);
    for (i = 0; i < 4; i++) {
        C3D_TexEnv* env = C3D_GetTexEnv(i);
        C3D_TexEnvInit(env);
        if (i == 0) {
            C3D_TexEnvSrc(env, C3D_Both, GPU_PRIMARY_COLOR, 0, 0);
            C3D_TexEnvFunc(env, C3D_Both, GPU_REPLACE);
        }
    }
    C3D_CullFace(GPU_CULL_NONE);
    C3D_DepthTest(true, GPU_GREATER, GPU_WRITE_ALL);
}

static void draw_text(float x, float y, float scale, u32 color, const char* str)
{
    C2D_Text text;
    C2D_TextParse(&text, text_buf, str);
    C2D_TextOptimize(&text);
    C2D_DrawText(&text, C2D_WithColor, x, y, 0.5f, scale, scale, color);
}

static void draw_map(void)
{
    int radius = world_radius();
    int pcx = (int)floorf(pos_x / CHUNK_WORLD);
    int pcz = (int)floorf(pos_z / CHUNK_WORLD);
    float map_scale = MAP_S / (CHUNK_WORLD * (float)(radius * 2 + 1) + 6.0f);
    float origin_x = MAP_X + MAP_S * 0.5f;
    float origin_y = MAP_Y + MAP_S * 0.5f;
    int dx, dz, i;
    char line[80];
    CabinRow rows[6];
    u32 ink = hud_rgb(48, 36, 24);
    u32 muted = hud_rgb(90, 70, 48);

    C2D_DrawRectSolid(MAP_X - 2, MAP_Y - 2, 0.2f, MAP_S + 4, MAP_S + 4, hud_rgb(86, 62, 40));
    C2D_DrawRectSolid(MAP_X, MAP_Y, 0.3f, MAP_S, MAP_S, hud_rgb(214, 196, 164));

    for (dz = -radius; dz <= radius; dz++) {
        for (dx = -radius; dx <= radius; dx++) {
            int cx = pcx + dx;
            int cz = pcz + dz;
            int state = world_chunk_state(cx, cz);
            float ox = (float)cx * CHUNK_WORLD;
            float oz = (float)cz * CHUNK_WORLD;
            float x0 = origin_x + (ox - pos_x) * map_scale;
            float y0 = origin_y - (oz + CHUNK_WORLD - pos_z) * map_scale;
            float rw = CHUNK_WORLD * map_scale;
            float rh = CHUNK_WORLD * map_scale;
            u32 color;
            float h;
            if (state == 0) continue;
            if (state == 1) color = hud_rgb(168, 160, 142);
            else {
                h = world_height(ox + CHUNK_WORLD * 0.5f, oz + CHUNK_WORLD * 0.5f);
                if (h < WATER_Y + 0.4f) color = hud_rgb(92, 150, 176);
                else if (h > 12.0f) color = hud_rgb(210, 214, 216);
                else color = hud_rgb(92, 140, 72);
            }
            C2D_DrawRectSolid(x0, y0, 0.4f, rw - 0.6f, rh - 0.6f, color);
        }
    }

    for (i = 0; i < trail_count; i++) {
        float sx = origin_x + (trail_x[i] - pos_x) * map_scale;
        float sy = origin_y - (trail_z[i] - pos_z) * map_scale;
        if (sx < MAP_X || sy < MAP_Y || sx > MAP_X + MAP_S || sy > MAP_Y + MAP_S) continue;
        C2D_DrawRectSolid(sx - 1.0f, sy - 1.0f, 0.5f, 2.0f, 2.0f, hud_rgb(120, 78, 40));
    }

    for (i = -4; i <= 4; i++) {
        float wz = pos_z + (float)i * 18.0f;
        float wx = world_river_x(wz);
        float sx = origin_x + (wx - pos_x) * map_scale;
        float sy = origin_y - (wz - pos_z) * map_scale;
        if (sx < MAP_X || sy < MAP_Y || sx > MAP_X + MAP_S || sy > MAP_Y + MAP_S) continue;
        C2D_DrawRectSolid(sx - 1.5f, sy - 1.5f, 0.55f, 3.0f, 3.0f, hud_rgb(70, 130, 170));
    }

    {
        float fx = sinf(yaw);
        float fz = cosf(yaw);
        float rx = cosf(yaw);
        float rz = -sinf(yaw);
        float cx = origin_x;
        float cy = origin_y;
        C2D_DrawTriangle(
            cx + fx * 6.0f, cy - fz * 6.0f, hud_rgb(150, 42, 28),
            cx - fx * 4.0f + rx * 4.0f, cy + fz * 4.0f - rz * 4.0f, hud_rgb(90, 24, 16),
            cx - fx * 4.0f - rx * 4.0f, cy + fz * 4.0f + rz * 4.0f, hud_rgb(90, 24, 16),
            0.7f);
    }

    draw_text(8, 2, 0.55f, ink, "Slow Trail");
    draw_text(250, 2, 0.48f, ink, time_name(time_of_day));

    snprintf(line, sizeof(line), "%s gear", low_gear ? "Low" : "High");
    draw_text(LIST_X, 22, 0.46f, ink, line);
    snprintf(line, sizeof(line), "%d km/h", (int)(fabsf(speed) * 3.6f + 0.5f));
    draw_text(LIST_X, 38, 0.46f, ink, line);
    if (distance_m < 1000.0f) snprintf(line, sizeof(line), "%d m driven", (int)distance_m);
    else snprintf(line, sizeof(line), "%.1f km driven", distance_m / 1000.0f);
    draw_text(LIST_X, 54, 0.42f, muted, line);
    snprintf(line, sizeof(line), "land %d", world_ready_count());
    draw_text(LIST_X, 70, 0.42f, muted, line);
    snprintf(line, sizeof(line), "growing %d", world_pending());
    draw_text(LIST_X, 84, 0.42f, muted, line);
    snprintf(line, sizeof(line), "put away %lu", (unsigned long)world_freed());
    draw_text(LIST_X, 98, 0.42f, muted, line);

    fill_rows(rows, map_scale);
    draw_text(LIST_X, LIST_Y - 14, 0.42f, ink, "Cabins");
    for (i = 0; i < 6; i++) {
        if (!rows[i].used) continue;
        C2D_DrawRectSolid(rows[i].sx, rows[i].sy, 0.4f, LIST_W, LIST_H - 1.0f, hud_rgb(232, 214, 180));
        if (rows[i].dist < 1000.0f) snprintf(line, sizeof(line), "Camp  %dm", (int)rows[i].dist);
        else snprintf(line, sizeof(line), "Camp  %.1fkm", rows[i].dist / 1000.0f);
        draw_text(rows[i].sx + 4.0f, rows[i].sy + 1.0f, 0.40f, ink, line);
    }

    if (photo_mode) {
        int kind = 0;
        float cp = cosf(photo_pitch);
        float fx = sinf(photo_yaw) * cp;
        float fy = sinf(photo_pitch);
        float fz = cosf(photo_yaw) * cp;
        int hit = world_spot_animal(pos_x, pos_y + 1.65f, pos_z, fx, fy, fz, anim_t, &kind);
        draw_text(8, 176, 0.42f, ink, "Circle Pad aims. A snaps.");
        draw_text(8, 194, 0.40f, muted, hit ? world_animal_name(kind) : "Nothing in frame");
        draw_text(8, 210, 0.38f, muted, "B puts the camera away");
    } else if (paused) {
        draw_text(8, 176, 0.46f, ink, "Paused");
        draw_text(8, 194, 0.42f, muted, "A resume");
        draw_text(8, 210, 0.42f, muted, "X save and quit");
    } else if (toast_t > 0.0f) {
        draw_text(8, 178, 0.42f, ink, toast);
        draw_text(8, 198, 0.38f, muted, "Y winch  B brake  X back  A rest");
        draw_text(8, 214, 0.38f, muted, "Pad drives  L R look  Select gear");
    } else {
        draw_text(8, 178, 0.40f, muted, "The valley builds as you drive");
        draw_text(8, 196, 0.40f, muted, "and puts itself away behind you.");
        draw_text(8, 214, 0.38f, muted, "Y winch  A rest  Select gear  Start");
    }
    C2D_DrawRectSolid(CAM_X, CAM_Y, 0.4f, CAM_W, CAM_H, hud_rgb(92, 58, 34));
    draw_text(CAM_X + 36.0f, CAM_Y + 3.0f, 0.48f, hud_rgb(255, 236, 210), photo_mode ? "Close camera" : "Camera");
}

static int touch_camera(void)
{
    touchPosition touch;
    if (!(hidKeysDown() & KEY_TOUCH)) return 0;
    hidTouchRead(&touch);
    return (float)touch.px >= CAM_X && (float)touch.px <= CAM_X + CAM_W &&
        (float)touch.py >= CAM_Y && (float)touch.py <= CAM_Y + CAM_H;
}

static int save_photo_bmp(u8* fb, u16 fw, u16 fh)
{
    char path[64];
    FILE* file;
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
    file = NULL;
    for (n = 1; n <= 99; n++) {
        snprintf(path, sizeof(path), "sdmc:/3ds/slowtrail/pic%02d.bmp", n);
        file = fopen(path, "rb");
        if (!file) break;
        fclose(file);
        file = NULL;
    }
    if (n > 99) return 0;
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
    fwrite(hdr, 1, 54, file);

    GSPGPU_InvalidateDataCache(fb, (u32)fw * (u32)fh * 3u);
    for (y = 0; y < 240; y++) {
        for (x = 0; x < 400; x++) {
            u32 o = portrait ? ((u32)y + (u32)x * 240u) * 3u : ((u32)y * (u32)fw + (u32)x) * 3u;
            row[x * 3] = fb[o];
            row[x * 3 + 1] = fb[o + 1];
            row[x * 3 + 2] = fb[o + 2];
        }
        fwrite(row, 1, sizeof(row), file);
    }
    fclose(file);
    snprintf(photo_msg, sizeof(photo_msg), "Saved pic%02d.bmp%s%s.", n,
        snap_hit ? ". A " : ". Just the valley",
        snap_hit ? world_animal_name(snap_kind) : "");
    if (snap_hit) {
        snprintf(photo_msg, sizeof(photo_msg), "Saved pic%02d.bmp. A %s is in it.", n, world_animal_name(snap_kind));
    } else {
        snprintf(photo_msg, sizeof(photo_msg), "Saved pic%02d.bmp. Just the valley.", n);
    }
    return 1;
}

static void scene_render(float dt)
{
    float sr, sg, sb, tr, tg, tb;
    float facing_x = sinf(yaw + cam_orbit);
    float facing_z = cosf(yaw + cam_orbit);
    float want_x, want_y, want_z;
    float look_y;
    float ground;
    float fog_start, fog_end;
    int truck_n;
    float pitch, roll;
    float front_h, back_h, left_h, right_h;
    C3D_Mtx view;
    C3D_BufInfo* buf;
    u32 clear;

    sky_and_tint(&sr, &sg, &sb, &tr, &tg, &tb);
    clear = ((u32)(u8)(sr * 255.0f) << 24) | ((u32)(u8)(sg * 255.0f) << 16) | ((u32)(u8)(sb * 255.0f) << 8) | 0xFFu;

    if (photo_mode) {
        float cp = cosf(photo_pitch);
        float fx = sinf(photo_yaw) * cp;
        float fy = sinf(photo_pitch);
        float fz = cosf(photo_yaw) * cp;
        cam_x = pos_x;
        cam_y = pos_y + 1.65f;
        cam_z = pos_z;
        want_x = cam_x + fx * 12.0f;
        want_y = cam_y + fy * 12.0f;
        want_z = cam_z + fz * 12.0f;
        look_y = want_y;
        cam_ready = 1;
    } else {
        want_x = pos_x - facing_x * cam_dist;
        want_z = pos_z - facing_z * cam_dist;
        want_y = pos_y + 2.4f + cam_dist * 0.22f;
        ground = world_height(want_x, want_z);
        if (want_y < ground + 1.2f) want_y = ground + 1.2f;
        if (!cam_ready) {
            cam_x = want_x;
            cam_y = want_y;
            cam_z = want_z;
            cam_ready = 1;
        } else {
            float follow = 0.18f;
            cam_x += (want_x - cam_x) * follow;
            cam_y += (want_y - cam_y) * follow;
            cam_z += (want_z - cam_z) * follow;
        }
        look_y = pos_y + 1.15f;
        want_x = pos_x;
        want_y = look_y;
        want_z = pos_z;
    }

    front_h = world_height(pos_x + sinf(yaw) * 1.2f, pos_z + cosf(yaw) * 1.2f);
    back_h = world_height(pos_x - sinf(yaw) * 1.2f, pos_z - cosf(yaw) * 1.2f);
    left_h = world_height(pos_x - cosf(yaw) * 0.6f, pos_z + sinf(yaw) * 0.6f);
    right_h = world_height(pos_x + cosf(yaw) * 0.6f, pos_z - sinf(yaw) * 0.6f);
    {
        float target_pitch = clampf(atanf((front_h - back_h) / 2.4f), -0.45f, 0.45f);
        float target_roll = clampf(atanf((right_h - left_h) / 1.2f), -0.35f, 0.35f);
        float damp = 7.0f * dt;
        if (damp > 0.4f) damp = 0.4f;
        pitch_v += (target_pitch - body_pitch) * 28.0f * dt;
        roll_v += (target_roll - body_roll) * 28.0f * dt;
        pitch_v -= pitch_v * damp;
        roll_v -= roll_v * damp;
        body_pitch += pitch_v * dt;
        body_roll += roll_v * dt;
    }
    pitch = body_pitch;
    roll = body_roll;
    truck_n = build_truck(pitch, roll);
    if (truck_vbo && truck_n > 0) memcpy(truck_vbo, truck_scratch, (size_t)truck_n * sizeof(Vtx));

    fog_start = (world_radius() >= 3) ? 48.0f : 34.0f;
    fog_end = (world_radius() >= 3) ? 118.0f : 82.0f;

    Mtx_LookAt(&view,
        FVec4_New(cam_x, cam_y, cam_z, 1.0f),
        FVec4_New(photo_mode ? want_x : pos_x, photo_mode ? want_y : look_y, photo_mode ? want_z : pos_z, 1.0f),
        FVec4_New(0.0f, 1.0f, 0.0f, 0.0f),
        false);

    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
    world_reclaim();
    if (snap_fb) {
        if (save_photo_bmp(snap_fb, snap_fw, snap_fh)) toast_set(photo_msg);
        else toast_set("Could not save the picture.");
        snap_fb = NULL;
        toast_t = 4.0f;
    }
    C3D_RenderTargetClear(target_top, C3D_CLEAR_ALL, clear, 0);
    C3D_FrameDrawOn(target_top);
    bind_shader();
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, u_projection, &projection);
    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, u_modelview, &view);
    C3D_FVUnifSet(GPU_VERTEX_SHADER, u_tint, tr, tg, tb, 1.0f);
    C3D_FVUnifSet(GPU_VERTEX_SHADER, u_fog_color, sr, sg, sb, 1.0f);
    C3D_FVUnifSet(GPU_VERTEX_SHADER, u_cam, cam_x, cam_y, cam_z, 1.0f);
    C3D_FVUnifSet(GPU_VERTEX_SHADER, u_fog_range, fog_start, fog_end, 0.0f, 0.0f);

    world_draw(0);
    world_draw(1);
    world_draw(2);
    world_draw_life(anim_t);
    if (!photo_mode && truck_vbo && truck_n > 0) {
        buf = C3D_GetBufInfo();
        BufInfo_Init(buf);
        BufInfo_Add(buf, truck_vbo, sizeof(Vtx), 2, 0x10);
        C3D_DrawArrays(GPU_TRIANGLES, 0, truck_n);
    }

    C2D_TargetClear(target_bot, hud_rgb(236, 224, 196));
    C2D_SceneBegin(target_bot);
    C2D_TextBufClear(text_buf);
    draw_map();
    if (snap_request) {
        snap_fb = gfxGetFramebuffer(GFX_TOP, GFX_LEFT, &snap_fw, &snap_fh);
        snap_request = 0;
    }
    C3D_FrameEnd(0);
}

static void scene_init(void)
{
    vshader_dvlb = DVLB_ParseFile((u32*)vshader_shbin, vshader_shbin_size);
    if (!vshader_dvlb) svcBreak(USERBREAK_PANIC);
    shaderProgramInit(&program);
    shaderProgramSetVsh(&program, &vshader_dvlb->DVLE[0]);
    C3D_BindProgram(&program);
    u_projection = shaderInstanceGetUniformLocation(program.vertexShader, "projection");
    u_modelview = shaderInstanceGetUniformLocation(program.vertexShader, "modelView");
    u_tint = shaderInstanceGetUniformLocation(program.vertexShader, "tint");
    u_fog_color = shaderInstanceGetUniformLocation(program.vertexShader, "fogColor");
    u_cam = shaderInstanceGetUniformLocation(program.vertexShader, "camPos");
    u_fog_range = shaderInstanceGetUniformLocation(program.vertexShader, "fogRange");
    Mtx_PerspTilt(&projection, C3D_AngleFromDegrees(52.0f), C3D_AspectRatioTop, 0.08f, 320.0f, false);
    text_buf = C2D_TextBufNew(2048);
    truck_vbo = (Vtx*)linearAlloc(sizeof(truck_scratch));
    cam_dist = 9.0f;
    cam_orbit = 0.0f;
    time_of_day = 0.32f;
}

static void scene_exit(void)
{
    if (truck_vbo) linearFree(truck_vbo);
    C2D_TextBufDelete(text_buf);
    shaderProgramFree(&program);
    DVLB_Free(vshader_dvlb);
}

int main(void)
{
    SaveData save;
    int loaded;
    bool is_new = false;
    u64 prev;
    float home_x, home_z;

    gfxInitDefault();
    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE * 2);
    C2D_Init(C2D_DEFAULT_MAX_OBJECTS);
    C2D_Prepare();

    target_top = C3D_RenderTargetCreate(240, 400, GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
    C3D_RenderTargetSetOutput(target_top, GFX_TOP, GFX_LEFT, DISPLAY_TRANSFER_FLAGS);
    target_bot = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);

    APT_CheckNew3DS(&is_new);
    if (is_new) osSetSpeedupEnable(true);

    scene_init();
    loaded = load_game(&save);
    world_init(loaded ? save.seed : (u32)(osGetTime() & 0xFFFFFFFFu), is_new);
    world_spawn(&pos_x, &pos_z);
    yaw = 0.0f;
    if (loaded) {
        pos_x = save.x;
        pos_z = save.z;
        yaw = save.yaw;
        time_of_day = save.time_of_day;
        if (time_of_day < 0.0f || time_of_day > 1.0f) time_of_day = 0.32f;
        distance_m = save.distance;
        low_gear = save.low_gear ? 1 : 0;
        world_set_cabins(save.cabin_x, save.cabin_z, save.cabin_count);
    }
    world_home(&home_x, &home_z);
    world_remember_cabin(home_x, home_z);
    pos_y = world_height(pos_x, pos_z) + 0.06f;
    world_warm(pos_x, pos_z);
    remember_trail();
    toast_set("Circle Pad drives. The land grows with you.");

    prev = osGetTime();
    while (aptMainLoop()) {
        u64 now = osGetTime();
        float dt = (float)(now - prev) / 1000.0f;
        u32 down;
        prev = now;
        if (dt < 0.0f || dt > 0.05f) dt = 0.05f;

        hidScanInput();
        down = hidKeysDown();
        if (!paused && touch_camera()) {
            photo_mode = !photo_mode;
            speed = 0.0f;
            if (photo_mode) {
                photo_yaw = yaw;
                photo_pitch = 0.08f;
                toast_set("Camera ready. Aim, then press A.");
            } else {
                cam_ready = 0;
            }
        } else if (paused) {
            if (down & KEY_A || down & KEY_START) paused = 0;
            else if (down & KEY_X) break;
        } else if (photo_mode) {
            float steer, throttle;
            sample_stick(&steer, &throttle);
            photo_yaw -= steer * dt * 1.5f;
            photo_pitch = clampf(photo_pitch + throttle * dt * 0.9f, -0.35f, 0.50f);
            if (down & KEY_B) {
                photo_mode = 0;
                cam_ready = 0;
            } else if (down & KEY_A) {
                float cp = cosf(photo_pitch);
                snap_hit = world_spot_animal(pos_x, pos_y + 1.65f, pos_z,
                    sinf(photo_yaw) * cp, sinf(photo_pitch), cosf(photo_yaw) * cp, anim_t, &snap_kind);
                snap_request = 1;
            }
            anim_t += dt;
            world_update(pos_x, pos_z);
        } else {
            if (down & KEY_START) paused = 1;
            else {
                drive(dt);
                try_fast_travel();
                world_update(pos_x, pos_z);
                time_of_day += dt / 420.0f;
                if (time_of_day >= 1.0f) time_of_day -= 1.0f;
                anim_t += dt;
                autosave_t += dt;
                if (autosave_t > 20.0f) {
                    save_game();
                    autosave_t = 0.0f;
                }
            }
        }
        if (toast_t > 0.0f) toast_t -= dt;
        scene_render(dt);
    }

    save_game();
    world_free();
    scene_exit();
    C2D_Fini();
    C3D_Fini();
    gfxExit();
    return 0;
}
