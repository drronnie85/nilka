#include "ble.h"
#include "blekbd.h"

#include "config.h"
#include "prefs.h"

namespace nilka {
namespace blekbd {

const char* stateName(State s) {
    switch (s) {
        case State::Off: return "off";
        case State::Restart: return "restart";
        case State::Idle: return "idle";
        case State::Scanning: return "scanning";
        case State::Waiting: return "waiting";
        case State::Connecting: return "connecting";
        case State::Connected: return "connected";
    }
    return "?";
}

bool enabled() {
    return available() && prefs::getInt("blekbd", "on", 0) != 0;
}

#if !NILKA_HAS_BLEKBD
bool available() {
    return false;
}
bool setEnabled(bool) {
    return false;
}
void begin() {
}
bool scan() {
    return false;
}
std::vector<Device> devices() {
    return {};
}
bool connect(const std::string&) {
    return false;
}
bool forget() {
    return false;
}
Status status() {
    return {};
}
#endif

} // namespace blekbd

#if !NILKA_HAS_BLEKBD
namespace ble {
bool available() {
    return false;
}
bool running() {
    return false;
}
bool observe(uint32_t) {
    return false;
}
bool observing() {
    return false;
}
std::vector<Advert> adverts(uint32_t) {
    return {};
}
void clear() {
}
bool advertise(const std::vector<std::string>&, uint32_t) {
    return false;
}
bool advertising() {
    return false;
}
} // namespace ble
#endif
} // namespace nilka
