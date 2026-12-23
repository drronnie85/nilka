// GT911 (T-Deck Plus): адреса залежить від рівня INT при ввімкненні — 0x5D або 0x14. Опитування без переривань.
#include "touch.h"
#include "config.h"

#if NILKA_HAS_TOUCH && NILKA_TOUCH_GT911 && !defined(NILKA_SIM)

#include <Arduino.h>
#include <Wire.h>

namespace nilka {

namespace {

constexpr uint16_t REG_STATUS = 0x814E; // біт 7 — є нові дані, біти 0..3 — скільки пальців
constexpr uint16_t REG_POINT1 = 0x8150; // x, y — по 2 байти, молодший перший

uint8_t addr = 0;
bool down = false; // нових даних немає — діє попередній стан
int16_t lastX = 0, lastY = 0;

bool readReg(uint16_t reg, uint8_t* out, size_t n) {
    Wire.beginTransmission(addr);
    Wire.write(uint8_t(reg >> 8));
    Wire.write(uint8_t(reg));
    if (Wire.endTransmission(false) != 0 || Wire.requestFrom(uint16_t(addr), n, true) != n)
        return false;
    for (size_t i = 0; i < n; i++)
        out[i] = uint8_t(Wire.read());
    return true;
}

int16_t clamp(int v, int size) {
    return int16_t(v < 0 ? 0 : v >= size ? size - 1 : v);
}

} // namespace

bool Touch::begin() {
    pinMode(NILKA_TOUCH_INT, INPUT);
    Wire.begin(NILKA_TOUCH_SDA, NILKA_TOUCH_SCL, NILKA_TOUCH_FREQ_HZ);
    for (const uint8_t a : {0x5D, 0x14}) {
        Wire.beginTransmission(a);
        if (Wire.endTransmission() == 0) {
            addr = a;
            ok = true;
            break;
        }
    }
    return ok;
}

bool Touch::read(int16_t& x, int16_t& y) {
    uint8_t st = 0;
    if (ok && readReg(REG_STATUS, &st, 1) && (st & 0x80)) {
        uint8_t p[4];
        const bool pressed = (st & 0x0F) != 0;
        if (!pressed || readReg(REG_POINT1, p, sizeof(p))) {
            down = pressed;
            if (pressed) {
                // Сенсор — у портреті (240x320), екран — у ландшафті
                const int rx = p[0] | p[1] << 8, ry = p[2] | p[3] << 8;
                lastX = clamp(ry, NILKA_DISPLAY_WIDTH);
                lastY = clamp(NILKA_DISPLAY_HEIGHT - 1 - rx, NILKA_DISPLAY_HEIGHT);
            }
            Wire.beginTransmission(addr); // прочитано — чекати на нові дані
            Wire.write(uint8_t(REG_STATUS >> 8));
            Wire.write(uint8_t(REG_STATUS & 0xFF));
            Wire.write(uint8_t(0));
            Wire.endTransmission();
        }
    }
    x = lastX;
    y = lastY;
    return down;
}

} // namespace nilka

#endif
