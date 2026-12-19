// cc -std=c11 -Isource tests/test_net.c source/net_protocol.c -lm -o test_net
#include "net_protocol.h"
#include "save.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

static const TrailRoom room = {0xfedcba98u, 0x89abcdefu};
static const uint32_t guest_id = 0x12345678u;
static const NetPose truck = {1234.5f, -3.25f, 256.0f, -1.5f,    -20.0f,
                              false,   0.5f,   -2.5f,  -12.875f, NET_TOW | NET_REVERSE,
                              255,     .875f,  -.75f,  1.25f,    {-.204f, .002f, .088f, .264f}};

// Independent reference vectors from little-endian struct.pack and zlib.crc32.
static const uint8_t beacon_v1[] = {0x53, 0x54, 0x52, 0x01, 0x98, 0xba, 0xdc, 0xfe,
                                    0xef, 0xcd, 0xab, 0x89, 0x1a, 0x25, 0xa9, 0x76};
static const uint8_t beacon_v2[] = {0x53, 0x54, 0x52, 0x02, 0x98, 0xba, 0xdc, 0xfe,
                                    0xef, 0xcd, 0xab, 0x89, 0xdf, 0x19, 0x24, 0x4f};
static const uint8_t beacon[] = {0x53, 0x54, 0x52, 0x03, 0x98, 0xba, 0xdc, 0xfe,
                                 0xef, 0xcd, 0xab, 0x89, 0x9c, 0x0d, 0x5f, 0x58};
static const uint8_t packet[] = {
    0x53, 0x54, 0x52, 0x03, 0x98, 0xba, 0xdc, 0xfe, 0xef, 0xcd, 0xab, 0x89, 0x78, 0x56, 0x34, 0x12,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x50, 0x9a, 0x44, 0x00, 0x00, 0x50, 0xc0, 0x00, 0x00, 0x80, 0x43,
    0x00, 0x00, 0xc0, 0xbf, 0x00, 0x00, 0xa0, 0xc1, 0x5f, 0x14, 0x24, 0x9a, 0x90, 0xf9, 0x21, 0xff,
    0x00, 0x00, 0x60, 0x3f, 0x01, 0xa0, 0xee, 0x32, 0x08, 0x6f, 0x9a, 0xf2, 0x04, 0x21, 0xe7, 0x7e,
};

