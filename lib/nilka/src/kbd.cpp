#include "kbd.h"

#include "input.h"
#include "os.h"

#include <string.h>

namespace nilka {

extern Input input;

namespace kbd {

namespace {

constexpr uint32_t REPEAT_DELAY_MS = 400, REPEAT_RATE_MS = 40;

os::RecursiveMutex& mtx() {
    static os::RecursiveMutex m;
    return m;
}

struct Guard {
    Guard() {
        mtx().lock();
    }
    ~Guard() {
        mtx().unlock();
    }
};

int attached = 0;
uint8_t mods = 0;
uint8_t held[32] = {}; // біт на код
uint8_t last = 0; // остання натиснута — повторюється вона
uint32_t nextRepeat = 0;

bool isHeld(uint8_t c) {
    return held[c >> 3] >> (c & 7) & 1;
}

void push(EventType t, uint8_t code) {
    Event e = {};
    e.type = t;
    e.kbd.code = code;
    e.kbd.mods = mods;
    input.inject(e);
}

void setLocked(uint8_t code, bool down) {
    if (code < A || isHeld(code) == down) // 0 — немає, 1..3 — помилки клавіатури
        return;
    held[code >> 3] ^= uint8_t(1u << (code & 7));
    const bool mod = code >= LCtrl && code <= RGui;
    if (mod)
        mods = down ? uint8_t(mods | 1u << (code & 7)) : uint8_t(mods & ~(1u << (code & 7)));
    if (!mod) {
        if (down) {
            last = code;
            nextRepeat = os::millis() + REPEAT_DELAY_MS;
        } else if (last == code) {
            last = 0;
        }
    }
    push(down ? EventType::KbdDown : EventType::KbdUp, code);
}

} // namespace

void attach(bool on) {
    Guard g;
    attached += on ? 1 : -1;
    if (attached > 0)
        return;
    attached = 0;
    for (int c = 0; c < 256; c++)
        if (isHeld(uint8_t(c)))
            setLocked(uint8_t(c), false);
}

bool connected() {
    Guard g;
    return attached > 0;
}

void set(uint8_t code, bool down) {
    Guard g;
    setLocked(code, down);
}

void report(uint8_t m, const uint8_t* keys, size_t n) {
    if (n && keys[0] == 1) // забагато клавіш разом (rollover) — звіт не дійсний
        return;
    Guard g;
    for (int i = 0; i < 8; i++)
        setLocked(uint8_t(LCtrl + i), m >> i & 1);
    for (int c = A; c < LCtrl; c++)
        if (isHeld(uint8_t(c)) && !(n && memchr(keys, c, n)))
            setLocked(uint8_t(c), false);
    for (size_t i = 0; i < n; i++)
        if (keys[i] < LCtrl)
            setLocked(keys[i], true);
}

void tick() {
    Guard g;
    if (!last || last == CapsLock || last == PrintScreen || int32_t(os::millis() - nextRepeat) < 0)
        return;
    nextRepeat = os::millis() + REPEAT_RATE_MS;
    push(EventType::KbdRepeat, last);
}

} // namespace kbd
} // namespace nilka
