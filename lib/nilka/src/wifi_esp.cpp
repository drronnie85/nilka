#ifndef NILKA_SIM
#include <WiFi.h>
#include <esp_heap_caps.h>
#include <esp_mac.h>
#include <esp_wifi.h>

#include <algorithm>
#include <atomic>
#include <set>

#include "config.h"
#include "os.h"
#include "wifi_sta.h"

#if NILKA_LITE
// Без PSRAM: Arduino просить 32+32 динамічних буфери й A-MPDU — менше буферів, повільніше, зате десятки КБ лишаються
extern "C" {
esp_err_t __real_esp_wifi_init(const wifi_init_config_t* config);
esp_err_t __wrap_esp_wifi_init(const wifi_init_config_t* config) {
    wifi_init_config_t c = *config;
    c.static_rx_buf_num = 5;
    c.dynamic_rx_buf_num = 8;
    c.dynamic_tx_buf_num = 8;
    c.mgmt_sbuf_num = 6;
    c.ampdu_rx_enable = 0;
    c.ampdu_tx_enable = 0;
    c.rx_ba_win = 0;
    const uint32_t before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    const esp_err_t e = __real_esp_wifi_init(&c);
    nilka::os::log("[mem] wifi init took %u KB\n", unsigned(before - heap_caps_get_free_size(MALLOC_CAP_INTERNAL)) / 1024);
    return e;
}
}
#endif

