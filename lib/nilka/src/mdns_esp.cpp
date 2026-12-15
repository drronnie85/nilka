#ifndef NILKA_SIM
#include <ESPmDNS.h>

#include "mdns_svc.h"
#include "os.h"

namespace nilka {
namespace mdns {

namespace {
bool on = false;
std::string name;
// Виклики з різних тасків (network, сервіси через setEnabled -> announce)
os::RecursiveMutex& lock() {
    static os::RecursiveMutex m;
    return m;
}
struct Lk {
    Lk() {
        lock().lock();
    }
    ~Lk() {
        lock().unlock();
    }
};
} // namespace

// Уже працює — лише нове ім'я, без перезапуску: MDNS.end() + begin() поспіль (кілька announce одразу, напр.
// `service ftp start; service web start`) звільняли таймер mDNS, поки той ще оброблявся -> panic у esp_timer
bool begin(const std::string& hostname) {
    Lk g;
    if (on) {
        if (hostname != name) {
            mdns_hostname_set(hostname.c_str());
            mdns_instance_name_set(hostname.c_str());
            name = hostname;
            os::log("[mdns] %s.local\n", hostname.c_str());
        }
        return true;
    }
    on = MDNS.begin(hostname.c_str());
    if (on) {
        MDNS.setInstanceName(hostname.c_str());
        name = hostname;
    }
    os::log("[mdns] %s.local %s\n", hostname.c_str(), on ? "ok" : "failed");
    return on;
}

void end() {
    Lk g;
    if (on)
        MDNS.end();
    on = false;
}

void addService(const char* service, const char* proto, uint16_t port) {
    Lk g;
    if (!on)
        return;
    if (mdns_service_exists(service, proto, nullptr))
        mdns_service_port_set(service, proto, port);
    else
        MDNS.addService(service, proto, port);
}

void removeService(const char* service, const char* proto) {
    Lk g;
    if (on && mdns_service_exists(service, proto, nullptr))
        mdns_service_remove(service, proto);
}

bool running() {
    return on;
}

} // namespace mdns
} // namespace nilka
#endif
