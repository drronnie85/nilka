#pragma once
// WiFi (станція): радіо, асинхронне сканування, підключення, стан.
// ESP — Arduino WiFi; симулятор — вигадані мережі (sim/sim_wifi.cpp).
// Політика (збережені паролі, автопідключення) — не тут, а в сервісі мережі ОС.
// Усі функції потокобезпечні й неблокуючі.
#include <stdint.h>

#include <string>
#include <vector>

namespace nilka {
namespace wifi {

enum class State : uint8_t {
    Off, // радіо вимкнено
    Disconnected, // увімкнено, не підключено
    Connecting,
    Connected, // є IP
};

enum class Error : uint8_t {
    None,
    WrongPassword,
    NotFound, // мережу не видно
    Failed, // інше
    NoMemory, // радіо не ввімкнулось: бракує внутрішньої RAM (стан лишається Off)
};

struct Network {
    std::string ssid;
    int8_t rssi;
    uint8_t channel;
    bool secure;
    const char* security; // "Open", "WPA2", ...
};

void setEnabled(bool on); // увімкнути/вимкнути радіо (за замовчуванням вимкнено)
bool enabled();

// Сканування: startScan() запускає, scanResult() повертає -1 поки триває, -2 якщо помилка/не запускалось,
// інакше кількість мереж (без прихованих і дублікатів SSID, від найсильнішої)
bool startScan();
int scanResult(std::vector<Network>& out);

void connect(const std::string& ssid, const std::string& password);
void disconnect();

State state();
Error lastError(); // причина останнього невдалого підключення
std::string ssid(); // поточна (або та, до якої підключаємось)
std::string ip();
int8_t rssi();
struct IpInfo {
    std::string ip, netmask, gateway, dns, bssid;
    uint8_t channel = 0;
};
bool ipInfo(IpInfo& out); // false — не підключено

// Своя точка доступу поруч зі станцією (налаштування WiFi без екрана: services/portal). Радіо має бути ввімкнене.
// Канал один на двох: коли станція підключається, точка переходить на її канал. password — від 8 символів, "" — відкрита.
bool startAp(const std::string& ssid, const std::string& password);
void stopAp();
bool apActive();
std::string apIp(); // "192.168.4.1"; "" — вимкнена

// 0..3 (для іконки)
inline int bars(int8_t rssi) {
    return rssi >= -55 ? 3 : rssi >= -67 ? 2 : rssi >= -78 ? 1 : 0;
}

// Ім'я в мережі (DHCP, mDNS): за замовчуванням "nilka-xxxxxx" (кінець MAC — різне на кожному пристрої).
// Діє з наступного увімкнення радіо.
void setHostname(const std::string& name); // "" — за замовчуванням
std::string hostname();
std::string defaultHostname();
// Потужність передавача, чверті дБм (8..84 = 2..21 дБм; 0 — за замовчуванням ядра). Діє одразу.
void setTxPower(int quarterDbm);
int txPower();

// Тримати радіо увімкненим (ESP-NOW модуля розширення): навіть із вимкненим WiFi лишається режим STA без підключення,
// сон радіо вимкнено (інакше прийом із затримкою до сотень мс). Лічильник: кожен holdRadio(true) — свій holdRadio(false).
void holdRadio(bool on);

const char* toString(State s);
const char* toString(Error e);

} // namespace wifi
} // namespace nilka
