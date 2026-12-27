#include "display.h"
#include "config.h"

#ifndef NILKA_SIM

#include <Arduino.h>

namespace nilka {

#if NILKA_LCD_BL >= 0 && NILKA_LCD_BL_STEPS
namespace {

// Драйвер з рівнями (T-Deck): після ввімкнення — найяскравіше, кожен імпульс у LOW — на рівень темніше, після
// найтемнішого — знову найяскравіше. LOW понад ~2 мс — вимкнено, тож імпульси не можна переривати.
portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
int step = 0; // 0 — вимкнено, NILKA_LCD_BL_STEPS — найяскравіше

void setStep(int to) {
    portENTER_CRITICAL(&mux);
    if (to == 0) {
        digitalWrite(NILKA_LCD_BL, LOW);
    } else {
        if (step == 0) {
            digitalWrite(NILKA_LCD_BL, HIGH);
            delayMicroseconds(30);
            step = NILKA_LCD_BL_STEPS;
        }
        for (int n = (step - to + NILKA_LCD_BL_STEPS) % NILKA_LCD_BL_STEPS; n > 0; n--) {
            digitalWrite(NILKA_LCD_BL, LOW);
            delayMicroseconds(1);
            digitalWrite(NILKA_LCD_BL, HIGH);
            delayMicroseconds(1);
        }
    }
    step = to;
    portEXIT_CRITICAL(&mux);
    if (to == 0)
        delay(3); // щоб драйвер справді вимкнувся
}

} // namespace
#endif

void Backlight::begin() {
#if NILKA_LCD_BL >= 0
#if NILKA_LCD_BL_STEPS
    pinMode(NILKA_LCD_BL, OUTPUT);
#else
    ledcAttach(NILKA_LCD_BL, NILKA_LCD_BL_HZ, 10);
#endif
#endif
    set(0);
}

void Backlight::set(uint8_t percent) {
    if (percent > 100)
        percent = 100;
    level = percent;
#if NILKA_LCD_BL >= 0
#if NILKA_LCD_BL_STEPS
    setStep((percent * NILKA_LCD_BL_STEPS + 99) / 100);
#else
    // 0 — вимкнено; решта — від найменшого заповнення, за якого підсвітка вже світиться
    ledcWrite(NILKA_LCD_BL, percent ? NILKA_LCD_BL_MIN + (uint32_t(percent) * (1023 - NILKA_LCD_BL_MIN)) / 100 : 0);
#endif
#endif
}

} // namespace nilka

#endif // NILKA_SIM