static void discovery(void) {
    TrailRoom found = {0};
    uint8_t b[TRAIL_BEACON_SIZE];
    assert(!trail_read_beacon(&found, beacon_v1, sizeof beacon_v1));
    assert(!trail_read_beacon(&found, beacon_v2, sizeof beacon_v2));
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
    // NaN, infinity, coordinates, attitude, speeds, clock, steering and suspension.
    static const uint32_t bad[][3] = {
        {3, 0x1u, 0x4fb285ccu},         {3, 0x2u, 0x664df360u},         {18, 0x2u, 0xe7e52e99u},
        {19, 0x3u, 0x9dae96a6u},        {20, 0x7fc00000u, 0xdae3769au}, {24, 0xff800000u, 0x665ce4e5u},
        {28, 0x4b189681u, 0x642dd6a7u}, {32, 0x40800000u, 0xa658eac0u}, {36, 0x43490000u, 0x0bc70fd1u},
        {44, 0x7000u, 0xfcc815bau},     {46, 0x80u, 0xadff5748u},       {46, 0x30u, 0x855afc1eu},
        {48, 0x7fc00000u, 0x092d28d2u}, {48, 0x3f800000u, 0x49052c75u}, {48, 0xbe800000u, 0x382b3879u},
        {52, 0x8000u, 0x7df01806u},     {56, 0x4u, 0x34319ebcu},        {57, 0xf6u, 0x8c25a27bu},
        {58, 0x0u, 0xf5494394u},        {59, 0xffu, 0x00565db9u},
    };
    for (size_t i = 0; i < sizeof bad / sizeof *bad; ++i) {
        memcpy(p, packet, sizeof packet);
        unsigned pos = bad[i][0];
        if (pos < 20 || pos == 46 || pos >= 56)
            p[pos] = (uint8_t)bad[i][1];
        else if (pos == 44 || pos == 52) {
            p[pos] = (uint8_t)bad[i][1];
            p[pos + 1] = (uint8_t)(bad[i][1] >> 8);
        } else
            patch_word(p + pos, bad[i][1]);
        patch_word(p + sizeof packet - 4, bad[i][2]);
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
    assert(host.shown.day == truck.day && host.target.day == truck.day);
    assert(host.shown.slide == truck.slide && host.shown.flags == truck.flags && host.shown.warp == 255);
    assert(fabsf(host.shown.pitch - truck.pitch) < 0.00005f);
    assert(fabsf(host.shown.roll - truck.roll) < 0.00005f);
    assert(fabsf(host.shown.steer - truck.steer) < .000016f);
    assert(fabsf(host.shown.spin - truck.spin) < .00005f);
    for (int i = 0; i < 4; ++i)
        assert(fabsf(host.shown.spring[i] - truck.spring[i]) < .00101f);
    assert(trail_send(&host, p, &truck));
    assert(trail_receive(&guest, p, sizeof packet));
    assert(!trail_receive(&guest, p, sizeof packet));

    NetPose pose = truck;
    trail_step(&guest, 0.1f);
    pose.steer = NAN;
    assert(!trail_send(&guest, p, &pose));
    pose.steer = 1.0001f;
    assert(!trail_send(&guest, p, &pose));
    pose.steer = -1.0001f;
    assert(!trail_send(&guest, p, &pose));
    pose.steer = truck.steer;
    pose.spin = -INFINITY;
    assert(!trail_send(&guest, p, &pose));
    pose.spin = NAN;
    assert(!trail_send(&guest, p, &pose));
    pose.spin = truck.spin;
    for (int i = 0; i < 4; ++i) {
        pose.spring[i] = NAN;
        assert(!trail_send(&guest, p, &pose));
        pose.spring[i] = -.211f;
        assert(!trail_send(&guest, p, &pose));
        pose.spring[i] = .271f;
        assert(!trail_send(&guest, p, &pose));
        pose.spring[i] = truck.spring[i];
    }
    pose.day = NAN;
    assert(!trail_send(&guest, p, &pose));
    pose.day = 1;
    assert(!trail_send(&guest, p, &pose));
    pose.day = -.1f;
    assert(!trail_send(&guest, p, &pose));
    pose.day = truck.day;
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
    pose.slide = -INFINITY;
    assert(!trail_send(&guest, p, &pose));
    pose.slide = 200.1f;
    assert(!trail_send(&guest, p, &pose));
    pose.slide = truck.slide;
    pose.flags = 128;
    assert(!trail_send(&guest, p, &pose));
    pose.flags = NET_GAS | NET_REVERSE;
    assert(!trail_send(&guest, p, &pose));
    pose.flags = 0;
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

static void wheels(int hz, int direction) {
    const float tau = 6.283185307f, dt = 1.f / hz;
    NetPose pose = {.speed = 34.f * direction,
                    .spin = 3.1f * direction,
                    .steer = -1,
                    .spring = {-.205f, .265f, .01f, -.08f}};
    TrailLink host, guest;
    uint8_t p[TRAIL_PACKET_SIZE];
    trail_start(&host, room, 0);
    trail_start(&guest, room, guest_id);
    assert(trail_send(&guest, p, &pose) && trail_receive(&host, p, sizeof p));
    assert(host.shown.steer == -1);
    const float stride = pose.speed * dt / .42f;
    int sent = 0;
    for (int i = 1; i <= 3 * hz; ++i) {
        float before = host.shown.spin;
        trail_step(&guest, dt);
        trail_step(&host, dt);
        pose.spin = fmodf(pose.spin + stride, tau);
        // Introduce two abrupt phase errors while moving at top speed.
        if (i == hz || i == 2 * hz) {
            pose.spin = fmodf(pose.spin + (i == hz ? 2 : -2) * direction, tau);
            pose.steer = -pose.steer;
            for (int j = 0; j < 4; ++j)
                pose.spring[j] = .06f - pose.spring[j];
        }
        if (trail_send(&guest, p, &pose) && ++sent % 4 != 0) {
            assert(trail_receive(&host, p, sizeof p));
            assert(fabsf(remainderf(host.target.spin - pose.spin, tau)) < .000051f);
            for (int j = 0; j < 4; ++j)
                assert(fabsf(host.target.spring[j] - pose.spring[j]) <= .00101f);
        }
        float delta = remainderf(host.shown.spin - before, tau);
        float error = fabsf(remainderf(host.shown.spin - pose.spin, tau));
        assert(fabsf(host.shown.spin) <= tau * .5f);
        if (hz >= 30) assert(delta * direction > 0);
        if (i < hz) assert(fabsf(remainderf(delta - stride, tau)) < .0001f);
        // The pose eases into each correction without snapping on receive.
        if (i == hz || i == 2 * hz) assert(error > 1.9f);
        if (i == hz + 2) {
            assert(host.shown.steer > -1 && host.shown.steer < 1);
            assert(host.shown.spring[0] > -.205f && host.shown.spring[0] < .265f);
        }
        if (i % hz > hz * .75f) {
            assert(error < .001f && fabsf(host.shown.steer - pose.steer) < .001f);
            for (int j = 0; j < 4; ++j)
                assert(fabsf(host.shown.spring[j] - pose.spring[j]) < .0011f);
        }
    }
    assert(sent >= 44 && sent <= 45);
    pose.flags = NET_FIXED;
    assert(trail_send(&guest, p, &pose) && trail_receive(&host, p, sizeof p));
    float parked = host.shown.spin;
    trail_step(&host, .2f);
    assert(host.shown.spin == parked && host.shown.speed == 0);
    pose.flags = 0;
    pose.spin = 0;
    assert(trail_send(&guest, p, &pose) && trail_receive(&host, p, sizeof p));
    trail_step(&guest, .27f);
    trail_step(&host, .24f);
    float last = host.shown.spin;
    trail_step(&host, .03f);
    assert(last != 0 && host.shown.spin == last && host.shown.speed == 0);
    pose.spin = 1;
    assert(trail_send(&guest, p, &pose) && trail_receive(&host, p, sizeof p));
    assert(fabsf(host.shown.spin - 1) < .00005f);
    pose.warp++;
    pose.spin = -2;
    pose.steer = 0;
    pose.spring[0] = 0;
    assert(trail_send(&guest, p, &pose) && trail_receive(&host, p, sizeof p));
    assert(fabsf(host.shown.spin + 2) < .00005f && !host.shown.steer && !host.shown.spring[0]);
}

static void daylight(void) {
    TrailLink host, guest;
    NetPose sun = {0}, contact;
    uint8_t p[TRAIL_PACKET_SIZE], stale[TRAIL_PACKET_SIZE];
    trail_start(&host, room, 0);
    trail_start(&guest, room, guest_id);
    assert(trail_send(&guest, p, &truck) && trail_receive(&host, p, sizeof p));
    // Host wraps through midnight, rests at a cabin, then pauses.
    const float days[] = {.999f, .99999994f, 0, .001f, .251f, .501f, .501f};
    for (size_t i = 0; i < sizeof days / sizeof *days; ++i) {
        sun.day = days[i];
        if (i == 5) sun.flags = NET_FIXED;
        trail_step(&host, 1.f / 15);
        assert(trail_send(&host, p, &sun) && trail_receive(&guest, p, sizeof p));
        assert(guest.shown.day == sun.day && guest.target.day == sun.day);
        if (i) assert(!trail_receive(&guest, stale, sizeof stale));
        memcpy(stale, p, sizeof p);
        trail_step(&guest, 1.f / 15);
        assert(trail_contact(&guest, &contact) && contact.day == sun.day);
        assert(guest.shown.day == sun.day && host.shown.day == truck.day);
    }
}

/* A guest can be parked in the camera roll for an entire drive. Simulate
 * the host advancing time, pausing and resting while the guest stays
 * fixed, including a lost clock update and a guest with a different save. */
static void shared_sky(void) {
    TrailLink host, guest;
    trail_start(&host, room, 0);
    trail_start(&guest, room, guest_id);
    NetPose driver = {.day = .98f}, viewer = {.day = .3f, .flags = NET_FIXED};
    uint8_t p[TRAIL_PACKET_SIZE];
    double clock = driver.day;
    int sent = 0, wraps = 0, missed_skip = 0;
    float dt = 1.f / 30;
    for (int frame = 0; frame < (DAY_SECONDS + 30) * 30; frame++) {
        trail_step(&host, dt);
        trail_step(&guest, dt);
        if (trail_send(&guest, p, &viewer)) assert(trail_receive(&host, p, sizeof p));
        driver.flags = frame >= 1200 && frame < 1650 ? NET_FIXED : 0;
        double old = clock;
        if (!driver.flags) clock = advance_day(clock, dt);
        if (clock < old) wraps++;
        if (frame == 2000) clock = fmod(clock + .25, 1);
        driver.day = (float)clock;
        if (driver.day >= 1) driver.day = 0;
        if (trail_send(&host, p, &driver)) {
            if ((frame >= 2000 && !missed_skip) || ++sent % 5 == 0) {
                if (frame >= 2000) missed_skip = 1;
            } else {
                assert(trail_receive(&guest, p, sizeof p));
                assert(guest.shown.day == driver.day);
            }
        }
        assert(guest.visible && host.visible && !trail_expired(&guest));
        viewer.day = guest.shown.day;
        if (frame < 2000 || frame > 2007)
            assert(fabs(remainder(clock - viewer.day, 1)) < .2 / DAY_SECONDS);
    }
    assert(wraps == 2 && missed_skip);
}

static void contacts(void) {
    TrailLink host, guest;
    NetPose pose = {.speed = 14.f, .slide = -3.f, .warp = 255, .flags = NET_STAGING};
    NetPose contact;
    uint8_t p[TRAIL_PACKET_SIZE], last[TRAIL_PACKET_SIZE];
    trail_start(&host, room, 0);
    trail_start(&guest, room, guest_id);
    assert(!trail_contact(&host, &contact));
    assert(trail_send(&guest, p, &pose) && trail_receive(&host, p, sizeof p));
    // A guest can hear the host before its own pose is eligible for contact.
    assert(!trail_contact(&host, &contact));
    assert(trail_send(&host, p, &truck) && trail_receive(&guest, p, sizeof p));
    assert(trail_contact(&guest, &contact));
    pose.x = 8;
    pose.flags = NET_GAS;
    assert(trail_send(&guest, p, &pose) && trail_receive(&host, p, sizeof p));
    assert(host.shown.x == 8 && host.shown.flags == NET_GAS);
    assert(!trail_send(&guest, p, &pose));
    trail_step(&host, .05f);
    assert(trail_contact(&host, &contact));
    assert(fabsf(contact.x - 7.85f) < 1e-5f && fabsf(contact.z - .7f) < 1e-5f);
    pose.flags = NET_TOW;
    pose.z = 1.f;
    assert(trail_send(&guest, last, &pose) && trail_receive(&host, last, sizeof last));
    assert(host.shown.flags == NET_TOW && host.shown.z < 1);
    assert(trail_contact(&host, &contact) && contact.z == 1.f && contact.flags == NET_TOW);
    // Both edges must be immediate even with no elapsed time between packets.
    pose.flags = NET_WRECK;
    assert(trail_send(&guest, p, &pose) && trail_receive(&host, p, sizeof p));
    assert(!trail_receive(&host, last, sizeof last) && host.shown.flags == NET_WRECK);
    pose.flags = NET_WRECK | NET_LIGHTS;
    assert(trail_send(&guest, p, &pose) && trail_receive(&host, p, sizeof p));
    assert(host.shown.flags == pose.flags && trail_contact(&host, &contact));
    assert(contact.flags == pose.flags);
    pose.flags = NET_FIXED | NET_TOW | NET_GAS | NET_LIGHTS;
    assert(trail_send(&guest, p, &pose) && trail_receive(&host, p, sizeof p));
    trail_step(&host, .05f);
    assert(trail_contact(&host, &contact) && contact.flags == (NET_FIXED | NET_LIGHTS));
    assert(contact.speed == 0 && contact.slide == 0 && contact.x == pose.x && contact.z == pose.z);
    pose.flags = NET_TOW | NET_REVERSE;
    pose.yaw = 1.570796327f;
    pose.speed = -10;
    assert(trail_send(&guest, p, &pose) && trail_receive(&host, p, sizeof p));
    trail_step(&host, .15f);
    assert(trail_contact(&host, &contact) && !(contact.flags & NET_LIGHTS));
    assert(fabsf(contact.x - 7) < 1e-5f && fabsf(contact.z - 1.3f) < 1e-5f);
    // Visible briefly during packet loss, but no towing or physical response.
    trail_step(&host, .11f);
    assert(!trail_contact(&host, &contact) && host.visible && host.shown.flags == 0);
    pose.flags = 0;
    pose.x += 4;
    assert(trail_send(&guest, p, &pose) && trail_receive(&host, p, sizeof p));
    assert(host.shown.x == pose.x && trail_contact(&host, &contact));
    pose.x += 1;
    pose.warp++;
    assert(trail_send(&guest, p, &pose) && trail_receive(&host, p, sizeof p));
    assert(host.shown.x == pose.x && host.shown.warp == 0);
    // A reverse landing changes Euler representations across one update.
    pose.yaw = -pose.yaw;
    pose.pitch = pose.roll = 3.1f;
    pose.speed = 10;
    trail_step(&guest, .1f);
    assert(trail_send(&guest, p, &pose) && trail_receive(&host, p, sizeof p));
    assert(host.shown.yaw == pose.yaw && host.shown.speed == 10);
    assert(host.shown.roll > 3 && host.shown.pitch > 3);
    trail_guest_left(&host);
    assert(!trail_contact(&host, &contact));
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
    for (int hz = 15; hz <= 60; hz *= 2) {
        wheels(hz, 1);
        wheels(hz, -1);
    }
    contacts();
    daylight();
    shared_sky();
    lossy_drive();
    puts("Local play protocol passed");
    return 0;
}
