#include "display.h"
#include "config.h"

#ifndef NILKA_SIM

#include <Arduino.h>

namespace nilka {

void Backlight::begin() {
#if NILKA_LCD_BL >= 0
    ledcAttach(NILKA_LCD_BL, 5000, 10);
#endif
    set(0);
}

void Backlight::set(uint8_t percent) {
    if (percent > 100)
        percent = 100;
    level = percent;
#if NILKA_LCD_BL >= 0
    ledcWrite(NILKA_LCD_BL, (uint32_t(percent) * 1023) / 100);
#endif
}

} // namespace nilka

#endif // NILKA_SIM
