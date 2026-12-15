#include "network.h"

#include <stdio.h>

#include <lvgl.h>

#include "services/ftp/ftp.h"
#include "services/ssh/ssh.h"
#include "services/telnet/telnet.h"
#include "services/web/web.h"
#include "system/notify.h"

namespace network {

namespace {

using nilka::os::log;
namespace wifi = nilka::wifi;
namespace prefs = nilka::prefs;

const char* NS = "wifi"; // простір prefs: enabled, last (SSID), p<хеш SSID> (пароль)

constexpr uint32_t POLL_MS = 500;
constexpr uint32_t RETRY_MIN_MS = 5000;
constexpr uint32_t RETRY_MAX_MS = 60000;

nilka::os::RecursiveMutex& mtx() {
    static nilka::os::RecursiveMutex m;
    return m;
}

struct Guard {
    Guard() {
        mtx().lock();
    }
    ~Guard() {
        mtx().unlock();
    }
};

// Стан під м'ютексом
bool pending = false; // чекаємо результату connect(): тоді збережемо пароль
std::string pendingSsid, pendingPass;
bool userDisconnected = false;
int holds = 0;
uint32_t retryAt = 0;
uint32_t retryDelay = RETRY_MIN_MS;
bool started = false;

// Ключ NVS — до 15 символів, а SSID до 32 байт: беремо хеш (FNV-1a)
std::string passKey(const std::string& ssid) {
    uint32_t h = 2166136261u;
    for (unsigned char c : ssid)
        h = (h ^ c) * 16777619u;
    char buf[12];
    snprintf(buf, sizeof(buf), "p%08x", unsigned(h));
    return buf;
}

std::string savedPassword(const std::string& ssid) {
    // Відкриті мережі теж «збережені»: значення — порожній рядок, тому дивимось на has()
    return prefs::getString(NS, passKey(ssid).c_str(), "");
}

void tick() {
    Guard g;
    const wifi::State st = wifi::state();

    if (pending) {
        if (st == wifi::State::Connected && wifi::ssid() == pendingSsid) {
            prefs::putString(NS, passKey(pendingSsid).c_str(), pendingPass);
            prefs::putString(NS, "last", pendingSsid);
            log("[network] saved %s\n", pendingSsid.c_str());
            pending = false;
        } else if (st == wifi::State::Disconnected || st == wifi::State::Off) {
            pending = false; // не вдалося — нічого не зберігаємо
        }
    }

    if (st == wifi::State::Connected) {
        retryDelay = RETRY_MIN_MS;
        return;
    }

    // Автопідключення до останньої мережі
    if (st != wifi::State::Disconnected || pending || userDisconnected || holds > 0)
        return;
    const uint32_t now = nilka::os::millis();
    if (int32_t(now - retryAt) < 0)
        return;
    const std::string last = prefs::getString(NS, "last", "");
    if (last.empty() || !isSaved(last))
        return;
    log("[network] auto-connect to %s\n", last.c_str());
    wifi::connect(last, savedPassword(last));
    retryAt = now + retryDelay;
    retryDelay = retryDelay * 2 > RETRY_MAX_MS ? RETRY_MAX_MS : retryDelay * 2;
}

void task(void*) {
    wifi::State prev = wifi::State::Off;
    for (;;) {
        tick();
        // Поза Guard (ui::notify бере ui::Lock — не тримати два м'ютекси разом)
        const wifi::State st = wifi::state();
        if (st != wifi::State::Connected && prev == wifi::State::Connected)
            nilka::mdns::end();
        if (st == wifi::State::Connected && prev != wifi::State::Connected) {
            nilka::timesync::start(); // годинник — щойно з'явилась мережа
            announce();
            ui::notify(std::string(LV_SYMBOL_WIFI " ") + wifi::ssid());
            nilka::os::log("[mem] wifi up    RAM %u KB free\n", unsigned(nilka::sys::freeHeap() / 1024));
        }
        prev = st;
        nilka::os::sleepMs(POLL_MS);
    }
}

} // namespace

void begin() {
    Guard g;
    if (started)
        return;
    started = true;
    wifi::setHostname(prefs::getString(NS, "host", ""));
    wifi::setTxPower(prefs::getInt(NS, "txpower", 0));
    if (prefs::getInt(NS, "enabled", 0))
        wifi::setEnabled(true);
    nilka::os::startTask("network", task, nullptr, 4096, 1, -1);
}

void setEnabled(bool on) {
    if (!nilka::os::requireRoot("wifi enable"))
        return;
    Guard g;
    prefs::putInt(NS, "enabled", on ? 1 : 0);
    wifi::setEnabled(on);
    pending = false;
    userDisconnected = false;
    retryAt = 0;
    retryDelay = RETRY_MIN_MS;
}

bool validHostname(const std::string& name) {
    if (name.size() > 32 || (!name.empty() && (name.front() == '-' || name.back() == '-')))
        return false;
    for (char c : name)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-'))
            return false;
    return true;
}

bool setHostname(const std::string& name) {
    if (!validHostname(name) || !nilka::os::requireRoot("hostname"))
        return false;
    prefs::putString(NS, "host", name);
    wifi::setHostname(name);
    announce();
    return true;
}

void setTxPower(int q) {
    if (!nilka::os::requireRoot("wifi txpower"))
        return;
    prefs::putInt(NS, "txpower", q);
    wifi::setTxPower(q);
}

int txPower() {
    return prefs::getInt(NS, "txpower", 0);
}

void announce() {
    if (wifi::state() != wifi::State::Connected)
        return;
    nilka::mdns::begin(wifi::hostname());
    // Вимкнені — прибрати (mDNS більше не перезапускається, тож старі сервіси лишились би)
    if (telnet::enabled())
        nilka::mdns::addService("_telnet", "_tcp", telnet::PORT);
    else
        nilka::mdns::removeService("_telnet", "_tcp");
    if (ssh::enabled())
        nilka::mdns::addService("_ssh", "_tcp", ssh::PORT);
    else
        nilka::mdns::removeService("_ssh", "_tcp");
    if (ftp::enabled())
        nilka::mdns::addService("_ftp", "_tcp", ftp::PORT);
    else
        nilka::mdns::removeService("_ftp", "_tcp");
    if (web::enabled() && web::port())
        nilka::mdns::addService("_http", "_tcp", uint16_t(web::port()));
    else
        nilka::mdns::removeService("_http", "_tcp");
}

bool enabled() {
    return wifi::enabled();
}

void connect(const std::string& ssid, const std::string& password) {
    if (!nilka::os::requireRoot("wifi connect"))
        return;
    Guard g;
    pending = true;
    pendingSsid = ssid;
    pendingPass = password;
    userDisconnected = false;
    retryDelay = RETRY_MIN_MS;
    wifi::connect(ssid, password);
}

bool connectSaved(const std::string& ssid) {
    Guard g;
    if (!isSaved(ssid))
        return false;
    connect(ssid, savedPassword(ssid));
    return true;
}

void disconnect() {
    if (!nilka::os::requireRoot("wifi disconnect"))
        return;
    Guard g;
    pending = false;
    userDisconnected = true;
    wifi::disconnect();
}

bool isSaved(const std::string& ssid) {
    return prefs::has(NS, passKey(ssid).c_str());
}

void forget(const std::string& ssid) {
    if (!nilka::os::requireRoot("wifi forget"))
        return;
    Guard g;
    prefs::remove(NS, passKey(ssid).c_str());
    if (prefs::getString(NS, "last", "") == ssid)
        prefs::remove(NS, "last");
    if (wifi::ssid() == ssid && wifi::state() != wifi::State::Off)
        disconnect();
}

void holdAutoConnect(bool hold) {
    Guard g;
    holds += hold ? 1 : -1;
    if (holds < 0)
        holds = 0;
}

} // namespace network
