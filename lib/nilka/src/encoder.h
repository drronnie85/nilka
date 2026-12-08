#pragma once
#include <stdint.h>

namespace nilka {

// Енкодер-«bidi switch» (A — імпульс за годинниковою, B — проти), опитування таймером з антидребезгом.
class Encoder {
public:
    void begin();
    // Повертає накопичені «клаци» з останнього виклику (+ за годинниковою, - проти)
    int32_t takeDelta();
    // Загальна позиція в клацах від старту
    int32_t position() const;
};

} // namespace nilka
