// Симулятор: SD — папка на ПК, режиму USB-флешки немає
#ifdef NILKA_SIM
#include "../usbdrive.h"

namespace nilka {
namespace usbdrive {

bool available() {
    return false;
}
bool start() {
    return false;
}
State state() {
    return State::Off;
}
uint32_t lastActivity() {
    return 0;
}
void stop() {
}
void recover() {
}

} // namespace usbdrive
} // namespace nilka

#endif
