#pragma once
// BLE-спостерігач: сирі рекламні пакети всіх пристроїв навколо (сканер, детектор трекерів). Працює на тому самому
// стеку NimBLE, що й Bluetooth-клавіатура (blekbd_esp.cpp): стек піднімається на старті, лише коли ввімкнено
// prefs "blekbd" on (~36 КБ внутрішньої RAM), тож вмикати й вимикати — з перезапуском (blekbd::setEnabled).
// Розбір AD-структур (ім'я, виробник, сервіси) — у Lua. Потокобезпечно. ESP — blekbd_esp.cpp, sim — sim/sim_blekbd.cpp.
#include <cstdint>
#include <string>
#include <vector>

namespace nilka {
namespace ble {

struct Advert {
    std::string addr; // "AA:BB:CC:DD:EE:FF"
    bool random = false; // випадкова адреса (телефони, трекери міняють її час від часу)
    int rssi = 0; // дБм, останній пакет
    uint32_t first = 0, last = 0; // os::millis() першого й останнього пакета
    uint32_t count = 0; // пакетів
    std::string adv, rsp; // сирі дані: реклама / відповідь на запит (AD-структури, до 31 байта)
};

bool available(); // є BLE на цій платі
bool running(); // стек піднято (ввімкнено й перезапущено)
// Слухати ще ms (кожен виклик продовжує; 0 — зупинити). Поки слухаємо, збережена клавіатура не перепідключається
// (з'єднана — лишається). false — стек не працює
bool observe(uint32_t ms);
bool observing();
std::vector<Advert> adverts(uint32_t withinMs = 0); // бачені за останні withinMs (0 — усі, до 128)
void clear();

} // namespace ble
} // namespace nilka
