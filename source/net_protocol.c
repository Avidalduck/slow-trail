#include "net_protocol.h"
#include "rig.h"
#include "rewards.h"
#include "terrain.h"
#include "transfer.h"

#include <float.h>
#include <math.h>
#include <string.h>

_Static_assert(sizeof(float) == 4 && FLT_MANT_DIG == 24 && FLT_MAX_EXP == 128,
               "Trail snapshots require binary32 floats");

static const float pi = 3.14159265358979323846f;
static const float interval = 1.0f / 15.0f;
static const float contact_limit = .25f;
enum {
    MOTION_FLAGS = NET_TOW | NET_GAS | NET_REVERSE,
    ALL_FLAGS = MOTION_FLAGS | NET_FIXED | NET_STAGING | NET_WRECK | NET_LIGHTS | NET_UNGROUNDED,
    ALL_KIT = KIT_TYRES | KIT_LIFT | KIT_RACK | KIT_CARGO
};

// Little endian wire format, independent of compiler padding and alignment.
// All messages begin with "STR", version, seed and room. Beacons end there
// with a CRC. Snapshots append guest ID, sequence, sender role, ping flag,
// five binary32 values (x, y, z, yaw, speed), pitch and roll, signed lateral
// speed in 1/128 m/s units, flags, warp counter, binary32 day, signed
// steering, spin, four 2 mm spring positions (110 = neutral), four signed
// angle offsets, rig/locks (low/high nibble), kit, journey (16-bit serial
// and signed region, then job, stage, actor, progress, awards, actions),
// hitch target ID, slot and warp, accessories, brake lamps, tank and can
// levels, pour progress and source, transfer state and peer, peer join ID,
// request serial, reservation ticket, volume, peer warp, fitted cans, CRC.
static void put16(uint8_t *dst, uint16_t value) {
    dst[0] = (uint8_t)value;
    dst[1] = (uint8_t)(value >> 8);
}

static uint16_t get16(const uint8_t *src) {
    return (uint16_t)(src[0] | (src[1] << 8));
}

static int signed16(const uint8_t *src) {
    int value = get16(src);
    return value >= 32768 ? value - 65536 : value;
}

static void put32(uint8_t *dst, uint32_t value) {
    for (unsigned i = 0; i < 4; ++i)
        dst[i] = (uint8_t)(value >> (8 * i));
}

static uint32_t get32(const uint8_t *src) {
    uint32_t value = 0;
    for (unsigned i = 0; i < 4; ++i)
        value |= (uint32_t)src[i] << (8 * i);
    return value;
}

static uint32_t bits(float v) {
    uint32_t u;
    memcpy(&u, &v, sizeof u);
    return u;
}

static float read_float(const uint8_t *src) {
    uint32_t u = get32(src);
    float v;
    memcpy(&v, &u, sizeof v);
    return v;
}

// CRC-32 detects damaged data. It does not authenticate players.
static uint32_t crc32(const uint8_t *data, size_t size) {
    uint32_t crc = UINT32_MAX;
    while (size--) {
        crc ^= *data++;
        for (unsigned i = 0; i < 8; ++i)
            crc = (crc >> 1) ^ ((crc & 1u) ? UINT32_C(0xedb88320) : 0u);
    }
    return ~crc;
}

static void write_header(uint8_t *dst, TrailRoom room) {
    memcpy(dst, "STR", 3);
    dst[3] = TRAIL_VERSION;
    put32(dst + 4, room.seed);
    put32(dst + 8, room.id);
}

static bool valid(const uint8_t *src, size_t size) {
    return !memcmp(src, "STR", 3) && src[3] == TRAIL_VERSION &&
           get32(src + size - 4) == crc32(src, size - 4);
}

void trail_beacon(uint8_t *dst, TrailRoom room) {
    write_header(dst, room);
    put32(dst + 12, crc32(dst, 12));
}

