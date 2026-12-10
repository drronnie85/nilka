#pragma once
// SD-картка як USB-флешка для ПК (USB Mass Storage через TinyUSB). start() перемикає USB із вбудованого
// USB-Serial/JTAG на OTG: COM-порт зникає, /sd відмонтовано (ПК і пристрій не мають писати одночасно).
// Назад — лише перезапуском (stop()). Симулятор — available() false.
#include <stdint.h>

namespace nilka {
namespace usbdrive {

enum class State : uint8_t {
    Off,
    Waiting, // USB увімкнено, ПК ще не підключився
    Connected, // ПК бачить диск
    Ejected, // ПК «безпечно витягнув»
    Failed, // немає картки / помилка
};

bool available(); // плата вміє (USB OTG) і є SD
bool start();
State state();
uint32_t lastActivity(); // os::millis() останнього читання/запису ПК
void stop(); // перезапуск

} // namespace usbdrive
} // namespace nilka
