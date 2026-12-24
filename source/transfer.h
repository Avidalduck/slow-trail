#pragma once

#include "net.h"

enum { FUEL_MAX = 4000, CAN_MAX = 1000, CAN_COUNT = 3, SHARE_RANGE = 8 };
// NetPose.source: zero for your own can, 1..4 for a donor, or a pump.
enum { PUMP_SOURCE = 5, PUMP_CANS = 6 };

typedef struct {
    NetTransfer pending;
    uint32_t next;
    uint8_t warp;
    float elapsed;
} Transfer;

enum {
    TRANSFER_NONE,
    TRANSFER_SENT,        // Can debited. Repeat the commitment until acknowledged.
    TRANSFER_RECEIVED,    // Tank credited.
    TRANSFER_CANCELLED,   // Offer ended before any fuel changed hands.
    TRANSFER_UNCONFIRMED, // A receipt may have been lost. Never refund on silence.
    TRANSFER_RETURNED     // Recipient explicitly refused this commitment. Can restored.
};
typedef struct {
    int kind, peer, amount;
} TransferEvent;

// Keep one zero-initialized instance for the entire join, including pauses
// and respawns. Block other fuel actions while a transaction is pending.
bool transfer_busy(const Transfer *t);
int transfer_amount(const NetPose *from, const NetPose *to);
bool transfer_start(Transfer *t, const NetPose *local, int self, int peer, const NetPose *other);

// Call before net_tick, using fresh contact poses (not interpolated trucks).
// Copy local->fuel and local->cans back on SENT, RECEIVED and RETURNED.
TransferEvent transfer_step(Transfer *t, float dt, NetPose *local, int self,
                            const NetPose *contact[NET_PLAYERS + 1]);
