#ifndef NILKA_SIM
#include <ESPmDNS.h>

#include "mdns_svc.h"
#include "os.h"

namespace nilka {
namespace mdns {

namespace {
bool on = false;
}

bool begin(const std::string& hostname) {
    if (on)
        MDNS.end();
    on = MDNS.begin(hostname.c_str());
    if (on)
        MDNS.setInstanceName(hostname.c_str());
    os::log("[mdns] %s.local %s\n", hostname.c_str(), on ? "ok" : "failed");
    return on;
}

void end() {
    if (on)
        MDNS.end();
    on = false;
}

void addService(const char* service, const char* proto, uint16_t port) {
    if (on)
        MDNS.addService(service, proto, port);
}

void removeService(const char* service, const char* proto) {
    if (on)
        mdns_service_remove(service, proto);
}

bool running() {
    return on;
}

} // namespace mdns
} // namespace nilka
#endif
