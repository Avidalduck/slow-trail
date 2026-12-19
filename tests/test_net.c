// cc -std=c11 -Isource tests/test_net.c source/net_protocol.c -lm -o test_net
#include "net_protocol.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static const TrailRoom room = {0xfedcba98u, 0x89abcdefu};
static const uint32_t guest_id = 0x12345678u;
static const NetPose truck = {1234.5f, -3.25f, 256.0f, -1.5f, -20.0f, false, 0.5f, -2.5f};

// Independent reference vectors from little-endian struct.pack and zlib.crc32.
static const uint8_t beacon_v1[] = {0x53, 0x54, 0x52, 0x01, 0x98, 0xba, 0xdc, 0xfe,
                                    0xef, 0xcd, 0xab, 0x89, 0x1a, 0x25, 0xa9, 0x76};
static const uint8_t beacon[] = {0x53, 0x54, 0x52, 0x02, 0x98, 0xba, 0xdc, 0xfe,
                                 0xef, 0xcd, 0xab, 0x89, 0xdf, 0x19, 0x24, 0x4f};
static const uint8_t packet[] = {0x53, 0x54, 0x52, 0x02, 0x98, 0xba, 0xdc, 0xfe, 0xef, 0xcd, 0xab,
                                 0x89, 0x78, 0x56, 0x34, 0x12, 0x00, 0x00, 0x00, 0x00, 0x00, 0x50,
                                 0x9a, 0x44, 0x00, 0x00, 0x50, 0xc0, 0x00, 0x00, 0x80, 0x43, 0x00,
                                 0x00, 0xc0, 0xbf, 0x00, 0x00, 0xa0, 0xc1, 0x5f, 0x14, 0x24, 0x9a,
                                 0x4f, 0x04, 0x57, 0x13};

static void discovery(void) {
    TrailRoom found = {0};
    uint8_t b[TRAIL_BEACON_SIZE];
    assert(!trail_read_beacon(&found, beacon_v1, sizeof beacon_v1));
    trail_beacon(b, room);
    assert(sizeof b == sizeof beacon && !memcmp(b, beacon, sizeof b));
    assert(trail_read_beacon(&found, b, sizeof b));
    assert(found.seed == room.seed && found.id == room.id);
    for (size_t i = 0; i <= sizeof b + 1; ++i)
        if (i != sizeof b) assert(!trail_read_beacon(&found, b, i));
    for (size_t i = 0; i < sizeof b; ++i) {
        b[i] ^= 1;
        assert(!trail_read_beacon(&found, b, sizeof b));
        b[i] ^= 1;
    }
    trail_beacon(b, (TrailRoom){room.seed, 0});
    assert(!trail_read_beacon(&found, b, sizeof b));
    assert(found.seed == room.seed && found.id == room.id);
    trail_beacon(b, (TrailRoom){0, 1});
    assert(trail_read_beacon(&found, b, sizeof b) && found.seed == 0);
}

static void patch_word(uint8_t *dst, uint32_t value) {
    for (unsigned i = 0; i < 4; ++i)
        dst[i] = (uint8_t)(value >> (8 * i));
}