bool trail_read_beacon(TrailRoom *out, const uint8_t *data, size_t size) {
    if (size != TRAIL_BEACON_SIZE || !valid(data, size) || !get32(data + 8)) return false;
    *out = (TrailRoom){get32(data + 4), get32(data + 8)};
    return true;
}

void trail_start(TrailLink *link, TrailRoom room, uint32_t guest) {
    *link = (TrailLink){.room = room, .guest = guest, .host = !guest};
}

void trail_guest_left(TrailLink *link) {
    // libctru can deliver packets queued before a disconnect.
    if (link->host && link->guest) {
        link->livery = 0;
        link->departed = link->guest;
        link->guest = 0;
        link->received_once = false;
        link->visible = false;
    }
}

static float wrap(float angle) {
    if (angle > pi || angle < -pi) angle = fmodf(angle, 2.0f * pi);
    if (angle > pi) angle -= 2.0f * pi;
    if (angle < -pi) angle += 2.0f * pi;
    return angle;
}

// One full turn spans 65536 steps. Both signs of pi encode as 0x8000.
static uint16_t pack_angle(float radians) {
    return (uint16_t)lroundf(wrap(radians) * (32768.0f / pi));
}

static float read_angle(const uint8_t *src) {
    return signed16(src) * (pi / 32768.0f);
}

static float blend_angle(float from, float to, float a) {
    return wrap(from + wrap(to - from) * a);
}

static bool within(float v, float limit) {
    // Check binary magnitude so NaN and infinity also fail on fast-math builds.
    return (bits(v) & UINT32_C(0x7fffffff)) <= bits(limit);
}

static bool valid_transfer(const NetTransfer *t) {
    if (t->state == SHARE_IDLE)
        return !(t->peer || t->warp || t->id || t->serial || t->ticket || t->amount);
    return t->state <= SHARE_REFUSE && t->peer && t->peer <= NET_PLAYERS && t->id && t->serial &&
           (t->state == SHARE_OFFER ? !t->ticket : t->ticket != 0) && t->amount && t->amount <= CAN_MAX;
}

static bool sane(const NetPose *pose) {
    const Journey *j = &pose->trip;
    if (pose->fuel > FUEL_MAX || pose->cans > CAN_MAX * CAN_COUNT || pose->can_count > CAN_COUNT ||
        pose->source > PUMP_CANS || !valid_transfer(&pose->transfer))
        return false;
    if (pose->rig >= RIG_COUNT || (pose->kit & ~ALL_KIT) || pose->locks > 2 || j->region < -3000 ||
        j->region > 3000 || j->job >= JOB_COUNT || (j->stage > 3 && j->stage != JOB_DONE) ||
        j->actor > NET_PLAYERS || j->awards > 31 || (j->actions & ~(ACTION_PULL | ACTION_PHOTO)))
        return false;
    if (pose->parts & ~(PART_LIGHT | PART_PAINT | PART_SNORKEL)) return false;
    if ((pose->flags & NET_TOW) && (!pose->tow || pose->tow > NET_PLAYERS || !pose->tow_id))
        return false;
    // Allow a little headroom around the physical stops (-205 to +265 mm).
    for (int i = 0; i < 4; ++i)
        if (!within(pose->spring[i], .27f) || pose->spring[i] < -.21f || !within(pose->phase[i], 1e7f))
            return false;
    return within(pose->x, 1e7f) && within(pose->y, 1e7f) && within(pose->z, 1e7f) &&
           within(pose->yaw, 1e7f) && within(pose->speed, 200.0f) && within(pose->slide, 200.f) &&
           within(pose->pitch, 1e7f) && within(pose->roll, 1e7f) && !(pose->flags & ~ALL_FLAGS) &&
           within(pose->steer, 1.f) && within(pose->spin, 1e7f) && within(pose->day, 1.f) &&
           pose->day >= 0 && pose->day < 1.f &&
           !((pose->flags & NET_GAS) && (pose->flags & NET_REVERSE));
}

