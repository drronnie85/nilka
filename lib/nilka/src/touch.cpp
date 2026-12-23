#include "touch.h"
#include "config.h"

#if NILKA_HAS_TOUCH && !NILKA_TOUCH_GT911 && !defined(NILKA_SIM)

#include <Arduino.h>
#include <Wire.h>

namespace nilka {

bool Touch::begin() {
    pinMode(NILKA_TOUCH_INT, INPUT_PULLUP);
    pinMode(NILKA_TOUCH_RST, OUTPUT);
    digitalWrite(NILKA_TOUCH_RST, LOW);
    delay(10);
    digitalWrite(NILKA_TOUCH_RST, HIGH);
    delay(50);

    Wire.begin(NILKA_TOUCH_SDA, NILKA_TOUCH_SCL, 400000);

    // Вимкнути автосон (0xFE = DisAutoSleep), щоб чип завжди відповідав по I2C
    Wire.beginTransmission(NILKA_TOUCH_ADDR);
    Wire.write(0xFE);
    Wire.write(0x01);
    ok = Wire.endTransmission() == 0;
    return ok;
}

bool Touch::read(int16_t& x, int16_t& y) {
    Wire.beginTransmission(NILKA_TOUCH_ADDR);
    Wire.write(0x02);
    if (Wire.endTransmission(false) != 0)
        return false;
    if (Wire.requestFrom((uint16_t)NILKA_TOUCH_ADDR, (size_t)5, true) != 5)
        return false;

    uint8_t b[5];
    for (auto& v : b)
        v = Wire.read();

    if ((b[0] & 0x0F) == 0)
        return false;
    x = int16_t(((b[1] & 0x0F) << 8) | b[2]);
    y = int16_t(((b[3] & 0x0F) << 8) | b[4]);
    if (x >= NILKA_DISPLAY_WIDTH)
        x = NILKA_DISPLAY_WIDTH - 1;
    if (y >= NILKA_DISPLAY_HEIGHT)
        y = NILKA_DISPLAY_HEIGHT - 1;
    return true;
}

} // namespace nilka

#endif // NILKA_HAS_TOUCH
