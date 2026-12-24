// Run with make test or make sanitize.
#include "net_protocol.h"
#include "transfer.h"
#include "rig.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static const TrailRoom room = {12345, 101};
static NetPose car[NET_PLAYERS + 1];
static Transfer tx[NET_PLAYERS + 1];
static const NetPose *peers[NET_PLAYERS + 1];

static void reset(void) {
    memset(tx, 0, sizeof tx);
    for (int i = 1; i <= NET_PLAYERS; i++) {
        car[i] = (NetPose){.x = i * 2,
                           .id = 100 + i,
                           .warp = i,
                           .fuel = 1800,
                           .cans = 1200,
                           .can_count = 3,
                           .rig = RIG_COUNT - i,
                           .flags = i & 1 ? NET_FIXED : 0};
        peers[i] = &car[i];
    }
}

static int step(int i) {
    return transfer_step(&tx[i], .05f, &car[i], i, peers).kind;
}

static void offer(int from, int to) {
    assert(transfer_start(&tx[from], &car[from], from, to, peers[to]));
    assert(!transfer_start(&tx[from], &car[from], from, to, peers[to]));
    assert(step(from) == TRANSFER_NONE && car[from].transfer.state == SHARE_OFFER);
}

static void limits(void) {
    reset();
    NetPose a = car[1], b = car[2];
    assert(!transfer_amount(NULL, &b) && !transfer_amount(&a, NULL) && !transfer_amount(&a, &a));
    assert(!transfer_start(tx + 1, &a, 1, 1, &b) && !transfer_start(tx + 1, &a, 1, 5, &b));
    b.x = a.x + SHARE_RANGE;
    assert(transfer_amount(&a, &b) == CAN_MAX);
    b.x += .01f;
    assert(!transfer_amount(&a, &b));
    b.x = a.x;
    b.y = 8;
    assert(!transfer_amount(&a, &b));
    b.y = 0;
    for (int i = 1; i <= 128; i *= 2) {
        if (i == NET_LIGHTS || i == NET_FIXED) continue;
        b.flags = i;
        assert(!transfer_amount(&a, &b) && !transfer_amount(&b, &a));
    }
    b.flags = NET_LIGHTS;
    b.speed = .5f;
    assert(transfer_amount(&a, &b) == CAN_MAX);
    b.slide = .1f;
    assert(!transfer_amount(&a, &b) && !transfer_amount(&b, &a));
    b.slide = 0;
    b.pour = 1;
    assert(!transfer_amount(&a, &b) && !transfer_amount(&b, &a));
    b.pour = 0;
    b.fuel = FUEL_MAX;
    assert(!transfer_amount(&a, &b));
    b.fuel -= 17;
    assert(transfer_amount(&a, &b) == 17);
    a.cans = 6;
    assert(transfer_amount(&a, &b) == 6);
    a.cans = 0;
    assert(!transfer_amount(&a, &b));
}

static void competing(void) {
    reset();
    for (int i = 2; i <= 4; i++)
        offer(i, 1);
    car[1].fuel = FUEL_MAX - 17; // Less room by the time the offer arrives.
    assert(!step(1) && car[1].transfer.state == SHARE_READY && car[1].transfer.peer == 2);
    for (int i = 3; i <= 4; i++)
        assert(step(i) == TRANSFER_CANCELLED && car[i].cans == 1200);
    assert(step(2) == TRANSFER_SENT && car[2].cans == 1183);
    assert(step(1) == TRANSFER_RECEIVED && car[1].fuel == FUEL_MAX);
    assert(!step(2) && !step(1) && !transfer_busy(tx + 1) && !transfer_busy(tx + 2));
}