static void stop_motion(NetPose *pose) {
    pose->speed = pose->slide = 0;
    pose->flags &= ~MOTION_FLAGS;
    pose->tow_id = pose->tow = pose->tow_warp = 0;
}

static void stale(NetPose *pose) {
    stop_motion(pose);
    pose->trip.actions = 0;
    pose->pour = pose->source = 0;
    pose->transfer = (NetTransfer){0};
}

bool trail_contact(const TrailLink *link, NetPose *out) {
    if (!out || !link->visible || link->age > contact_limit || (link->target.flags & NET_STAGING))
        return false;
    *out = link->target;
    // Cover the gap between successive snapshots. After a dropped packet
    // avoid projecting a truck through a turn or over an unseen cliff.
    float dt = fminf(link->age, .10f);
    float speed = hypotf(out->speed, out->slide);
    if (dt * speed > 2.f) dt = 2.f / speed;
    float fx = sinf(out->yaw), fz = cosf(out->yaw);
    out->x += dt * (fx * out->speed + fz * out->slide);
    out->z += dt * (fz * out->speed - fx * out->slide);
    out->spin = wrap(out->spin + dt * out->speed / tyre_radius(out->kit));
    return true;
}

// At 34 m/s a tire turns 5.4 radians between packets. Following the
// shortest arc between samples would make a forward-moving truck reverse
// its wheels. Integrate signed speed and blend only the residual error.
static float spin_step(float shown, const NetPose *target, float age, float dt, float blend) {
    float rate = target->speed / tyre_radius(target->kit);
    float step = rate * dt;
    float predicted = wrap(shown + step);
    float error = wrap(target->spin + rate * age - predicted);
    // At 30 fps the largest normal step plus correction stays below pi.
    // Don't reverse the wheel to correct jitter while creeping forward.
    float limit = 12.f * dt;
    if (step != 0) limit = fminf(limit, .5f * fabsf(step));
    return wrap(predicted + fmaxf(-limit, fminf(limit, error * blend)));
}

void trail_step(TrailLink *link, float dt) {
    if (!within(dt, FLT_MAX) || dt <= 0.0f) return;
    link->age = fminf(10.0f, link->age + dt);
    link->send_in = fmaxf(-interval, link->send_in - dt);
    link->ping_left = fmaxf(0.0f, link->ping_left - dt);
    if (link->age >= 1.5f) link->visible = false;
    if (!link->visible) return;

    NetPose *p = &link->shown;
    const NetPose *q = &link->target;
    // Retain a visual marker briefly through packet loss, never a live
    // cable or a spinning wheel on a ghost truck.
    if (link->age > contact_limit) {
        stale(p);
        return;
    }
    float a = 1.0f - expf(-18.0f * dt);
    p->x += (q->x - p->x) * a;
    p->y += (q->y - p->y) * a;
    p->z += (q->z - p->z) * a;
    p->yaw = blend_angle(p->yaw, q->yaw, a);
    p->pitch = blend_angle(p->pitch, q->pitch, a);
    p->roll = blend_angle(p->roll, q->roll, a);
    p->speed += (q->speed - p->speed) * a;
    p->slide += (q->slide - p->slide) * a;
    p->steer += (q->steer - p->steer) * a;
    for (int i = 0; i < 4; ++i) {
        p->spring[i] += (q->spring[i] - p->spring[i]) * a;
        p->phase[i] = blend_angle(p->phase[i], q->phase[i], a);
    }
    if (!(q->flags & (NET_FIXED | NET_STAGING))) p->spin = spin_step(p->spin, q, link->age, dt, a);
}

bool trail_expired(const TrailLink *link) {
    // The host stays open. A guest can briefly lose sight without rejoining.
    return !link->host && link->age >= 5.0f;
}

