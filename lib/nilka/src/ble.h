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

// Передавач реклами — щоб перевіряти детектор спаму. Байти дає застосунок (ядро нічого не зашиває); зі справжніми
// відбитками спаму викликає спливайки сполучення на телефонах поруч, тож це керований тест, не для людних місць.
// На кожен пакет — нова випадкова адреса (підпис спаму). ads — список сирих AD-даних (кожен ≤ 31 байт), шлються по
// колу що intervalMs; порожній список — стоп. Поки передаємо, клавіатура й спостерігач на цьому пристрої паузяться
// (перевіряти детектор — на другому пристрої). false — стек не працює.
bool advertise(const std::vector<std::string>& ads, uint32_t intervalMs);
bool advertising();

// HID-пристрій: nilka — BLE-клавіатура (і мультимедійні клавіші) для комп'ютера чи телефона. GATT-сервіс HID
// зареєстровано зі стеком завжди; поки ввімкнено (start) і нікого не підключено — сполучна реклама (з публічною адресою).
// Сполучитись може будь-хто поруч, поки ввімкнено: комп'ютер з клавіатурою попросить код (passkey), телефон — ні.
// Ключі — серед тих самих 3 записів NimBLE, що й у Bluetooth-клавіатури (переповнення витісняє найстаріший). Реклама
// займає той самий слот, що й передавач (advertise): разом не працюють, start спиняє передавач.
namespace hid {

enum class State { Off, Advertising, Connected, Ready }; // Ready — шифровано й підписано на клавіші: можна друкувати
const char* stateName(State s);

struct Status {
    State state = State::Off;
    std::string peer; // адреса комп'ютера
    int passkey = -1; // сполучення: ці 6 цифр набрати на комп'ютері
    uint8_t leds = 0; // від комп'ютера: 1 Num Lock, 2 Caps Lock, 4 Scroll Lock
    uint32_t revision = 0;
};

bool start(const std::string& name); // ім'я в рекламі ("" — "nilka"); false — стек не працює
void stop(); // і розірвати з'єднання
Status status();
// Звіт клавіатури: модифікатори (біти як у звіті HID: 1 LCtrl, 2 LShift, 4 LAlt, 8 LGui, 0x10.. — праві) і натиснуті
// зараз клавіші (коди USB HID, до 6). Що натиснуто — тримається, доки не прийде наступний звіт. false — не Ready
bool keys(uint8_t mods, const uint8_t* codes, size_t n);
bool consumer(uint16_t usage); // мультимедійна клавіша (Consumer Page, напр. 0xE9 гучніше); 0 — відпущено
bool forget(); // забути всі сполучені комп'ютери (збережену Bluetooth-клавіатуру — ні)

} // namespace hid
} // namespace ble
} // namespace nilka
