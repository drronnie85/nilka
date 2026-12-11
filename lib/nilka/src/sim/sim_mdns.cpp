#ifdef NILKA_SIM
#include "../mdns_svc.h"
#include "../os.h"

namespace nilka {
namespace mdns {

namespace {
bool on = false;
}

bool begin(const std::string& hostname) {
    on = true;
    os::log("[mdns] %s.local (sim — не оголошується)\n", hostname.c_str());
    return true;
}
void end() {
    on = false;
}
void addService(const char*, const char*, uint16_t) {
}
void removeService(const char*, const char*) {
}
bool running() {
    return on;
}

} // namespace mdns
} // namespace nilka
#endif