static bool encode(TrailLink *link, uint8_t *dst, const NetPose *local) {
    if (local->ping) link->ping_left = 0.8f;
    if (!sane(local)) return false;
    NetPose pose = *local;
    if (pose.flags & (NET_FIXED | NET_STAGING)) stop_motion(&pose);
    // Send both edges of an action immediately. Continuous motion and
    // progress still update at the normal snapshot rate.
    const Journey *j = &pose.trip, *last = &link->sent_trip;
    const NetTransfer *t = &pose.transfer;
    if (link->send_in > 0.0f && pose.flags == link->sent_flags && pose.warp == link->sent_warp &&
        pose.tow == link->sent_tow && t->state == link->sent_transfer &&
        (pose.pour != 0) == link->pouring && j->serial == last->serial && j->stage == last->stage &&
        j->actions == last->actions && j->awards == last->awards)
        return false;
    link->sent_flags = pose.flags;
    link->sent_warp = pose.warp;
    link->sent_tow = pose.tow;
    link->sent_transfer = t->state;
    link->pouring = pose.pour != 0;
    link->sent_trip = *j;

    link->send_in = fminf(link->send_in, 0.f) + interval;
    if (link->send_in <= 0.0f) link->send_in = interval;
    write_header(dst, link->room);
    put32(dst + 12, link->guest);
    put16(dst + 16, link->sent++);
    dst[18] = link->host;
    dst[19] = link->ping_left > 0.0f;
    put32(dst + 20, bits(local->x));
    put32(dst + 24, bits(local->y));
    put32(dst + 28, bits(local->z));
    put32(dst + 32, bits(wrap(local->yaw)));
    put32(dst + 36, bits(pose.speed));
    put16(dst + 40, pack_angle(local->pitch));
    put16(dst + 42, pack_angle(local->roll));
    put16(dst + 44, (uint16_t)lroundf(pose.slide * 128.f));
    dst[46] = pose.flags;
    dst[47] = pose.warp;
    put32(dst + 48, bits(pose.day));
    put16(dst + 52, (uint16_t)lroundf(pose.steer * 32767.f));
    put16(dst + 54, pack_angle(pose.spin));
    for (int i = 0; i < 4; ++i) {
        dst[56 + i] = (uint8_t)(110 + lroundf(pose.spring[i] * 500.f));
        put16(dst + 60 + 2 * i, pack_angle(pose.phase[i]));
    }
    dst[68] = pose.rig | (pose.locks << 4);
    dst[69] = pose.kit;
    put16(dst + 70, j->serial);
    put16(dst + 72, (uint16_t)j->region);
    dst[74] = j->job;
    dst[75] = j->stage;
    dst[76] = j->actor;
    dst[77] = j->progress;
    dst[78] = j->awards;
    dst[79] = j->actions;
    put32(dst + 80, pose.flags & NET_TOW ? pose.tow_id : 0);
    dst[84] = pose.flags & NET_TOW ? pose.tow : 0;
    dst[85] = pose.flags & NET_TOW ? pose.tow_warp : 0;
    dst[86] = pose.parts;
    dst[87] = pose.brake;
    put16(dst + 88, pose.fuel);
    put16(dst + 90, pose.cans);
    dst[92] = pose.pour;
    dst[93] = pose.pour ? pose.source : 0;
    dst[94] = t->state;
    dst[95] = t->peer;
    put32(dst + 96, t->id);
    put32(dst + 100, t->serial);
    put32(dst + 104, t->ticket);
    put16(dst + 108, t->amount);
    dst[110] = t->warp;
    // Also support reporting just the combined volume with no empty cans.
    dst[111] =
        pose.can_count * CAN_MAX >= pose.cans ? pose.can_count : (pose.cans + CAN_MAX - 1) / CAN_MAX;
    put32(dst + 112, crc32(dst, 112));
    return true;
}

bool trail_send(TrailLink *link, uint8_t *dst, const NetPose *local) {
    return (!link->host || link->visible) && encode(link, dst, local);
}