namespace nilka {
namespace wifi {

namespace {

std::atomic<State> st{State::Off};
std::atomic<Error> err{Error::None};
std::atomic<bool> attempting{false}; // connect() викликано, IP ще не отримали
bool eventsHooked = false;
std::string curSsid, curIp;

os::RecursiveMutex& mtx() {
    static os::RecursiveMutex m;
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

Error errorFor(uint8_t reason) {
    switch (reason) {
        case WIFI_REASON_AUTH_FAIL:
        case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
        case WIFI_REASON_HANDSHAKE_TIMEOUT:
        case WIFI_REASON_MIC_FAILURE:
            return Error::WrongPassword;
        case WIFI_REASON_NO_AP_FOUND:
            return Error::NotFound;
        default:
            return Error::Failed;
    }
}

const char* securityName(wifi_auth_mode_t m) {
    switch (m) {
        case WIFI_AUTH_OPEN:
            return "Open";
        case WIFI_AUTH_WEP:
            return "WEP";
        case WIFI_AUTH_WPA_PSK:
            return "WPA";
        case WIFI_AUTH_WPA2_PSK:
            return "WPA2";
        case WIFI_AUTH_WPA_WPA2_PSK:
            return "WPA/WPA2";
        case WIFI_AUTH_WPA2_ENTERPRISE:
            return "WPA2 Enterprise";
        case WIFI_AUTH_WPA3_PSK:
            return "WPA3";
        case WIFI_AUTH_WPA2_WPA3_PSK:
            return "WPA2/WPA3";
        default:
            return "Other";
    }
}

// Викликається з таску подій WiFi
void onEvent(arduino_event_id_t event, arduino_event_info_t info) {
    switch (event) {
        case ARDUINO_EVENT_WIFI_STA_GOT_IP: {
            {
                Guard g;
                curIp = WiFi.localIP().toString().c_str();
            }
            attempting = false;
            err = Error::None;
            st = State::Connected;
            os::log("[wifi] connected\n");
            break;
        }
        case ARDUINO_EVENT_WIFI_STA_LOST_IP: {
            {
                Guard g;
                curIp.clear();
            }
            if (st == State::Connected)
                st = State::Connecting;
            break;
        }
        case ARDUINO_EVENT_WIFI_STA_DISCONNECTED: {
            const uint8_t reason = info.wifi_sta_disconnected.reason;
            os::log("[wifi] disconnected, reason %u\n", reason);
            if (st == State::Off)
                break;
            // ASSOC_LEAVE — це ми самі викликали disconnect() (зокрема перед новим begin() у connect())
            if (reason == WIFI_REASON_ASSOC_LEAVE && attempting)
                break;
            {
                Guard g;
                curIp.clear();
            }
            if (reason != WIFI_REASON_ASSOC_LEAVE)
                err = errorFor(reason);
            attempting = false;
            st = State::Disconnected;
            break;
        }
        default:
            break;
    }
}

} // namespace

// Керуючі виклики (setEnabled/connect/...) серіалізуємо окремим м'ютексом, який НЕ береться
// в обробнику подій: WiFi.* може чекати на таск подій, і спільний м'ютекс дав би дедлок.
os::RecursiveMutex& ctl() {
    static os::RecursiveMutex m;
    return m;
}

struct CtlGuard {
    CtlGuard() {
        ctl().lock();
    }
    ~CtlGuard() {
        ctl().unlock();
    }
};

std::string customHost;
int txQuarter = 0;
int holds = 0; // holdRadio: радіо потрібне ESP-NOW
std::atomic<bool> ap{false}; // своя точка доступу

std::string defaultHostname() {
    uint8_t mac[6];
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    char host[20];
    snprintf(host, sizeof(host), "nilka-%02x%02x%02x", mac[3], mac[4], mac[5]);
    return host;
}

void setHostname(const std::string& name) {
    CtlGuard g;
    customHost = name;
}

std::string hostname() {
    CtlGuard g;
    return customHost.empty() ? defaultHostname() : customHost;
}

static void setTxPowerImpl(int q) {
    CtlGuard g;
    txQuarter = q;
    if (st != State::Off && q > 0)
        WiFi.setTxPower(wifi_power_t(q));
}

void setTxPower(int q) {
    os::runInternal([&] { setTxPowerImpl(q); });
}

int txPower() {
    CtlGuard g;
    if (st != State::Off)
        return int(WiFi.getTxPower());
    return txQuarter;
}

static void setEnabledImpl(bool on) {
    CtlGuard g;
    if (on == (st != State::Off))
        return;
    if (on) {
        if (!eventsHooked) {
            WiFi.onEvent(onEvent);
            eventsHooked = true;
        }
        WiFi.setHostname(hostname().c_str());
        WiFi.persistent(false); // креденшели зберігає ОС, не IDF
        WiFi.setAutoReconnect(false); // перепідключенням керує сервіс мережі
        if (!WiFi.mode(WIFI_STA)) { // esp_wifi_init: ESP_ERR_NO_MEM; наступна спроба почне спочатку
            err = Error::NoMemory;
            os::log("[wifi] radio not started: RAM %u KB free, block %u KB\n", unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                    unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024));
            return;
        }
        if (txQuarter > 0)
            WiFi.setTxPower(wifi_power_t(txQuarter));
        if (holds > 0)
            WiFi.setSleep(false);
        err = Error::None;
        st = State::Disconnected;
    } else {
        st = State::Off;
        attempting = false;
        {
            Guard s;
            curIp.clear();
        }
        WiFi.scanDelete();
        if (ap.exchange(false))
            WiFi.softAPdisconnect(true);
        if (holds > 0) {
            WiFi.disconnect(false); // радіо лишається для ESP-NOW
        } else {
            WiFi.disconnect(true);
            WiFi.mode(WIFI_OFF);
        }
    }
}

static void holdRadioImpl(bool on) {
    CtlGuard g;
    holds += on ? 1 : -1;
    if (holds < 0)
        holds = 0;
    if (holds > 0) {
        if (st == State::Off) {
            WiFi.persistent(false);
            WiFi.setAutoReconnect(false);
            WiFi.mode(WIFI_STA);
            if (txQuarter > 0)
                WiFi.setTxPower(wifi_power_t(txQuarter));
        }
        WiFi.setSleep(false);
    } else if (st == State::Off) {
        WiFi.mode(WIFI_OFF);
    } else {
        WiFi.setSleep(true);
    }
}

static bool startApImpl(const std::string& ssid, const std::string& password) {
    CtlGuard g;
    if (st == State::Off)
        return false;
    const int ch = WiFi.channel();
    if (!WiFi.softAP(ssid.c_str(), password.empty() ? nullptr : password.c_str(), ch > 0 ? ch : 1))
        return false;
    WiFi.AP.enableDhcpCaptivePortal(); // телефон сам пропонує відкрити сторінку
    if (txQuarter > 0)
        WiFi.setTxPower(wifi_power_t(txQuarter));
    ap = true;
    return true;
}

bool startAp(const std::string& ssid, const std::string& password) {
    bool ok = false;
    os::runInternal([&] { ok = startApImpl(ssid, password); });
    return ok;
}

void stopAp() {
    os::runInternal([] {
        CtlGuard g;
        if (ap.exchange(false))
            WiFi.softAPdisconnect(true);
    });
}

bool apActive() {
    return ap;
}

std::string apIp() {
    if (!ap)
        return "";
    return WiFi.softAPIP().toString().c_str();
}

void holdRadio(bool on) {
    os::runInternal([&] { holdRadioImpl(on); });
}

void setEnabled(bool on) {
    os::runInternal([&] { setEnabledImpl(on); }); // esp_wifi_init читає NVS (flash)
}

bool enabled() {
    return st != State::Off;
}

bool startScan() {
    if (st == State::Off)
        return false;
    CtlGuard g;
    if (WiFi.scanComplete() == WIFI_SCAN_RUNNING)
        return true;
    WiFi.scanDelete();
    return WiFi.scanNetworks(true, false) == WIFI_SCAN_RUNNING;
}

int scanResult(std::vector<Network>& out) {
    out.clear();
    if (st == State::Off)
        return -2;
    CtlGuard g;
    const int16_t n = WiFi.scanComplete();
    if (n < 0)
        return n == WIFI_SCAN_RUNNING ? -1 : -2;
    std::set<std::string> seen;
    for (int16_t i = 0; i < n; i++) {
        std::string s = WiFi.SSID(i).c_str();
        if (s.empty() || !seen.insert(s).second)
            continue; // приховані й повтори (кілька точок однієї мережі)
        const wifi_auth_mode_t m = WiFi.encryptionType(i);
        out.push_back({s, int8_t(WiFi.RSSI(i)), uint8_t(WiFi.channel(i)), m != WIFI_AUTH_OPEN, securityName(m)});
    }
    // scanNetworks уже сортує за RSSI, але дублікати могли трапитись не в тому порядку
    std::sort(out.begin(), out.end(), [](const Network& a, const Network& b) {
        return a.rssi > b.rssi;
    });
    return int(out.size());
}

static void connectImpl(const std::string& ssid, const std::string& password) {
    if (st == State::Off)
        setEnabled(true);
    if (st == State::Off)
        return; // причина — lastError()
    CtlGuard g;
    {
        Guard s;
        curSsid = ssid;
        curIp.clear();
    }
    err = Error::None;
    attempting = true;
    st = State::Connecting;
    WiFi.disconnect();
    WiFi.begin(ssid.c_str(), password.empty() ? nullptr : password.c_str());
    os::log("[wifi] connecting to %s\n", ssid.c_str());
}

void connect(const std::string& ssid, const std::string& password) {
    os::runInternal([&] { connectImpl(ssid, password); });
}

static void disconnectImpl() {
    if (st == State::Off)
        return;
    CtlGuard g;
    attempting = false;
    err = Error::None;
    st = State::Disconnected;
    WiFi.disconnect();
}

void disconnect() {
    os::runInternal([&] { disconnectImpl(); });
}

State state() {
    return st;
}
Error lastError() {
    return err;
}

std::string ssid() {
    Guard g;
    return curSsid;
}

std::string ip() {
    Guard g;
    return curIp;
}

int8_t rssi() {
    return st == State::Connected ? int8_t(WiFi.RSSI()) : 0;
}

bool ipInfo(IpInfo& out) {
    if (st != State::Connected)
        return false;
    out.ip = WiFi.localIP().toString().c_str();
    out.netmask = WiFi.subnetMask().toString().c_str();
    out.gateway = WiFi.gatewayIP().toString().c_str();
    out.dns = WiFi.dnsIP(0).toString().c_str();
    out.bssid = WiFi.BSSIDstr().c_str();
    out.channel = uint8_t(WiFi.channel());
    return true;
}

} // namespace wifi
} // namespace nilka

#endif // NILKA_SIM
