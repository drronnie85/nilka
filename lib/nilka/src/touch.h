#pragma once
#include <stdint.h>

namespace nilka {

// CST816 (Knob, touch.cpp) або GT911 (T-Deck, touch_gt911.cpp) на I2C. Опитування без переривань.
class Touch {
public:
    bool begin();
    // true, якщо є дотик; координати в пікселях екрана
    bool read(int16_t& x, int16_t& y);
    bool isOk() const {
        return ok;
    }

private:
    bool ok = false;
};

} // namespace nilka
