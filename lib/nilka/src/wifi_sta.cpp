#include "wifi_sta.h"

namespace nilka {
namespace wifi {

const char* toString(State s) {
    switch (s) {
        case State::Off:
            return "Off";
        case State::Disconnected:
            return "Disconnected";
        case State::Connecting:
            return "Connecting";
        case State::Connected:
            return "Connected";
    }
    return "?";
}

const char* toString(Error e) {
    switch (e) {
        case Error::None:
            return "OK";
        case Error::WrongPassword:
            return "Wrong password";
        case Error::NotFound:
            return "Network not found";
        case Error::Failed:
            return "Connection failed";
        case Error::NoMemory:
            return "Not enough memory";
    }
    return "?";
}

} // namespace wifi
} // namespace nilka