static void interrupted(void) {
    reset();
    offer(1, 2);
    peers[2] = NULL;
    assert(transfer_step(tx + 1, 3.1f, car + 1, 1, peers).kind == TRANSFER_CANCELLED);
    assert(car[1].cans == 1200);
    reset();
    offer(1, 2);
    car[2].id++; // A new driver took the same seat before accepting.
    assert(!step(2) && !transfer_busy(tx + 2));
    assert(step(1) == TRANSFER_CANCELLED && car[1].cans == 1200);
    reset();
    offer(1, 2);
    assert(!step(2) && car[2].transfer.state == SHARE_READY);
    car[2].warp++; // Regrouped while the offer was pending.
    assert(step(1) == TRANSFER_CANCELLED && car[1].cans == 1200);
    reset();
    offer(1, 2);
    assert(!step(2) && step(1) == TRANSFER_SENT);
    car[2].speed = 2; // Moved while COMMIT was in flight.
    assert(!step(2) && car[2].transfer.state == SHARE_REFUSE);
    assert(step(1) == TRANSFER_RETURNED && car[1].cans == 1200 && car[2].fuel == 1800);
    assert(!step(1) && car[1].cans == 1200);
    reset();
    offer(1, 2);
    assert(!step(2) && step(1) == TRANSFER_SENT);
    car[1].id++; // An old commitment cannot be fulfilled by a replacement.
    assert(!step(2) && !transfer_busy(tx + 2) && car[2].fuel == 1800);
    reset();
    offer(1, 2);
    assert(!step(2) && step(1) == TRANSFER_SENT);
    // The recipient leaves just after the debit. Its replacement can
    // neither claim the fuel nor authorize a refund for the old driver.
    car[2].id++;
    tx[2] = (Transfer){0};
    assert(!step(2) && !transfer_busy(tx + 2) && car[2].fuel == 1800);
    assert(step(1) == TRANSFER_UNCONFIRMED && car[1].cans == 200);
}

static void lost_receipt(void) {
    reset();
    offer(1, 2);
    NetPose request = car[1];
    assert(!step(2));
    peers[2] = NULL;
    assert(!transfer_step(tx + 1, .8f, car + 1, 1, peers).kind);
    peers[2] = &car[2];
    assert(step(1) == TRANSFER_SENT);
    NetPose commitment = car[1];
    assert(step(2) == TRANSFER_RECEIVED);
    peers[2] = NULL; // Every copy of the return receipt was lost.
    for (int i = 0; i < 50; i++)
        assert(!step(1) && !step(2));
    assert(transfer_step(tx + 1, 3, car + 1, 1, peers).kind == TRANSFER_UNCONFIRMED);
    assert(!step(2) && !transfer_busy(tx + 2));
    assert(car[1].cans == 200 && car[2].fuel == 2800);
    // Even if the codec admitted BOTH old packets, the new recipient
    // ticket still prevents a second application of that commitment.
    peers[1] = &request;
    assert(!step(2) && car[2].transfer.state == SHARE_READY);
    assert(car[2].transfer.ticket != commitment.transfer.ticket);
    peers[1] = &commitment;
    assert(!step(2) && car[2].fuel == 2800);
}

typedef struct {
    size_t size;
    uint8_t bytes[TRAIL_FRAME_SIZE];
} Frame;
static TrailGroup group[NET_PLAYERS + 1];

static void relay(int from, int to) {
    // Four 30 Hz game loops. Delay each hop by 133 ms, drop 1 in 5
    // packets, duplicate every delivery and replay an old frame after it.
    enum { DELAY = 4 };
    Frame queued[NET_PLAYERS + 1][DELAY] = {0}, previous[NET_PLAYERS + 1] = {0};
    int sent = 0, received = 0;
    reset();
    car[from].cans = 371;
    for (int i = 1; i <= NET_PLAYERS; i++) {
        trail_group_start(&group[i], room, i, car[i].id);
        group[i].slot[i].sent = UINT16_MAX - 20;
    }
    for (int n = 0; n < 180; n++) {
        const float dt = 1.f / 30;
        for (int i = 1; i <= NET_PLAYERS; i++) {
            trail_group_step(&group[i], dt);
            Frame *f = &queued[i][n % DELAY], *old = &previous[i];
            if (!f->size) continue;
            if ((n + i) % 5) {
                for (int j = 1; j <= NET_PLAYERS; j++) {
                    if (i == j || (i != 1 && j != 1)) continue;
                    bool accepted = trail_group_receive(&group[j], i, f->bytes, f->size);
                    if (!accepted) {
                        // Guests wait for their own join echo.
                        assert(i == 1 && n < 15);
                        continue;
                    }
                    assert(!trail_group_receive(&group[j], i, f->bytes, f->size));
                    if (old->size) assert(!trail_group_receive(&group[j], i, old->bytes, old->size));
                }
                *old = *f;
            }
        }
        for (int i = 1; i <= NET_PLAYERS; i++) {
            NetPose current[NET_PLAYERS + 1];
            for (int j = 1; j <= NET_PLAYERS; j++)
                peers[j] = i != j && trail_contact(&group[i].slot[j], &current[j]) ? &current[j] : NULL;
            if (i == from && n == 32) assert(transfer_start(&tx[i], &car[i], i, to, peers[to]));
            TransferEvent e = transfer_step(&tx[i], dt, &car[i], i, peers);
            if (e.kind == TRANSFER_SENT) {
                assert(i == from && e.peer == to && e.amount == 371);
                ++sent;
            } else if (e.kind == TRANSFER_RECEIVED) {
                assert(i == to && e.peer == from && e.amount == 371);
                ++received;
            } else
                assert(!e.kind);
            if (e.kind) {
                car[i].pour = 180;
                car[i].source = from;
            }
            Frame *f = &queued[i][n % DELAY];
            f->size = trail_group_send(&group[i], f->bytes, &car[i], NULL);
        }
    }
    assert(sent == 1 && received == 1 && car[from].cans == 0 && car[to].fuel == 2171);
    for (int i = 1; i <= NET_PLAYERS; i++) {
        assert(!transfer_busy(&tx[i]));
        if (i == to) continue;
        NetPose *visible = &group[i].slot[to].shown;
        assert(visible->pour == 180 && visible->source == from && visible->fuel == 2171);
        assert(visible->rig == car[to].rig && visible->cans == 1200 && visible->can_count == 3);
    }
}

