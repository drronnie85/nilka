#include "timesync.h"

#if !defined(NILKA_SIM)

#include <Arduino.h>
#include <stdlib.h>

#include "os.h"
#include "prefs.h"

namespace nilka {
namespace timesync {

namespace {
constexpr const char* NS = "clock";
constexpr const char* DEFAULT_TZ = "EET-2EEST,M3.5.0/3,M10.5.0/4"; // Київ
bool started = false;

void apply(const std::string& tz) {
    setenv("TZ", tz.c_str(), 1);
    tzset();
}
} // namespace

void begin() {
    apply(timezone());
}

void start() {
    if (started)
        return;
    started = true;
    const std::string tz = timezone();
    configTzTime(tz.c_str(), "pool.ntp.org", "time.google.com"); // SNTP у фоні lwIP
    os::log("[time] sntp started, tz %s\n", tz.c_str());
}

bool valid() {
    return time(nullptr) > 1700000000; // після 2023 — отже, синхронізовано
}

bool local(struct tm& out) {
    if (!valid())
        return false;
    const time_t t = time(nullptr);
    localtime_r(&t, &out);
    return true;
}

std::string timezone() {
    return prefs::getString(NS, "tz", DEFAULT_TZ);
}

void setTimezone(const std::string& posixTz) {
    prefs::putString(NS, "tz", posixTz);
    apply(posixTz);
}

} // namespace timesync
} // namespace nilka

#endif
