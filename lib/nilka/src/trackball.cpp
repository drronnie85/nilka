#include "trackball.h"
#include "config.h"

#if NILKA_HAS_TRACKBALL && !defined(NILKA_SIM)

#include <Arduino.h>

#include "kbd.h"
#include "os.h"

namespace nilka {
namespace trackball {

namespace {

constexpr uint32_t KEY_UP_MS = 40; // LVGL і Lua мають побачити клавішу натиснутою
constexpr uint32_t IDLE_MS = 300; // після паузи недокручений крок забувається
constexpr uint32_t DEBOUNCE_MS = 10;
constexpr uint32_t HOLD_MS = 500;

struct Dir {
    uint8_t pin;
    uint8_t code;
    volatile uint32_t pulses; // пише лише переривання
    uint32_t taken;
    uint32_t acc;
};
Dir dirs[4] = {
    {NILKA_BALL_UP, kbd::Up, 0, 0, 0},
    {NILKA_BALL_DOWN, kbd::Down, 0, 0, 0},
    {NILKA_BALL_LEFT, kbd::Left, 0, 0, 0},
    {NILKA_BALL_RIGHT, kbd::Right, 0, 0, 0},
};

uint8_t held = 0; // клавіша, яку треба відпустити
uint32_t upAt = 0, movedAt = 0;

struct {
    bool raw = false, down = false, used = false;
    uint32_t changedAt = 0, downAt = 0;
} btn;

void IRAM_ATTR onPulse(void* arg) {
    Dir* d = static_cast<Dir*>(arg);
    d->pulses = d->pulses + 1;
}

void keyUp() {
    if (held)
        kbd::set(held, false);
    held = 0;
}

void press(uint8_t code) {
    keyUp();
    kbd::set(code, true);
    held = code;
    upAt = os::millis() + KEY_UP_MS;
}

void pollButton(uint32_t now) {
    const bool raw = digitalRead(NILKA_BALL_BTN) == LOW;
    if (raw != btn.raw) {
        btn.raw = raw;
        btn.changedAt = now;
    }
    if (btn.raw != btn.down && now - btn.changedAt >= DEBOUNCE_MS) {
        btn.down = btn.raw;
        if (btn.down) {
            btn.downAt = now;
            btn.used = false;
        } else if (!btn.used) {
            press(kbd::Enter);
        }
    }
    if (btn.down && !btn.used && now - btn.downAt >= HOLD_MS) {
        btn.used = true;
        press(kbd::Menu);
    }
}

} // namespace

void begin() {
    pinMode(NILKA_BALL_BTN, INPUT_PULLUP);
    for (Dir& d : dirs) {
        pinMode(d.pin, INPUT_PULLUP);
        attachInterruptArg(d.pin, onPulse, &d, FALLING);
    }
}

void poll() {
    const uint32_t now = os::millis();
    if (held && int32_t(now - upAt) >= 0)
        keyUp();
    pollButton(now);

    if (now - movedAt > IDLE_MS)
        for (Dir& d : dirs)
            d.acc = 0;
    for (Dir& d : dirs) {
        const uint32_t n = d.pulses;
        if (n == d.taken)
            continue;
        d.acc += n - d.taken;
        d.taken = n;
        movedAt = now;
        if (btn.down) { // кулька зрушила від натискання
            d.acc = 0;
            continue;
        }
        for (; d.acc >= NILKA_BALL_PULSES; d.acc -= NILKA_BALL_PULSES) {
            for (Dir& o : dirs) // рух — уздовж однієї осі: дрібне тремтіння вбік не накопичується
                if (&o != &d)
                    o.acc = 0;
            press(d.code);
        }
    }
}

} // namespace trackball
} // namespace nilka

#endif
