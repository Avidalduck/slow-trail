#include "transfer.h"
#include <math.h>
#include <stddef.h>

// Repeat each phase in ordinary poses, including across short gaps in
// contact. Every grant needs both a fresh offer and a fresh reservation.
// A replayed offer gets a different ticket, so its old commitment fails.
static const float offer_limit = 3.f, reply_limit = 5.f;

bool transfer_busy(const Transfer *t) {
    return t->pending.state != SHARE_IDLE;
}

static bool parked(const NetPose *p) {
    return !(p->flags & (NET_TOW | NET_STAGING | NET_WRECK | NET_GAS | NET_REVERSE | NET_UNGROUNDED)) &&
           p->speed * p->speed + p->slide * p->slide <= .25f;
}

static bool together(const NetPose *a, const NetPose *b) {
    float x = a->x - b->x, y = a->y - b->y, z = a->z - b->z;
    // Two trucks may be directly above one another on a bridge.
    return parked(a) && parked(b) && fabsf(y) <= 3.f &&
           x * x + y * y + z * z <= SHARE_RANGE * SHARE_RANGE;
}

int transfer_amount(const NetPose *from, const NetPose *to) {
    if (!from || !to || from == to || from->pour || to->pour || !together(from, to) ||
        from->cans > CAN_MAX * CAN_COUNT || to->fuel >= FUEL_MAX)
        return 0;
    int amount = from->cans < CAN_MAX ? from->cans : CAN_MAX;
    return amount < FUEL_MAX - to->fuel ? amount : FUEL_MAX - to->fuel;
}

bool transfer_start(Transfer *t, const NetPose *local, int self, int peer, const NetPose *other) {
    int amount = transfer_amount(local, other);
    if (!amount || transfer_busy(t) || t->next == UINT32_MAX || self < 1 || self > NET_PLAYERS ||
        peer < 1 || peer > NET_PLAYERS || self == peer || !local->id || !other->id ||
        other->transfer.state != SHARE_IDLE)
        return false;
    t->pending = (NetTransfer){.state = SHARE_OFFER,
                               .serial = ++t->next,
                               .amount = amount,
                               .peer = peer,
                               .id = other->id,
                               .warp = other->warp};
    t->warp = local->warp;
    t->elapsed = 0;
    return true;
}

static void reserve(Transfer *t, const NetPose *local, int self, const NetPose *contact[]) {
    // One seat can accept at most one offer. Resolve simultaneous arrivals
    // in slot order and never reserve more space than is currently free.
    if (t->next == UINT32_MAX) return;
    for (int peer = 1; peer <= NET_PLAYERS; ++peer) {
        const NetPose *from = contact[peer];
        if (peer == self || !from || !from->id) continue;
        const NetTransfer *r = &from->transfer;
        if (r->state != SHARE_OFFER || r->peer != self || r->id != local->id || r->warp != local->warp ||
            !r->serial || r->ticket || !r->amount || r->amount > CAN_MAX || r->amount > from->cans)
            continue;
        int room = transfer_amount(from, local);
        if (!room) continue;
        t->pending = (NetTransfer){.state = SHARE_READY,
                                   .serial = r->serial,
                                   .ticket = ++t->next,
                                   .amount = room < r->amount ? room : r->amount,
                                   .peer = peer,
                                   .id = from->id,
                                   .warp = from->warp};
        t->warp = local->warp;
        t->elapsed = 0;
        break;
    }
}

static TransferEvent finish(Transfer *t, int kind) {
    TransferEvent event = {0};
    if (kind) event = (TransferEvent){kind, t->pending.peer, t->pending.amount};
    t->pending = (NetTransfer){0};
    return event;
}

static TransferEvent advance(Transfer *t, NetPose *local, int self, const NetPose *other) {
    NetTransfer *p = &t->pending;
    const NetTransfer *r = other ? &other->transfer : NULL;
    bool replaced = other && other->id != p->id;
    bool match = r && !replaced && r->peer == self && r->id == local->id && r->serial == p->serial;
    bool exact = match && r->ticket == p->ticket && r->amount == p->amount;
    bool moved = local->warp != t->warp || (other && other->warp != p->warp);
    switch (p->state) {
    case SHARE_OFFER:
        if (replaced || moved || t->elapsed >= offer_limit || !parked(local) || local->pour ||
            !local->cans || (other && !transfer_amount(local, other)))
            return finish(t, TRANSFER_CANCELLED);
        if (!r || r->state == SHARE_IDLE) break;
        if (!match || r->state != SHARE_READY || r->warp != t->warp || !r->ticket || !r->amount ||
            r->amount > p->amount || r->amount > transfer_amount(local, other))
            return finish(t, TRANSFER_CANCELLED);
        // Debit before publishing COMMIT. Every retry contains exactly the
        // same volume, even if the donor's can is now completely empty.
        local->cans -= r->amount;
        p->state = SHARE_COMMIT;
        p->ticket = r->ticket;
        p->amount = r->amount;
        t->elapsed = 0;
        return (TransferEvent){TRANSFER_SENT, p->peer, p->amount};

    case SHARE_READY:
        if (r && !match) return finish(t, TRANSFER_NONE);
        if (moved || t->elapsed >= reply_limit || local->pour || !parked(local) ||
            local->fuel > FUEL_MAX - p->amount || (other && !together(other, local))) {
            p->state = SHARE_REFUSE;
            t->elapsed = 0;
        } else if (exact && r->state == SHARE_COMMIT && r->warp == t->warp) {
            // Leave READY before acknowledging. Repeated commitments can
            // get another receipt but cannot credit the tank again.
            local->fuel += p->amount;
            p->state = SHARE_RECEIPT;
            t->elapsed = 0;
            return (TransferEvent){TRANSFER_RECEIVED, p->peer, p->amount};
        }
        break;

    case SHARE_COMMIT:
        if (exact && r->state == SHARE_RECEIPT) return finish(t, TRANSFER_NONE);
        if (exact && r->state == SHARE_REFUSE && local->cans <= CAN_COUNT * CAN_MAX - p->amount) {
            local->cans += p->amount;
            return finish(t, TRANSFER_RETURNED);
        }
        // Losing a receipt is indistinguishable from losing the commitment.
        // Only an explicit refusal of this exact ticket permits a refund.
        if (replaced || t->elapsed >= reply_limit) return finish(t, TRANSFER_UNCONFIRMED);
        break;

    case SHARE_RECEIPT:
    case SHARE_REFUSE:
        if ((other && !match) || t->elapsed >= reply_limit) return finish(t, TRANSFER_NONE);
        break;
    }
    return (TransferEvent){0};
}

TransferEvent transfer_step(Transfer *t, float dt, NetPose *local, int self,
                            const NetPose *contact[NET_PLAYERS + 1]) {
    TransferEvent event = {0};
    if (self >= 1 && self <= NET_PLAYERS && local->id) {
        if (transfer_busy(t)) {
            if (dt > 0) t->elapsed += dt;
            event = advance(t, local, self, contact ? contact[t->pending.peer] : NULL);
        } else if (contact) {
            reserve(t, local, self, contact);
        }
    }
    local->transfer = t->pending;
    return event;
}