static void validation(void) {
    TrailLink host, guest;
    trail_start(&host, room, 0);
    trail_start(&guest, room, guest_id);
    uint8_t storage[TRAIL_PACKET_SIZE + 1];
    uint8_t *p = storage + 1; // Deliberately misaligned.
    assert(!trail_send(&host, p, &truck));
    assert(trail_send(&guest, p, &truck));
    assert(sizeof packet == TRAIL_PACKET_SIZE && !memcmp(p, packet, sizeof packet));
    assert(!trail_receive(&guest, p, sizeof packet));
    for (size_t n = 0; n <= sizeof packet + 1; ++n)
        if (n != sizeof packet) assert(!trail_receive(&host, p, n));
    for (size_t i = 0; i < sizeof packet; ++i) {
        for (unsigned b = 1; b <= 128; b *= 2) {
            p[i] ^= (uint8_t)b;
            assert(!trail_receive(&host, p, sizeof packet));
            p[i] ^= (uint8_t)b;
        }
    }
    // Internally consistent checksums for invalid versions, roles, flags,
    // NaN, infinity, coordinates beyond the limit, yaw and speed.
    static const uint32_t bad[][3] = {{3, 1, 0xf01eb3edu},
                                      {18, 2, 0x061d4f20u},
                                      {19, 3, 0x26bab21cu},
                                      {20, 0x7fc00000u, 0x6185a194u},
                                      {24, 0xff800000u, 0xd66256e4u},
                                      {28, 0x4b189681u, 0x4546ddf9u},
                                      {32, 0x40800000u, 0xc4a20fa4u},
                                      {36, 0x43490000u, 0xe93aadf7u}};
    for (size_t i = 0; i < sizeof bad / sizeof *bad; ++i) {
        memcpy(p, packet, sizeof packet);
        if (bad[i][0] < 20)
            p[bad[i][0]] = (uint8_t)bad[i][1];
        else
            patch_word(p + bad[i][0], bad[i][1]);
        patch_word(p + 44, bad[i][2]);
        assert(!trail_receive(&host, p, sizeof packet));
    }
    assert(!host.visible && !host.guest);
    host.room.seed++;
    assert(!trail_receive(&host, packet, sizeof packet));
    host.room.seed--;
    host.room.id++;
    assert(!trail_receive(&host, packet, sizeof packet));
    host.room.id--;
    assert(trail_receive(&host, packet, sizeof packet));
    assert(host.shown.x == truck.x && host.shown.speed == truck.speed);
    assert(fabsf(host.shown.pitch - truck.pitch) < 0.00005f);
    assert(fabsf(host.shown.roll - truck.roll) < 0.00005f);
    assert(trail_send(&host, p, &truck));
    assert(trail_receive(&guest, p, sizeof packet));
    assert(!trail_receive(&guest, p, sizeof packet));

    NetPose pose = truck;
    trail_step(&guest, 0.1f);
    pose.y = INFINITY;
    assert(!trail_send(&guest, p, &pose));
    pose.y = NAN;
    assert(!trail_send(&guest, p, &pose));
    pose.y = -1e7f;
    pose.pitch = NAN;
    assert(!trail_send(&guest, p, &pose));
    pose.pitch = truck.pitch;
    pose.roll = INFINITY;
    assert(!trail_send(&guest, p, &pose));
    pose.roll = truck.roll;
    pose.z = 1e7f;
    pose.yaw = -235.0f;
    assert(trail_send(&guest, p, &pose) && trail_receive(&host, p, sizeof packet));
    assert(host.shown.y == -1e7f && host.shown.z == 1e7f && fabsf(host.shown.yaw) <= 3.142f);
}

static void reconnect(void) {
    TrailLink host, guest;
    uint8_t p[TRAIL_PACKET_SIZE], old[TRAIL_PACKET_SIZE], reply[TRAIL_PACKET_SIZE];
    trail_start(&host, room, 0);
    trail_start(&guest, room, guest_id);
    guest.sent = UINT16_MAX;
    assert(trail_send(&guest, old, &truck) && trail_receive(&host, old, sizeof old));
    assert(trail_send(&host, reply, &truck));
    trail_step(&guest, 0.1f);
    assert(trail_send(&guest, p, &truck) && trail_receive(&host, p, sizeof p));
    assert(host.received == 0 && !trail_receive(&host, old, sizeof old));
    trail_step(&host, 1.6f);
    assert(!host.visible && !trail_receive(&host, p, sizeof p));
    trail_step(&guest, 1.6f);
    assert(trail_send(&guest, p, &truck) && trail_receive(&host, p, sizeof p));

    trail_start(&guest, room, guest_id + 1u);
    assert(!trail_receive(&guest, reply, sizeof reply));
    assert(trail_send(&guest, p, &truck) && !trail_receive(&host, p, sizeof p));
    trail_guest_left(&host);
    assert(!host.visible && !trail_receive(&host, old, sizeof old));
    assert(trail_receive(&host, p, sizeof p));
    trail_step(&guest, 5.1f);
    trail_step(&host, 5.1f);
    assert(trail_expired(&guest) && !trail_expired(&host) && !host.visible);
}

