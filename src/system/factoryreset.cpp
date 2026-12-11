#include "factoryreset.h"

#include <nilka.h>

#include <set>
#include <string>

#include "services/autorun/autorun.h"

namespace sys {

void factoryReset(bool keepWifi) {
    namespace fs = nilka::fs;
    namespace prefs = nilka::prefs;
    // Автозапуск — до fstab: шлях /home ще старий
    fs::removeAll(autorun::DIR);
    fs::remove("/etc/fstab");
    fs::remove("/flash/etc/fstab"); // старе місце
    std::set<std::string> spaces;
    for (const prefs::Item& i : prefs::list())
        spaces.insert(i.ns);
    for (const std::string& ns : spaces) {
        // Системні простори ESP-IDF (nvs.net80211, phy...) не чіпаємо
        if (ns.find('.') != std::string::npos || ns == "phy" || ns == "misc")
            continue;
        if (keepWifi && ns == "wifi")
            continue;
        prefs::clear(ns.c_str());
    }
    nilka::os::log("[reset] settings cleared%s\n", keepWifi ? " (WiFi kept)" : "");
}

} // namespace sys
