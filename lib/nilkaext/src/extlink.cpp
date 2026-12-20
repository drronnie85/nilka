#include "extlink.h"

namespace extp {

// ---------------- кроки SPI

bool spiNext(Reader& r, SpiStep& s) {
    if (!r.ok || !r.left())
        return false;
    s = SpiStep{};
    s.op = r.u8();
    switch (s.op) {
    case SO_SELECT:
        s.pin = r.u8();
        break;
    case SO_DESELECT:
        break;
    case SO_XFER:
    case SO_WRITE:
        s.n = r.u8();
        if (!s.n || s.n > r.left()) {
            r.ok = false;
            break;
        }
        s.data = r.p + r.i;
        r.i += s.n;
        break;
    case SO_READ:
        s.n = r.u8();
        if (!s.n)
            r.ok = false;
        break;
    case SO_DELAY:
        s.us = r.u16();
        break;
    case SO_PIN:
        s.pin = r.u8();
        s.value = r.u8();
        break;
    case SO_WAIT:
        s.pin = r.u8();
        s.value = r.u8();
        s.us = r.u16();
        break;
    default:
        r.ok = false;
    }
    return r.ok;
}

bool spiValid(const uint8_t* ops, size_t n, size_t* nread) {
    Reader r(ops, n);
    SpiStep s;
    uint32_t us = 0;
    size_t in = 0;
    while (spiNext(r, s)) {
        us += s.us;
        if (s.op == SO_XFER || s.op == SO_READ)
            in += s.n;
    }
    *nread = in;
    return r.ok && n && n <= SPI_MAX_OPS && in <= SPI_MAX_READ && us <= SPI_MAX_WAIT_US;
}

// ---------------- послідовна лінія

uint16_t crc16(const uint8_t* d, size_t n) {
    uint16_t c = 0xFFFF;
    for (size_t i = 0; i < n; i++) {
        c ^= uint16_t(d[i]) << 8;
        for (int b = 0; b < 8; b++)
            c = (c & 0x8000) ? uint16_t((c << 1) ^ 0x1021) : uint16_t(c << 1);
    }
    return c;
}

size_t wrapSerial(const uint8_t* frame, size_t n, uint8_t* out) {
    out[0] = 0xA5;
    out[1] = 0x5A;
    out[2] = uint8_t(n);
    out[3] = uint8_t(n >> 8);
    memcpy(out + 4, frame, n);
    const uint16_t c = crc16(frame, n);
    out[4 + n] = uint8_t(c);
    out[5 + n] = uint8_t(c >> 8);
    return n + 6;
}

Deframer::Result Deframer::feed(uint8_t b) {
    switch (st) {
    case 0:
        if (b == 0xA5) {
            st = 1;
            return MORE;
        }
        return TEXT;
    case 1:
        if (b == 0x5A) {
            st = 2;
            return MORE;
        }
        st = b == 0xA5 ? 1 : 0;
        return b == 0xA5 ? MORE : TEXT;
    case 2:
        len = b;
        st = 3;
        return MORE;
    case 3:
        len |= size_t(b) << 8;
        got = 0;
        if (len == 0 || len > MAX_MTU) {
            errors++;
            st = 0;
            return MORE;
        }
        st = 4;
        return MORE;
    case 4:
        buf[got++] = b;
        if (got == len)
            st = 5;
        return MORE;
    case 5:
        crc = b;
        st = 6;
        return MORE;
    default:
        crc |= uint16_t(b) << 8;
        st = 0;
        if (crc != crc16(buf, len)) {
            errors++;
            return MORE;
        }
        return FRAME;
    }
}

// ---------------- Link

Link::Link(size_t m, uint32_t rtoMs, SendFn send, DeliverFn deliver, void* c)
    : mtu(m > MAX_MTU ? MAX_MTU : m), rtoBase(rtoMs), rto(rtoMs), sendFn(send), deliverFn(deliver), ctx(c) {}

void Link::reset(uint8_t session) {
    sess = session;
    txSeq = rxExpect = 0;
    inflight = 0;
    unacked = 0;
    ackDue = false;
    head = tail = used = 0;
    rto = rtoBase;
}

size_t Link::room() const {
    const size_t free = OUTBOX - used;
    const size_t maxBody = mtu - HDR - 2;
    if (free < 2)
        return 0;
    return free - 2 < maxBody ? free - 2 : maxBody;
}

bool Link::send(uint8_t id, const void* body, size_t len) {
    if (len > 255 || HDR + 2 + len > mtu || OUTBOX - used < len + 2)
        return false;
    const uint8_t* p = static_cast<const uint8_t*>(body);
    box[head] = id;
    head = (head + 1) % OUTBOX;
    box[head] = uint8_t(len);
    head = (head + 1) % OUTBOX;
    for (size_t i = 0; i < len; i++) {
        box[head] = p[i];
        head = (head + 1) % OUTBOX;
    }
    used += len + 2;
    return true;
}

void Link::transmit(Slot& s, uint32_t now) {
    s.data[3] = rxExpect; // свіжий ack і в повторах
    sendFn(ctx, s.data, s.len);
    ackDue = false;
    unacked = 0;
    (void)now;
}

void Link::sendAck(uint32_t now) {
    uint8_t f[HDR] = {K_DATA, sess, txSeq, rxExpect};
    sendFn(ctx, f, HDR);
    ackDue = false;
    unacked = 0;
    (void)now;
}

Link::Rx Link::receive(const uint8_t* f, size_t n, uint32_t now) {
    if (n < HDR || f[0] != K_DATA)
        return Rx::NotData;
    if (f[1] != sess)
        return Rx::BadSession;
    // підтвердження наших кадрів
    const uint8_t base = uint8_t(txSeq - inflight);
    const uint8_t acked = uint8_t(f[3] - base);
    if (acked > 0 && acked <= inflight) {
        inflight -= acked;
        rto = rtoBase;
        rtxAt = now;
    }
    if (n == HDR)
        return Rx::Ok; // лише ack
    stats.received++;
    if (f[2] == rxExpect) {
        rxExpect++;
        size_t i = HDR;
        while (i + 2 <= n) {
            const uint8_t id = f[i], len = f[i + 1];
            if (i + 2 + len > n)
                break;
            deliverFn(ctx, id, f + i + 2, len);
            i += 2 + len;
        }
        if (!ackDue) {
            ackDue = true;
            ackAt = now + ACK_DELAY_MS;
        }
        if (++unacked >= ACK_FRAMES)
            ackAt = now;
    } else {
        stats.dropped++; // дубль або поза порядком — підтвердити одразу, щоб відправник знав, звідки повторювати
        ackDue = true;
        ackAt = now;
    }
    return Rx::Ok;
}

int Link::waitMs(uint32_t now) const {
    if (used > 0 || inflight > 0)
        return 1;
    if (!ackDue)
        return 10;
    const int32_t d = int32_t(ackAt - now);
    return d > 1 ? int(d) : 1;
}

void Link::poll(uint32_t now) {
    // нові кадри з черги
    while (inflight < WINDOW && used > 0) {
        Slot& s = slots[txSeq % WINDOW];
        s.data[0] = K_DATA;
        s.data[1] = sess;
        s.data[2] = txSeq;
        size_t n = HDR;
        while (used > 0) {
            const size_t len = size_t(peek(1)) + 2;
            if (n + len > mtu)
                break;
            for (size_t i = 0; i < len; i++)
                s.data[n + i] = peek(i);
            tail = (tail + len) % OUTBOX;
            used -= len;
            n += len;
        }
        s.len = uint8_t(n);
        if (inflight == 0)
            rtxAt = now;
        txSeq++;
        inflight++;
        stats.sent++;
        transmit(s, now);
    }
    // повтор непідтверджених
    if (inflight > 0 && int32_t(now - rtxAt) >= int32_t(rto)) {
        for (int k = inflight; k > 0; k--) {
            Slot& s = slots[uint8_t(txSeq - k) % WINDOW];
            transmit(s, now);
            stats.resent++;
        }
        rtxAt = now;
        rto = rto * 2 > RTO_MAX_MS ? RTO_MAX_MS : rto * 2;
    }
    if (ackDue && int32_t(now - ackAt) >= 0)
        sendAck(now);
}

} // namespace extp
