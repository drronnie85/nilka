#pragma once
#include <stdint.h>

namespace nilka {

// CST816 (I2C, 0x15). Опитування без переривань.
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
