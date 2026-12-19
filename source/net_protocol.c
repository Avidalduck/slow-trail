#include "net_protocol.h"

#include <float.h>
#include <math.h>
#include <string.h>

_Static_assert(sizeof(float) == 4 && FLT_MANT_DIG == 24 && FLT_MAX_EXP == 128,
               "Trail snapshots require binary32 floats");

static const float pi = 3.14159265358979323846f;
static const float interval = 1.0f / 15.0f;
static const float contact_limit = .25f;
static const float wheel_radius = .42f;
enum {
    MOTION_FLAGS = NET_TOW | NET_GAS | NET_REVERSE,
    ALL_FLAGS = MOTION_FLAGS | NET_FIXED | NET_STAGING | NET_WRECK | NET_LIGHTS
};

// Little endian wire format, independent of compiler padding and alignment.
// All messages begin with "STR", version, seed and room. Beacons end there
// with a CRC. Snapshots append guest ID, sequence, sender role, ping flag,
// five binary32 values (x, y, z, yaw, speed), pitch and roll, signed lateral
// speed in 1/128 m/s units, flags, warp counter, binary32 day, signed
// steering, wheel phase, four 2 mm spring positions (110 = neutral), CRC.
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

static bool sane(const NetPose *pose) {
    // Allow a little headroom around the physical stops (-205 to +265 mm).
    for (int i = 0; i < 4; ++i)
        if (!within(pose->spring[i], .27f) || pose->spring[i] < -.21f) return false;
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
    out->spin = wrap(out->spin + dt * out->speed / wheel_radius);
    return true;
}

// At 34 m/s a tire turns 5.4 radians between packets. Following the
// shortest arc between samples would make a forward-moving truck reverse
// its wheels. Integrate signed speed and blend only the residual error.
static float spin_step(float shown, const NetPose *target, float age, float dt, float blend) {
    float rate = target->speed / wheel_radius;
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
        stop_motion(p);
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
    for (int i = 0; i < 4; ++i)
        p->spring[i] += (q->spring[i] - p->spring[i]) * a;
    if (!(q->flags & (NET_FIXED | NET_STAGING))) p->spin = spin_step(p->spin, q, link->age, dt, a);
}

bool trail_expired(const TrailLink *link) {
    // The host stays open. A guest can briefly lose sight without rejoining.
    return !link->host && link->age >= 5.0f;
}

bool trail_send(TrailLink *link, uint8_t *dst, const NetPose *local) {
    if (local->ping) link->ping_left = 0.8f;
    if ((link->host && !link->visible) || !sane(local)) return false;
    NetPose pose = *local;
    if (pose.flags & (NET_FIXED | NET_STAGING)) stop_motion(&pose);
    // Transmit state changes immediately, including a release of the winch.
    if (link->send_in > 0.0f && pose.flags == link->sent_flags && pose.warp == link->sent_warp)
        return false;
    link->sent_flags = pose.flags;
    link->sent_warp = pose.warp;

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
    for (int i = 0; i < 4; ++i)
        dst[56 + i] = (uint8_t)(110 + lroundf(pose.spring[i] * 500.f));
    put32(dst + 60, crc32(dst, 60));
    return true;
}

bool trail_receive(TrailLink *link, const uint8_t *data, size_t size) {
    if (size != TRAIL_PACKET_SIZE || !valid(data, size) || get32(data + 4) != link->room.seed ||
        get32(data + 8) != link->room.id || data[18] != !link->host || data[19] > 1)
        return false;

    uint32_t guest = get32(data + 12);
    if (!guest || guest == link->departed) return false;
    if (guest != link->guest && (!link->host || link->visible)) return false;

    uint16_t seq = get16(data + 16);
    if (link->received_once && guest == link->guest) {
        uint16_t ahead = (uint16_t)(seq - link->received);
        if (!ahead || ahead >= 0x8000u) return false;
    }

    NetPose pose = {read_float(data + 20),
                    read_float(data + 24),
                    read_float(data + 28),
                    read_float(data + 32),
                    read_float(data + 36),
                    data[19] != 0,
                    read_angle(data + 40),
                    read_angle(data + 42),
                    signed16(data + 44) / 128.f,
                    data[46],
                    data[47],
                    read_float(data + 48),
                    signed16(data + 52) / 32767.f,
                    read_angle(data + 54),
                    {0}};
    for (int i = 0; i < 4; ++i)
        pose.spring[i] = (data[56 + i] - 110) / 500.f;
    if (!sane(&pose) || !within(pose.yaw, pi)) return false;
    if (pose.flags & (NET_FIXED | NET_STAGING)) stop_motion(&pose);

    // Respawns and fast travel should never drag a truck across the map.
    float dx = pose.x - link->shown.x, dy = pose.y - link->shown.y;
    float dz = pose.z - link->shown.z;
    if (!link->visible || link->age > contact_limit || pose.warp != link->shown.warp ||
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
    link->shown.ping = pose.ping;
    link->shown.flags = pose.flags;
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
