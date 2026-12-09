#include "keys.h"
#include "config.h"

#if NILKA_HAS_KEYS && !defined(NILKA_SIM)

#include <Arduino.h>

namespace nilka {

namespace {
// {up, down, left, right, a, b, c, d, select, start}; -1 — кнопки немає. Натиснута = LOW.
const int8_t pins[] = NILKA_KEY_PINS;
constexpr int COUNT = sizeof(pins) / sizeof(pins[0]);
} // namespace

void Keys::begin() {
    for (int i = 0; i < COUNT; i++)
        if (pins[i] >= 0)
            pinMode(pins[i], INPUT_PULLUP);
}

bool Keys::pressed(int index) const {
    if (index < 0 || index >= COUNT || pins[index] < 0)
        return false;
    return digitalRead(pins[index]) == LOW;
}

} // namespace nilka

#endif
