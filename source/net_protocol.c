#include "net_protocol.h"

#include <float.h>
#include <math.h>
#include <string.h>

_Static_assert(sizeof(float) == 4 && FLT_MANT_DIG == 24 && FLT_MAX_EXP == 128,
               "Trail snapshots require binary32 floats");

static const float pi = 3.14159265358979323846f;
static const float interval = 1.0f / 15.0f;

// Little endian wire format, independent of compiler padding and alignment.
// All messages begin with "STR", version, seed and room. Beacons end there
// with a CRC. Snapshots append guest ID, sequence, sender role, ping flag,
// five binary32 values (x, y, z, yaw, speed), pitch and roll, then a CRC.
static void put16(uint8_t *dst, uint16_t value) {
    dst[0] = (uint8_t)value;
    dst[1] = (uint8_t)(value >> 8);
}

static uint16_t get16(const uint8_t *src) {
    return (uint16_t)(src[0] | (src[1] << 8));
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
    int value = get16(src);
    if (value >= 32768) value -= 65536;
    return value * (pi / 32768.0f);
}

static float blend_angle(float from, float to, float a) {
    return wrap(from + wrap(to - from) * a);
}

static bool within(float v, float limit) {
    // Check binary magnitude so NaN and infinity also fail on fast-math builds.
    return (bits(v) & UINT32_C(0x7fffffff)) <= bits(limit);
}

static bool sane(const NetPose *pose) {
    return within(pose->x, 1e7f) && within(pose->y, 1e7f) && within(pose->z, 1e7f) &&
           within(pose->yaw, 1e7f) && within(pose->speed, 200.0f) &&
           within(pose->pitch, 1e7f) && within(pose->roll, 1e7f);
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
    float a = 1.0f - expf(-18.0f * dt);
    p->x += (q->x - p->x) * a;
    p->y += (q->y - p->y) * a;
    p->z += (q->z - p->z) * a;
    p->yaw = blend_angle(p->yaw, q->yaw, a);
    p->pitch = blend_angle(p->pitch, q->pitch, a);
    p->roll = blend_angle(p->roll, q->roll, a);
    p->speed += (q->speed - p->speed) * a;
}

bool trail_expired(const TrailLink *link) {
    // The host stays open. A guest can briefly lose sight without rejoining.
    return !link->host && link->age >= 5.0f;
}

bool trail_send(TrailLink *link, uint8_t *dst, const NetPose *local) {
    if (local->ping) link->ping_left = 0.8f;
    if (link->send_in > 0.0f || (link->host && !link->visible) || !sane(local)) return false;

    link->send_in += interval;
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
    put32(dst + 36, bits(local->speed));
    put16(dst + 40, pack_angle(local->pitch));
    put16(dst + 42, pack_angle(local->roll));
    put32(dst + 44, crc32(dst, 44));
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

    NetPose pose = {read_float(data + 20), read_float(data + 24), read_float(data + 28),
                    read_float(data + 32), read_float(data + 36), data[19] != 0,
                    read_angle(data + 40), read_angle(data + 42)};
    if (!sane(&pose) || !within(pose.yaw, pi)) return false;

    // Respawns and fast travel should never drag a truck across the map.
    float dx = pose.x - link->shown.x, dy = pose.y - link->shown.y;
    float dz = pose.z - link->shown.z;
    if (!link->visible || dx * dx + dy * dy + dz * dz > 25.0f * 25.0f) link->shown = pose;
    link->shown.ping = pose.ping;
    link->target = pose;
    if (link->guest && guest != link->guest) link->departed = link->guest;
    link->guest = guest;
    link->received = seq;
    link->received_once = true;
    link->visible = true;
    link->age = 0.0f;
    return true;
}
