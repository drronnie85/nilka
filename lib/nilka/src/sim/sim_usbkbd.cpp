// USB-клавіатура в симуляторі: комп'ютер «приймає» за 0.8 с, звіти — у журнал. stop() — без перезапуску
#ifdef NILKA_SIM
#include "../os.h"
#include "../usbkbd.h"

#include <stdio.h>

#include <string>

namespace nilka {
namespace usbkbd {
namespace {
bool on = false;
uint32_t since = 0, revision = 0;
State last = State::Off;
} // namespace

bool available() {
    return true;
}

bool start() {
    if (!on) {
        on = true;
        since = os::millis();
    }
    return true;
}

void stop() {
    on = false;
}

Status status() {
    Status s;
    if (on)
        s.state = os::millis() - since > 800 ? State::Ready : State::Waiting;
    if (s.state != last) {
        last = s.state;
        revision++;
    }
    s.revision = revision;
    return s;
}

bool keys(uint8_t mods, const uint8_t* codes, size_t n) {
    if (status().state != State::Ready)
        return false;
    std::string s;
    char b[8];
    for (size_t i = 0; i < n && i < 6; i++) {
        snprintf(b, sizeof(b), " %02X", codes[i]);
        s += b;
    }
    os::log("[usbkbd] keys mods=%02X%s\n", mods, s.c_str());
    return true;
}

bool consumer(uint16_t usage) {
    if (status().state != State::Ready)
        return false;
    os::log("[usbkbd] media %04X\n", usage);
    return true;
}

} // namespace usbkbd
} // namespace nilka
#endif