static void smoothing(void) {
    TrailLink host, guest;
    NetPose pose = {.yaw = 3.12f, .pitch = -3.12f, .roll = 3.12f};
    uint8_t p[TRAIL_PACKET_SIZE];
    trail_start(&host, room, 0);
    trail_start(&guest, room, guest_id);
    assert(trail_send(&guest, p, &pose) && trail_receive(&host, p, sizeof p));
    pose.yaw = -3.12f;
    pose.pitch = 3.12f;
    pose.roll = -3.12f;
    pose.x = 5.0f;
    trail_step(&guest, 0.1f);
    assert(trail_send(&guest, p, &pose) && trail_receive(&host, p, sizeof p));
    trail_step(&host, 0.04f);
    assert(host.shown.x > 0.0f && host.shown.x < 5.0f && fabsf(host.shown.yaw) > 3.10f);
    assert(host.shown.pitch > 3.13f && host.shown.roll < -3.13f);
    pose.x = 100.0f;
    pose.pitch = pose.roll = 0;
    trail_step(&guest, 0.1f);
    assert(trail_send(&guest, p, &pose) && trail_receive(&host, p, sizeof p));
    assert(host.shown.x == 100.0f && host.shown.pitch == 0 && host.shown.roll == 0);
}

static void tumble(void) {
    TrailLink host, guest;
    uint8_t p[TRAIL_PACKET_SIZE];
    trail_start(&host, room, 0);
    trail_start(&guest, room, guest_id);
    // Several complete rotations in opposite directions. Check the angles
    // modulo a turn so +pi and -pi describe the same inverted truck.
    const float pi = 3.14159265358979323846f;
    for (int i = -256; i <= 256; ++i) {
        NetPose pose = {.pitch = i * pi / 64, .roll = -i * 0.127f};
        trail_step(&guest, 1.0f / 15);
        trail_step(&host, 1.0f / 15);
        assert(trail_send(&guest, p, &pose) && trail_receive(&host, p, sizeof p));
        assert(fabsf(remainderf(host.target.pitch - pose.pitch, 2 * pi)) < 0.000051f);
        assert(fabsf(remainderf(host.target.roll - pose.roll, 2 * pi)) < 0.000051f);
        assert(fabsf(remainderf(host.shown.roll - pose.roll, 2 * pi)) < 0.2f);
    }
}

static void lossy_drive(void) {
    TrailLink host, guest;
    NetPose pose = truck;
    uint8_t p[TRAIL_PACKET_SIZE];
    trail_start(&host, room, 0);
    trail_start(&guest, room, guest_id);
    int sent = 0, replies = 0, pings = 0;
    for (int frame = 0; frame < 3600; ++frame) {
        trail_step(&guest, 1.0f / 60.0f);
        trail_step(&host, 1.0f / 60.0f);
        pose.ping = frame == 249;
        pose.x += 0.15f;
        if (trail_send(&guest, p, &pose) && ++sent % 3 != 0) {
            assert(trail_receive(&host, p, sizeof p));
            if (host.shown.ping) ++pings;
        }
        if (trail_send(&host, p, &truck) && ++replies % 4 != 0)
            assert(trail_receive(&guest, p, sizeof p));
        assert(guest.visible && host.visible && !trail_expired(&guest));
    }
    assert(sent >= 899 && sent <= 901 && replies >= 899 && replies <= 901);
    assert(pings >= 6 && pings <= 10 && !host.shown.ping);
    assert(fabsf(host.shown.x - pose.x) < 2.0f);
}

int main(void) {
    discovery();
    validation();
    reconnect();
    smoothing();
    tumble();
    lossy_drive();
    puts("Local play protocol passed");
    return 0;
}
