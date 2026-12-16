#include "encoder.h"
#include "config.h"

#if NILKA_HAS_ENCODER && !defined(NILKA_SIM)

#include <Arduino.h>
#include <esp_timer.h>

// Квадратурний (NILKA_ENC_QUADRATURE): A і B зсунуті на чверть періоду; клац — повний період, спокій — обидва HIGH.
// На JC3636K518 стоїть не квадратурний енкодер, а «bidi switch»:
// при обертанні за годинниковою A дає імпульс у LOW, проти — B. Канали незалежні.
// Опитуємо піни таймером, кожен канал з антидребезгом; крок = повернення в HIGH після LOW.

namespace nilka {

namespace {

constexpr uint32_t POLL_US = 1000; // період опитування
volatile int32_t steps = 0; // записує лише таймер, int32 читається атомарно
int32_t takenSteps = 0;
esp_timer_handle_t timer = nullptr;

#if NILKA_ENC_QUADRATURE

uint8_t lastAB = 3;
int8_t quarters = 0;

uint8_t readAB() {
    return uint8_t(digitalRead(NILKA_ENC_A) << 1 | digitalRead(NILKA_ENC_B));
}

// Дребезг дає +1/-1 і сам себе гасить; крок — лише коли повернулись у спокій, пройшовши більшу частину періоду
void onTimer(void*) {
    // [було AB][стало AB]: за годинниковою першим падає A (11 -> 01 -> 00 -> 10 -> 11)
    static constexpr int8_t DIR[16] = {0, -1, 1, 0, 1, 0, 0, -1, -1, 0, 0, 1, 0, 1, -1, 0};
    const uint8_t ab = readAB();
    if (ab == lastAB)
        return;
    quarters += DIR[lastAB << 2 | ab];
    lastAB = ab;
    if (ab != 3)
        return;
    if (quarters >= 2)
        steps = steps + 1;
    else if (quarters <= -2)
        steps = steps - 1;
    quarters = 0;
}

#else

constexpr uint8_t DEBOUNCE_SAMPLES = 3; // скільки однакових вибірок підряд = стабільний рівень

struct Channel {
    uint8_t pin;
    int8_t dir;
    uint8_t stable;
    uint8_t cnt;
};

Channel chA{NILKA_ENC_A, +1, 1, 0};
Channel chB{NILKA_ENC_B, -1, 1, 0};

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

#endif

} // namespace

void Encoder::begin() {
    pinMode(NILKA_ENC_A, INPUT_PULLUP);
    pinMode(NILKA_ENC_B, INPUT_PULLUP);
#if NILKA_ENC_BTN >= 0
    pinMode(NILKA_ENC_BTN, INPUT_PULLUP);
#endif
#if NILKA_ENC_QUADRATURE
    lastAB = readAB();
#else
    chA.stable = digitalRead(NILKA_ENC_A);
    chB.stable = digitalRead(NILKA_ENC_B);
#endif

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

bool Encoder::buttonPressed() const {
    return NILKA_ENC_BTN >= 0 && digitalRead(NILKA_ENC_BTN) == LOW;
}

} // namespace nilka

#endif // NILKA_HAS_ENCODER
