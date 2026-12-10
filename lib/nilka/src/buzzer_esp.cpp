// П'єзобаззер на LEDC (Лілка: GPIO11)
#include "config.h"

#if !defined(NILKA_SIM) && NILKA_HAS_BUZZER

#include <Arduino.h>

namespace nilka {
namespace buzzer {
namespace hw {

void begin() {
    ledcAttach(NILKA_BUZZER_PIN, 1000, 10);
    ledcWrite(NILKA_BUZZER_PIN, 0);
}

void tone(uint32_t freq) {
    ledcChangeFrequency(NILKA_BUZZER_PIN, freq, 10);
    ledcWrite(NILKA_BUZZER_PIN, 512); // меандр 50%
}

void off() {
    ledcWrite(NILKA_BUZZER_PIN, 0);
}

} // namespace hw
} // namespace buzzer
} // namespace nilka

#endif
