// Надійна доставка повідомлень extbridge поверх ненадійних кадрів (ESP-NOW, послідовна лінія).
// Go-back-N: вікно WINDOW кадрів, кумулятивний ack у кожному кадрі, повтор усіх непідтверджених за тайм-аутом
// (подвоюється до RTO_MAX), приймач бере лише наступний за порядком кадр. Повідомлення не ріжуться між кадрами.
// Без алокацій і потоків: send/receive/poll викликає один таск.
#pragma once

#include "extproto.h"

namespace extp {

class Link {
public:
    static constexpr int WINDOW = 8;
    static constexpr size_t OUTBOX = 4096;
    static constexpr uint32_t ACK_DELAY_MS = 10; // ack чекає попутного кадру не довше (RTO від 40 мс)
    static constexpr int ACK_FRAMES = 4; // або стільки кадрів — потік не впирається у вікно відправника
    static constexpr uint32_t RTO_MAX_MS = 640;

    using SendFn = void (*)(void* ctx, const uint8_t* frame, size_t n);
    using DeliverFn = void (*)(void* ctx, uint8_t id, const uint8_t* body, size_t len);

    Link(size_t mtu, uint32_t rtoMs, SendFn send, DeliverFn deliver, void* ctx);

    void reset(uint8_t session); // новий сеанс: черги, номери — з нуля
    uint8_t session() const { return sess; }

    // У чергу; false — не влазить (повідомлення > mtu - HDR - 2 або повна черга).
    bool send(uint8_t id, const void* body, size_t len);
    size_t room() const; // скільки байтів тіла ще влізе (з урахуванням заголовка повідомлення)
    bool idle() const { return used == 0 && inflight == 0; }

    enum class Rx { Ok, NotData, BadSession };
    Rx receive(const uint8_t* frame, size_t n, uint32_t nowMs);
    int waitMs(uint32_t nowMs) const; // скільки можна спати до наступного poll (якщо нічого не прийде)
    void poll(uint32_t nowMs); // відправити нове, повтори, ack; викликати часто (кожну 1 мс)

    struct Stats {
        uint32_t sent = 0, resent = 0, received = 0, dropped = 0;
    } stats;

private:
    struct Slot {
        uint8_t len;
        uint8_t data[MAX_MTU];
    };
    void transmit(Slot& s, uint32_t now);
    void sendAck(uint32_t now);
    uint8_t peek(size_t off) const { return box[(tail + off) % OUTBOX]; }

    size_t mtu;
    uint32_t rtoBase, rto;
    SendFn sendFn;
    DeliverFn deliverFn;
    void* ctx;

    uint8_t sess = 0;
    uint8_t txSeq = 0, rxExpect = 0;
    int inflight = 0;
    uint32_t rtxAt = 0; // відлік тайм-ауту повтору
    bool ackDue = false;
    uint32_t ackAt = 0;
    int unacked = 0; // прийнято кадрів від останнього ack
    Slot slots[WINDOW];
    uint8_t box[OUTBOX];
    size_t head = 0, tail = 0, used = 0;
};

} // namespace extp