bool trail_receive(TrailLink *link, const uint8_t *data, size_t size) {
    if (size != TRAIL_PACKET_SIZE || !valid(data, size) || get32(data + 4) != link->room.seed ||
        get32(data + 8) != link->room.id || data[18] != !link->host || data[19] > 1 || data[87] > 1 ||
        (!data[92] && data[93]) || get16(data + 90) > data[111] * CAN_MAX)
        return false;

    uint32_t guest = get32(data + 12);
    if (!guest || guest == link->departed) return false;
    if (guest != link->guest && (!link->host || link->visible)) return false;

    uint16_t seq = get16(data + 16);
    if (link->received_once && guest == link->guest) {
        uint16_t ahead = (uint16_t)(seq - link->received);
        if (!ahead || ahead >= 0x8000u) return false;
    }

    NetPose pose = {.x = read_float(data + 20),
                    .y = read_float(data + 24),
                    .z = read_float(data + 28),
                    .yaw = read_float(data + 32),
                    .speed = read_float(data + 36),
                    .ping = data[19] != 0,
                    .pitch = read_angle(data + 40),
                    .roll = read_angle(data + 42),
                    .slide = signed16(data + 44) / 128.f,
                    .flags = data[46],
                    .warp = data[47],
                    .day = read_float(data + 48),
                    .steer = signed16(data + 52) / 32767.f,
                    .spin = read_angle(data + 54),
                    .rig = data[68] & 15,
                    .locks = data[68] >> 4,
                    .kit = data[69],
                    .id = link->host ? guest : link->room.id,
                    .tow_id = get32(data + 80),
                    .tow = data[84],
                    .tow_warp = data[85],
                    .parts = data[86],
                    .brake = data[87],
                    .fuel = get16(data + 88),
                    .cans = get16(data + 90),
                    .can_count = data[111],
                    .pour = data[92],
                    .source = data[93],
                    .transfer = {.state = data[94],
                                 .peer = data[95],
                                 .id = get32(data + 96),
                                 .serial = get32(data + 100),
                                 .ticket = get32(data + 104),
                                 .amount = get16(data + 108),
                                 .warp = data[110]},
                    .trip = {.serial = get16(data + 70),
                             .region = signed16(data + 72),
                             .job = data[74],
                             .stage = data[75],
                             .actor = data[76],
                             .progress = data[77],
                             .awards = data[78],
                             .actions = data[79]}};
    for (int i = 0; i < 4; ++i) {
        pose.spring[i] = (data[56 + i] - 110) / 500.f;
        pose.phase[i] = read_angle(data + 60 + 2 * i);
    }
    if (!sane(&pose) || !within(pose.yaw, pi)) return false;
    if (!(pose.flags & NET_TOW) && (pose.tow || pose.tow_warp || pose.tow_id)) return false;
    if (pose.flags & (NET_FIXED | NET_STAGING)) stop_motion(&pose);

    // Respawns and fast travel should never drag a truck across the map.
    float dx = pose.x - link->shown.x, dy = pose.y - link->shown.y;
    float dz = pose.z - link->shown.z;
    if (!link->visible || link->age > contact_limit || pose.warp != link->shown.warp ||
        pose.rig != link->shown.rig || pose.kit != link->shown.kit ||
        ((pose.flags ^ link->shown.flags) & (NET_STAGING | NET_FIXED)) ||
        dx * dx + dy * dy + dz * dz > 25.0f * 25.0f)
        link->shown = pose;
    // An inverted landing can switch to the equivalent upright Euler
    // representation. Blending those angles would animate an extra roll.
    if (fabsf(wrap(pose.yaw - link->shown.yaw)) > 2.7f) {
        link->shown.yaw = pose.yaw;
        link->shown.pitch = pose.pitch;
        link->shown.roll = pose.roll;
        link->shown.speed = pose.speed;
        link->shown.slide = pose.slide;
    }
    if (link->guest != guest) link->livery = 0;
    link->shown.ping = pose.ping;
    link->shown.flags = pose.flags;
    link->shown.locks = pose.locks;
    link->shown.parts = pose.parts;
    link->shown.brake = pose.brake;
    link->shown.fuel = pose.fuel;
    link->shown.cans = pose.cans;
    link->shown.can_count = pose.can_count;
    link->shown.pour = pose.pour;
    link->shown.source = pose.source;
    link->shown.transfer = pose.transfer;
    link->shown.tow = pose.tow;
    link->shown.tow_id = pose.tow_id;
    link->shown.tow_warp = pose.tow_warp;
    link->shown.trip = pose.trip;
    // Keep the clock exact through midnight and skips after a cabin rest.
    link->shown.day = pose.day;
    link->target = pose;
    if (link->guest && guest != link->guest) link->departed = link->guest;
    link->guest = guest;
    link->received = seq;
    link->received_once = true;
    link->visible = true;
    link->age = 0.0f;
    return true;
}

