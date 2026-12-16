#pragma once
#include <stdint.h>

namespace nilka {

// Енкодер, опитування таймером: «bidi switch» (A — імпульс за годинниковою, B — проти) з антидребезгом або звичайний
// квадратурний (NILKA_ENC_QUADRATURE); NILKA_ENC_BTN — кнопка в осі.
class Encoder {
public:
    void begin();
    // Повертає накопичені «клаци» з останнього виклику (+ за годинниковою, - проти)
    int32_t takeDelta();
    // Загальна позиція в клацах від старту
    int32_t position() const;
    // Сирий стан кнопки (антидребезг — в input); без NILKA_ENC_BTN — завжди false
    bool buttonPressed() const;
};

} // namespace nilka
