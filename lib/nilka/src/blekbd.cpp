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

namespace ble {
namespace hid {
const char* stateName(State s) {
    switch (s) {
        case State::Off: return "off";
        case State::Advertising: return "advertising";
        case State::Connected: return "connected";
        case State::Ready: return "ready";
    }
    return "?";
}
} // namespace hid
} // namespace ble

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
namespace hid {
bool start(const std::string&) {
    return false;
}
void stop() {
}
Status status() {
    return {};
}
bool keys(uint8_t, const uint8_t*, size_t) {
    return false;
}
bool consumer(uint16_t) {
    return false;
}
bool forget() {
    return false;
}
} // namespace hid
} // namespace ble
#endif
} // namespace nilka