/* Slots 2..4 have independent sequence spaces. Preserve the original guest
 * bytes when forwarding, including sequence, identity and warp. Otherwise
 * the host could keep a silent guest moving forever by rebroadcasting it. */
enum { CREDIT = NET_PLAYERS * TRAIL_PACKET_SIZE, AGE = CREDIT + NET_PLAYERS - 1, PAY = CREDIT + 8 };

void trail_group_start(TrailGroup *g, TrailRoom room, int self, uint32_t id) {
    memset(g, 0, sizeof *g);
    g->self = self;
    for (int i = 1; i <= NET_PLAYERS; ++i) {
        // A broadcast identifies the host by the room ID. Its guest-specific
        // echo is the original packet at the receiving console's seat.
        trail_start(&g->slot[i], room, i == 1 && self != 1 ? room.id : 0);
    }
    if (self == 1)
        g->slot[1].guest = room.id;
    else
        trail_start(&g->slot[self], room, id);
}

void trail_group_leave(TrailGroup *g, int slot) {
    if (slot < 2 || slot > NET_PLAYERS || slot == g->self) return;
    if (g->slot[slot].guest) {
        trail_guest_left(&g->slot[slot]);
        g->pay[slot] = 0;
        memset(g->latest[slot], 0, TRAIL_PACKET_SIZE);
        g->slot[1].send_in = 0;
    }
}

void trail_group_step(TrailGroup *g, float dt) {
    if (g->style_in > 0) g->style_in -= dt;
    for (int i = 1; i <= NET_PLAYERS; i++) {
        TrailLink *p = &g->slot[i];
        if (p->livery && (p->style_left -= dt) <= 0) p->livery = 0;
        trail_step(p, dt);
    }
}

size_t trail_group_send(TrailGroup *g, uint8_t *data, const NetPose *local, const uint8_t *credits) {
    TrailLink *tx = &g->slot[g->self];
    if (!encode(tx, data, local)) return 0;
    if (g->self != 1) return TRAIL_PACKET_SIZE;
    for (int i = 2; i <= NET_PLAYERS; i++) {
        memcpy(data + (i - 1) * TRAIL_PACKET_SIZE, g->latest[i], TRAIL_PACKET_SIZE);
        data[CREDIT + i - 2] = credits ? credits[i] : 0;
        data[AGE + i - 2] = (uint8_t)fminf(255, ceilf(g->slot[i].age * 100));
        put32(data + PAY + 4 * (i - 2), g->pay[i]);
    }
    data[AGE + 3] = data[AGE + 4] = 0;
    put32(data + TRAIL_FRAME_SIZE - 4, crc32(data, TRAIL_FRAME_SIZE - 4));
    return TRAIL_FRAME_SIZE;
}

/* Optional 40-byte update. A 7.0–7.2 receiver ignores this length.
 * Never advances a pose sequence, extends contact or modifies unlocks.
 * Each entry is the driver's current join ID followed by its finish bits. */
