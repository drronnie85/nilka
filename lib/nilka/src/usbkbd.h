#pragma once
// nilka як USB-клавіатура (і мультимедійні клавіші) для комп'ютера: HID через TinyUSB, як USB-флешка (usbdrive) —
// start() перемикає USB із вбудованого USB-Serial/JTAG на OTG: COM-порт (консоль, прошивка) зникає до перезапуску (stop() чи
// будь-який інший — обробник вимкнення повертає лінії USB-Serial/JTAG).
// Інтерфейс з boot protocol — працює й у BIOS. Разом із флешкою — ні (одне або друге до перезапуску).
// ESP — usbdrive_esp.cpp (той самий об'єкт, що кличе TinyUSB), sim — sim/sim_usbkbd.cpp (звіти — у журнал).
#include <stddef.h>
#include <stdint.h>

namespace nilka {
namespace usbkbd {

enum class State : uint8_t { Off, Waiting, Ready, Suspended }; // Waiting — комп'ютер ще не прийняв; Suspended — спить

inline const char* stateName(State s) {
    switch (s) {
        case State::Off: return "off";
        case State::Waiting: return "waiting";
        case State::Ready: return "ready";
        case State::Suspended: return "suspended";
    }
    return "?";
}

struct Status {
    State state = State::Off;
    uint8_t leds = 0; // від комп'ютера: 1 Num Lock, 2 Caps Lock, 4 Scroll Lock
    uint32_t revision = 0;
};

bool available(); // плата вміє (USB OTG) і USB ще не зайнято флешкою
bool start();
void stop(); // перезапуск
Status status();
// Як ble::hid::keys: модифікатори (біти звіту HID) і натиснуті зараз клавіші (до 6); false — не Ready
bool keys(uint8_t mods, const uint8_t* codes, size_t n);
bool consumer(uint16_t usage); // 0 — відпущено

} // namespace usbkbd
} // namespace nilka
