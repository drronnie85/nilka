#include "caps.h"

#include <nilka.h>

namespace sys {

namespace {
const char* const ALL[] = {"screen", "round", "touch", "encoder", "keys",  "audio", "mic", "imu", "buzzer", "vibro",
                           "btaudio", "btkeyboard", "ble", "wifi", "sd",   "psram",   "uart", "ext"};
} // namespace

bool has(const std::string& cap) {
    if (cap == "screen")
        return NILKA_HAS_DISPLAY;
    if (cap == "round")
        return NILKA_HAS_DISPLAY && NILKA_DISPLAY_ROUND;
    if (cap == "touch")
        return NILKA_HAS_TOUCH;
    if (cap == "encoder")
        return NILKA_HAS_ENCODER;
    if (cap == "keys")
        return NILKA_HAS_KEYS;
    if (cap == "audio")
        return nilka::audio::available();
    if (cap == "mic")
        return nilka::mic::available();
    if (cap == "imu")
        return nilka::imu::available();
    if (cap == "buzzer")
        return nilka::buzzer::available();
    if (cap == "vibro")
        return nilka::vibro::available();
    if (cap == "btaudio")
        return nilka::btaudio::available();
    if (cap == "btkeyboard")
        return nilka::blekbd::available();
    if (cap == "ble")
        return nilka::ble::available();
    if (cap == "wifi")
        return true; // ESP32-S3 (і симулятор)
    if (cap == "sd")
        return nilka::fs::mounted(nilka::fs::SD);
    if (cap == "psram")
        return nilka::sys::info().psram > 0;
    if (cap == "uart" || cap == "serial")
        return nilka::uart::supported();
    if (cap == "ext")
        return nilka::ext::supported();
    return false;
}

bool satisfies(const std::string& req) {
    size_t from = 0;
    for (;;) {
        const size_t bar = req.find('|', from);
        const std::string c = req.substr(from, bar == std::string::npos ? std::string::npos : bar - from);
        if (!c.empty() && has(c))
            return true;
        if (bar == std::string::npos)
            return false;
        from = bar + 1;
    }
}

std::vector<std::string> missing(const std::vector<std::string>& reqs) {
    std::vector<std::string> r;
    for (const std::string& q : reqs)
        if (!satisfies(q))
            r.push_back(q);
    return r;
}

std::vector<std::string> capabilities() {
    std::vector<std::string> r;
    for (const char* c : ALL)
        if (has(c))
            r.push_back(c);
    return r;
}

} // namespace sys