bool trail_style_send(TrailGroup *g, uint8_t *data, uint16_t local) {
    if (g->style_in > 0) return false;
    bool active = local != 0;
    if (g->self == 1)
        for (int i = 2; i <= NET_PLAYERS; i++)
            active |= g->slot[i].livery != 0;
    if (!active && !g->clear_repeats) return false;
    g->clear_repeats = active ? 3 : g->clear_repeats - 1;
    g->style_in = .8f;
    write_header(data, g->slot[1].room);
    for (int i = 1; i <= NET_PLAYERS; i++) {
        uint8_t *entry = data + 12 + 6 * (i - 1);
        put32(entry, g->self == 1 || i == g->self ? g->slot[i].guest : 0);
        put16(entry + 4, i == g->self ? local : g->self == 1 ? g->slot[i].livery : 0);
    }
    put32(data + TRAIL_STYLE_SIZE - 4, crc32(data, TRAIL_STYLE_SIZE - 4));
    return true;
}
static bool style_receive(TrailGroup *g, int source, const uint8_t *data) {
    TrailRoom room = g->slot[1].room;
    if (source < 1 || source > NET_PLAYERS || source == g->self || (g->self != 1 && source != 1) ||
        !valid(data, TRAIL_STYLE_SIZE) || get32(data + 4) != room.seed || get32(data + 8) != room.id)
        return false;
    bool changed = false;
    for (int i = 1; i <= NET_PLAYERS; i++) {
        if (i == g->self || (g->self == 1 && source != i)) continue;
        TrailLink *p = &g->slot[i];
        const uint8_t *entry = data + 12 + 6 * (i - 1);
        uint16_t style = get16(entry + 4);
        if (!p->visible || get32(entry) != p->guest || !valid_rewards(ALL_AWARDS, style)) continue;
        p->livery = style;
        p->style_left = 3.2f;
        changed = true;
    }
    return changed;
}

bool trail_group_receive(TrailGroup *g, int source, const uint8_t *data, size_t size) {
    if (size == TRAIL_STYLE_SIZE) return style_receive(g, source, data);
    TrailLink *host = &g->slot[1];
    if (g->self == 1) {
        if (source < 2 || source > NET_PLAYERS) return false;
        TrailLink *p = &g->slot[source];
        uint8_t flags = p->target.flags, warp = p->target.warp;
        uint8_t transfer = p->target.transfer.state;
        uint32_t prev = p->guest;
        if (!trail_receive(p, data, size)) return false;
        // A replacement can arrive after visibility expires without a
        // sampled leave. Never attach the old driver's payout to its echo.
        if (p->guest != prev) g->pay[source] = 0;
        if (p->guest != prev || p->target.warp != warp || p->target.transfer.state != transfer ||
            ((flags ^ p->target.flags) & (NET_FIXED | NET_TOW | NET_STAGING)))
            host->send_in = 0;
        memcpy(g->latest[source], data, size);
        return true;
    }
    if (source != 1 || size != TRAIL_FRAME_SIZE || !valid(data, size)) return false;
    const uint8_t *echo = data + (g->self - 1) * TRAIL_PACKET_SIZE;
    uint8_t awards = data[CREDIT + g->self - 2];
    if (get32(echo + 12) != g->slot[g->self].guest || data[AGE + g->self - 2] >= 150 || awards > 31)
        return false;
    if (!trail_receive(host, data, TRAIL_PACKET_SIZE)) return false;
    host->shown.trip.awards = host->target.trip.awards = awards;
    host->shown.pay = host->target.pay = get32(data + PAY + 4 * (g->self - 2));
    for (int i = 2; i <= NET_PLAYERS; i++) {
        if (i == g->self) continue;
        TrailLink *p = &g->slot[i];
        const uint8_t *packet = data + (i - 1) * TRAIL_PACKET_SIZE;
        uint32_t id = get32(packet + 12);
        if (p->guest != id) trail_group_leave(g, i);
        if (!id) continue;
        float age = .01f * data[AGE + i - 2];
        // Never reset age for a repeated packet. A newly visible peer
        // after packet loss may already be too stale for contact.
        if (age >= 1.5f) {
            p->visible = false;
            continue;
        }
        if (trail_receive(p, packet, TRAIL_PACKET_SIZE)) p->age = age;
        if (p->age > contact_limit) stale(&p->shown);
    }
    return true;
}
