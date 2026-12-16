#ifdef NILKA_SIM
// WiFi симулятора: вигадані мережі, сканування й підключення із затримкою.
//   "nilka-home"  — пароль "password"
//   "Coffee Free" — відкрита
//   інші захищені — будь-який пароль дає «Wrong password»
#include <mutex>

#include "../os.h"
#include "../wifi_sta.h"

namespace nilka {
namespace wifi {

namespace {

constexpr uint32_t SCAN_MS = 1500;
constexpr uint32_t CONNECT_MS = 1500;

const Network FAKE[] = {
    {"nilka-home", -48, 6, true, "WPA2"},
    {"Coffee Free", -60, 1, false, "Open"},
    {"TP-Link_5A1C", -66, 11, true, "WPA2"},
    {"Kyivstar-2G", -71, 3, true, "WPA/WPA2"},
    {"Neighbor's network with a really long name", -80, 9, true, "WPA3"},
    {"DIRECT-xy-Printer", -86, 6, true, "WPA2"},
};

std::recursive_mutex mtx;
State st = State::Off;
Error err = Error::None;
bool scanning = false, scanned = false;
uint32_t scanStart = 0;
uint32_t connectStart = 0;
std::string curSsid, curPass, curIp;

// Ліниво «просуваємо» підключення за часом (без окремого потоку)
void update() {
    if (st != State::Connecting || os::millis() - connectStart < CONNECT_MS)
        return;
    const Network* n = nullptr;
    for (const Network& f : FAKE)
        if (f.ssid == curSsid)
            n = &f;
    if (!n) {
        err = Error::NotFound;
        st = State::Disconnected;
    } else if (n->secure && !(curSsid == "nilka-home" && curPass == "password")) {
        err = Error::WrongPassword;
        st = State::Disconnected;
    } else {
        err = Error::None;
        curIp = "192.168.1.42";
        st = State::Connected;
    }
    os::log("[sim wifi] %s -> %s\n", curSsid.c_str(), toString(st == State::Connected ? Error::None : err));
}

} // namespace

std::string customHost;
int txQuarter = 0;

std::string defaultHostname() {
    return "nilka-sim";
}

void setHostname(const std::string& name) {
    std::lock_guard<std::recursive_mutex> l(mtx);
    customHost = name;
}

std::string hostname() {
    std::lock_guard<std::recursive_mutex> l(mtx);
    return customHost.empty() ? defaultHostname() : customHost;
}

void setTxPower(int q) {
    std::lock_guard<std::recursive_mutex> l(mtx);
    txQuarter = q;
}

int txPower() {
    std::lock_guard<std::recursive_mutex> l(mtx);
    return txQuarter ? txQuarter : 78;
}

void holdRadio(bool) {} // у симуляторі «радіо» модуля розширення — вигадане (sim_ext.cpp)

bool apOn = false; // точка доступу — лише прапорець: сторінка слухає 127.0.0.1

bool startAp(const std::string& ssid, const std::string&) {
    std::lock_guard<std::recursive_mutex> l(mtx);
    if (st == State::Off)
        return false;
    os::log("[sim wifi] AP %s\n", ssid.c_str());
    return apOn = true;
}

void stopAp() {
    std::lock_guard<std::recursive_mutex> l(mtx);
    apOn = false;
}

bool apActive() {
    std::lock_guard<std::recursive_mutex> l(mtx);
    return apOn;
}

std::string apIp() {
    return apActive() ? "127.0.0.1" : "";
}

void setEnabled(bool on) {
    std::lock_guard<std::recursive_mutex> l(mtx);
    if (on == (st != State::Off))
        return;
    st = on ? State::Disconnected : State::Off;
    err = Error::None;
    scanning = scanned = false;
    curIp.clear();
    apOn = apOn && on;
}

bool enabled() {
    std::lock_guard<std::recursive_mutex> l(mtx);
    return st != State::Off;
}

bool startScan() {
    std::lock_guard<std::recursive_mutex> l(mtx);
    if (st == State::Off)
        return false;
    if (!scanning) {
        scanning = true;
        scanned = false;
        scanStart = os::millis();
    }
    return true;
}

int scanResult(std::vector<Network>& out) {
    std::lock_guard<std::recursive_mutex> l(mtx);
    out.clear();
    if (st == State::Off)
        return -2;
    if (scanning && os::millis() - scanStart >= SCAN_MS) {
        scanning = false;
        scanned = true;
    }
    if (scanning)
        return -1;
    if (!scanned)
        return -2;
    out.assign(std::begin(FAKE), std::end(FAKE));
    return int(out.size());
}

void connect(const std::string& ssid, const std::string& password) {
    std::lock_guard<std::recursive_mutex> l(mtx);
    st = State::Connecting;
    err = Error::None;
    curSsid = ssid;
    curPass = password;
    curIp.clear();
    connectStart = os::millis();
}

void disconnect() {
    std::lock_guard<std::recursive_mutex> l(mtx);
    if (st == State::Off)
        return;
    st = State::Disconnected;
    err = Error::None;
    curIp.clear();
}

State state() {
    std::lock_guard<std::recursive_mutex> l(mtx);
    update();
    return st;
}

Error lastError() {
    std::lock_guard<std::recursive_mutex> l(mtx);
    update();
    return err;
}

std::string ssid() {
    std::lock_guard<std::recursive_mutex> l(mtx);
    return curSsid;
}

std::string ip() {
    std::lock_guard<std::recursive_mutex> l(mtx);
    update();
    return curIp;
}

int8_t rssi() {
    std::lock_guard<std::recursive_mutex> l(mtx);
    for (const Network& f : FAKE)
        if (st == State::Connected && f.ssid == curSsid)
            return f.rssi;
    return 0;
}

bool ipInfo(IpInfo& out) {
    std::lock_guard<std::recursive_mutex> l(mtx);
    update();
    for (const Network& f : FAKE) {
        if (st == State::Connected && f.ssid == curSsid) {
            out = {curIp, "255.255.255.0", "192.168.1.1", "192.168.1.1", "02:00:00:00:00:01", f.channel};
            return true;
        }
    }
    return false;
}

} // namespace wifi
} // namespace nilka

#endif // NILKA_SIM