static void animation(void) {
    reset();
    TrailLink guest, host;
    trail_start(&guest, room, car[2].id);
    trail_start(&host, room, 0);
    uint8_t bytes[TRAIL_PACKET_SIZE];
    NetPose pose = car[2];
    pose.cans = 0; // All three cans remain fitted.
    for (int source = 0; source <= PUMP_CANS; source++) {
        pose.source = source;
        pose.pour = 120;
        assert(trail_send(&guest, bytes, &pose) && trail_receive(&host, bytes, sizeof bytes));
        assert(host.shown.pour == 120 && host.shown.source == source);
        assert(host.shown.can_count == 3 && !host.shown.cans);
        trail_step(&host, .26f);
        assert(host.visible && !host.shown.pour && !host.shown.source);
        pose.pour = 0;
        assert(trail_send(&guest, bytes, &pose) && trail_receive(&host, bytes, sizeof bytes));
        assert(!host.target.pour && !host.target.source);
    }
    trail_step(&guest, .1f);
    pose.can_count = CAN_COUNT + 1;
    assert(!trail_send(&guest, bytes, &pose));
    pose.can_count = 0;
    pose.cans = CAN_MAX + 1;
    assert(trail_send(&guest, bytes, &pose) && trail_receive(&host, bytes, sizeof bytes));
    assert(host.shown.can_count == 2 && host.shown.cans == CAN_MAX + 1);
}

static void payouts(void) {
    // Cumulative totals in the group frame belong to its echoed occupants.
    reset();
    uint8_t bytes[TRAIL_FRAME_SIZE];
    TrailGroup *host = group + 1;
    trail_group_start(host, room, 1, room.id);
    for (int i = 2; i <= 4; i++) {
        trail_group_start(&group[i], room, i, car[i].id);
        size_t size = trail_group_send(&group[i], bytes, &car[i], NULL);
        assert(trail_group_receive(host, i, bytes, size));
        host->pay[i] = 100000U * i;
    }
    size_t size = trail_group_send(host, bytes, &car[1], NULL);
    for (int i = 2; i <= 4; i++) {
        assert(trail_group_receive(&group[i], 1, bytes, size));
        assert(group[i].slot[1].target.pay == 100000U * i);
    }
    trail_group_leave(host, 2);
    assert(!host->pay[2] && host->pay[4]);
    trail_group_step(host, 1.6f); // Missed leave; P4 replaced while invisible.
    car[4].id++;
    trail_group_start(&group[4], room, 4, car[4].id);
    assert(!trail_group_receive(&group[4], 1, bytes, size));
    size = trail_group_send(&group[4], bytes, &car[4], NULL);
    assert(trail_group_receive(host, 4, bytes, size));
    size = trail_group_send(host, bytes, &car[1], NULL);
    assert(trail_group_receive(&group[4], 1, bytes, size));
    assert(!group[4].slot[1].target.pay && host->pay[3] == 300000);
}

int main(void) {
    limits();
    competing();
    interrupted();
    lost_receipt();
    animation();
    for (int i = 1; i <= NET_PLAYERS; ++i)
        for (int j = 1; j <= NET_PLAYERS; ++j)
            if (i != j) relay(i, j);
    payouts();
    puts("Fuel sharing: all 12 directions, delays, lost receipts, replays, competing cans and slot "
         "reuse passed");
}
