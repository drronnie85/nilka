#include "encoder.h"
#include "config.h"

#if NILKA_HAS_ENCODER && !defined(NILKA_SIM)

#include <Arduino.h>
#include <esp_timer.h>

// На JC3636K518 стоїть не квадратурний енкодер, а «bidi switch»:
// при обертанні за годинниковою A дає імпульс у LOW, проти — B. Канали незалежні.
// Опитуємо піни таймером, кожен канал з антидребезгом; крок = повернення в HIGH після LOW.

namespace nilka {

namespace {

constexpr uint32_t POLL_US = 1000; // період опитування
constexpr uint8_t DEBOUNCE_SAMPLES = 3; // скільки однакових вибірок підряд = стабільний рівень

struct Channel {
    uint8_t pin;
    int8_t dir;
    uint8_t stable;
    uint8_t cnt;
};

Channel chA{NILKA_ENC_A, +1, 1, 0};
Channel chB{NILKA_ENC_B, -1, 1, 0};

volatile int32_t steps = 0; // записує лише таймер, int32 читається атомарно
int32_t takenSteps = 0;
esp_timer_handle_t timer = nullptr;

void poll(Channel& c) {
    const uint8_t raw = digitalRead(c.pin);
    if (raw == c.stable) {
        c.cnt = 0;
        return;
    }
    if (++c.cnt < DEBOUNCE_SAMPLES)
        return;
    c.cnt = 0;
    c.stable = raw;
    if (raw)
        steps = steps + c.dir; // кінець LOW-імпульсу
}

void onTimer(void*) {
    poll(chA);
    poll(chB);
}

} // namespace

void Encoder::begin() {
    pinMode(NILKA_ENC_A, INPUT_PULLUP);
    pinMode(NILKA_ENC_B, INPUT_PULLUP);
    chA.stable = digitalRead(NILKA_ENC_A);
    chB.stable = digitalRead(NILKA_ENC_B);

    esp_timer_create_args_t args = {};
    args.callback = onTimer;
    args.name = "nilka_enc";
    ESP_ERROR_CHECK(esp_timer_create(&args, &timer));
    ESP_ERROR_CHECK(esp_timer_start_periodic(timer, POLL_US));
}

int32_t Encoder::takeDelta() {
    const int32_t detents = (steps - takenSteps) / NILKA_ENC_STEPS_PER_DETENT;
    takenSteps += detents * NILKA_ENC_STEPS_PER_DETENT;
    return detents;
}

int32_t Encoder::position() const {
    return steps / NILKA_ENC_STEPS_PER_DETENT;
}

} // namespace nilka

#endif // NILKA_HAS_ENCODER
