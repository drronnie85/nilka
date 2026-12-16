// Симулятор: батарея (вигадана, лише якщо плата її має) і годинник (час ПК)
#include "../battery.h"
#include "../config.h"
#include "../prefs.h"
#include "../os.h"
#include "../timesync.h"

#if defined(NILKA_SIM)

namespace nilka {

namespace battery {
void begin() {
}
int millivolts() {
    return NILKA_BATTERY_PIN >= 0 ? 3950 : 0;
}
bool computer() {
    return false;
}
bool external() {
    return false;
}
int level() {
    return NILKA_BATTERY_PIN >= 0 ? 76 : -1;
}
} // namespace battery

namespace timesync {
void begin() {
}
void start() {
}
bool valid() {
    return true;
}
bool local(struct tm& out) {
    const time_t t = time(nullptr);
    localtime_s(&out, &t); // пояс — як у Windows
    return true;
}
std::string timezone() {
    return prefs::getString("clock", "tz", "EET-2EEST,M3.5.0/3,M10.5.0/4");
}
void setTimezone(const std::string& posixTz) {
    if (!nilka::os::requireRoot("timezone"))
        return;
    prefs::putString("clock", "tz", posixTz);
}
bool syncNow(const std::string&, uint32_t, double* offsetSec) {
    if (offsetSec)
        *offsetSec = 0;
    return true;
}
} // namespace timesync

} // namespace nilka

#endif
