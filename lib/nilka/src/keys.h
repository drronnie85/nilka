#pragma once
#include <stdint.h>

namespace nilka {

// Сирий стан кнопок (Лілка). Індекс — nilka::Key. Антидребезг і автоповтор — в input.
class Keys {
public:
    void begin();
    bool pressed(int index) const;
};

} // namespace nilka
