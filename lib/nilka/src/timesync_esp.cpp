#include "timesync.h"

#if !defined(NILKA_SIM)

#include <Arduino.h>
#include <esp_sntp.h>
#include <stdlib.h>
#include <sys/time.h>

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
    if (!os::requireRoot("timezone"))
        return;
    prefs::putString(NS, "tz", posixTz);
    apply(posixTz);
}

bool syncNow(const std::string& server, uint32_t timeoutMs, double* offsetSec) {
    struct timeval before;
    gettimeofday(&before, nullptr);
    const uint32_t t0 = os::millis();
    esp_sntp_stop();
    sntp_set_sync_status(SNTP_SYNC_STATUS_RESET);
    esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL);
    esp_sntp_setservername(0, server.c_str());
    esp_sntp_setservername(1, nullptr);
    esp_sntp_init();
    bool ok = false;
    while (os::millis() - t0 < timeoutMs) {
        if (sntp_get_sync_status() == SNTP_SYNC_STATUS_COMPLETED) {
            ok = true;
            break;
        }
        os::sleepMs(50);
    }
    if (ok && offsetSec) {
        struct timeval now;
        gettimeofday(&now, nullptr);
        const double expected = before.tv_sec + before.tv_usec / 1e6 + (os::millis() - t0) / 1000.0;
        *offsetSec = now.tv_sec + now.tv_usec / 1e6 - expected;
    }
    // Назад до звичайних серверів (фонова синхронізація)
    esp_sntp_stop();
    esp_sntp_setservername(0, "pool.ntp.org");
    esp_sntp_setservername(1, "time.google.com");
    esp_sntp_init();
    started = true;
    return ok;
}

} // namespace timesync
} // namespace nilka

#endif
