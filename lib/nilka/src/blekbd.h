#pragma once
// Bluetooth-клавіатура (BLE HID, «HID over GATT») — джерело nilka::kbd. Одна збережена клавіатура: підключається сама,
// щойно прокинеться. Класичних (BR/EDR) клавіатур ESP32-S3 не вміє.
// BLE тримає ~36 КБ внутрішньої RAM з самого старту, тож резерв є, лише коли функцію ввімкнено: і вмикання, і
// вимикання — з перезапуском (State::Restart). Налаштування — prefs "blekbd" (on, addr, type, name), змінює root.
// ESP — blekbd_esp.cpp (NimBLE), sim — sim/sim_blekbd.cpp. Потокобезпечно.
#include <cstdint>
#include <string>
#include <vector>

namespace nilka {
namespace blekbd {

enum class State { Off, Restart, Idle, Scanning, Waiting, Connecting, Connected }; // Waiting — збережена зараз спить
const char* stateName(State s);

struct Device {
    std::string addr, name;
    int rssi = 0;
};

struct Status {
    State state = State::Off;
    std::string addr, name; // збережена (або та, що сполучається)
    int battery = -1; // %, -1 — невідомо
    int passkey = -1; // сполучення: ці 6 цифр треба набрати на клавіатурі й натиснути Enter
    std::string error; // остання невдача сполучення
    uint32_t revision = 0; // росте з кожною зміною
};

bool available();
bool enabled();
bool setEnabled(bool on); // лише root
void begin();
bool scan(); // 8 с; лише root, як і решта
std::vector<Device> devices();
bool connect(const std::string& addr); // сполучити знайдену (замість збереженої)
bool forget();
Status status();

} // namespace blekbd
} // namespace nilka
