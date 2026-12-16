#pragma once
// Піни розширення: GPIO / ШІМ / АЦП / I2C / UART — однаково для застосунків, звідки б вони не були:
//   модуль extbridge (ESP32-C3/S3) по ESP-NOW — на будь-якій платі (Knob: інших пінів немає);
//   власні піни плати — роз'єм розширення Лілки (NILKA_EXT_PINS у boards/*.h);
//   симулятор — вигадані модуль і (Лілка) роз'єм (sim/sim_ext.cpp).
// Обидва джерела працюють одночасно. Протокол модуля — docs/ext-protocol.md. Пін — GPIO модуля або GPIO плати | LOCAL;
// для людей і налаштувань — назва: "EXT 4" (модуль), "P3" (підпис на платі) — pinByName/pinName. Перелік дозволених
// задає пристрій: модуль надсилає свій (extbridge/src/board.h), плата — NILKA_EXT_PINS.
// Усі функції потокобезпечні; запити з відповіддю (digitalRead, adcRead, i2cTransfer) блокують до ~0.5 с.
// Налаштування (режими пінів, ШІМ, стеження, шини) запам'ятовуються і повторюються після перепідключення модуля.
#include <stddef.h>
#include <stdint.h>

#include <string>
#include <vector>

namespace nilka {
namespace ext {

constexpr int LOCAL = 0x100; // ознака власних пінів плати в номерах піна, шини й порту
enum class State : uint8_t {
    Off,        // модуль вимкнено (або не сполучено)
    Searching,  // чекаємо модуль
    Connected,  // можна працювати
    Pairing,    // режим сполучення
};

enum Caps : uint8_t { CAP_IN = 1, CAP_OUT = 2, CAP_ADC = 4, CAP_PWM = 8, CAP_STRAP = 16 };
enum class Mode : uint8_t { Input, Output, PullUp, PullDown, OpenDrain };

struct Pin {
    uint8_t gpio;
    uint8_t caps; // Caps
    std::string name; // підпис на платі ("P3", "LED") або ""
};

// Пін у переліку для вибору
struct PinInfo {
    int id; // для функцій нижче
    uint8_t caps;
    std::string name; // "EXT 4", "P3"
    std::string label; // ще й підпис на модулі: "EXT 8 LED"
    std::string used; // чим зайнятий: "uart", "i2c", "pwm", "gpio" або ""
    bool online; // зараз доступний (модуль на зв'язку)
};

struct Info {
    std::string chip; // "esp32c3", "esp32s3", "lilka", "sim"
    std::string firmware;
    std::string mac;
    int i2c = 0, uart = 0; // кількість шин / портів
    std::vector<Pin> pins;
};

struct Event {
    enum Type : uint8_t { PinChange, Adc } type;
    int16_t pin; // з ознакою LOCAL
    uint16_t value; // рівень 0/1 або мВ
    uint64_t time; // micros() хоста, коли сталося
};

// --- керування
bool supported(); // є хоч якесь джерело (ESP-NOW або власні піни)
bool hasLocal(); // у плати є власні піни розширення
void begin(); // з nilka::begin(): читає налаштування, запускає модуль, якщо ввімкнено

void setEnabled(bool on); // модуль (зберігається); без сполучення — Off
bool enabled();
State state();
bool ready(int id = 0); // можна працювати: модуль на зв'язку; id з LOCAL — власні піни (завжди, якщо є)
const char* toString(State s);

bool paired();
std::string pairedMac();
void startPairing(); // 60 с; на модулі — утримати BOOT 2 с (новий модуль — сам)
void stopPairing();
// Скільки разів сполучення вдалося (з запуску) — щоб відрізнити успіх від тайм-ауту
uint32_t pairingCount();
void forget();
struct LinkStats {
    uint32_t sent, resent, received, dropped;
    uint32_t rttUs; // найкращий RTT за останні ~4 с
    int channel;
};
LinkStats stats();

bool info(Info& out); // модуль; false — немає зв'язку
// Усі дозволені піни плати й модуля, що вміють need (Caps); модуль не на зв'язку — останній відомий перелік
std::vector<PinInfo> pins(uint8_t need = 0);
int pinByName(const std::string& name); // "P3", "EXT 4", "ext4", "LED", "4" (модуль); -1 — немає такого
std::string pinName(int id);
uint64_t micros(); // годинник хоста для міток часу (digitalWrite at, Event::time)
const char* lastError(); // остання помилка (модуля або зв'язку)

// --- піни. false / -1 — немає зв'язку або помилка (lastError).
bool pinMode(int pin, Mode m, int value = 0);
bool digitalWrite(int pin, int value, uint64_t at = 0); // at — micros() хоста; 0 — зараз
int digitalRead(int pin);
bool watch(int pin, int debounceMs = 10); // події PinChange; 0 — перестати
bool pwm(int pin, uint32_t freq, float duty, uint64_t at = 0); // duty 0..1; freq 0 — вимкнути
int adcRead(int pin); // мВ
bool adcStream(int pin, int periodMs); // події Adc; 0 — стоп
bool pollEvent(Event& e); // неблокуюче

// --- I2C. Результат transfer: 0 — ок; 2 — NACK адреси, 3 — NACK даних, 4..6 — помилка; -1 — немає зв'язку
// Шину / порт обирає ОС (перший вільний на тому пристрої, де піни); ті самі піни — та сама шина. -1 — помилка
int i2cOpen(int sda, int scl, uint32_t freq = 100000);
void i2cEnd(int bus);
int i2cTransfer(int bus, uint8_t addr, const uint8_t* wr, size_t wn, uint8_t* rd, size_t rn);
std::vector<uint8_t> i2cScan(int bus);

// --- UART. cfg — біти 0-1: біти даних - 5; 2-3: парність (1 even, 2 odd); 4: 2 стоп-біти (8N1 = 3)
int uartOpen(int rx, int tx, uint32_t baud, uint8_t cfg = 3); // rx/tx -1 — не потрібен; -> порт або -1
void uartEnd(int port);
size_t uartWrite(int port, const uint8_t* data, size_t n);
size_t uartAvailable(int port);
size_t uartRead(int port, uint8_t* buf, size_t n);

void shutdown(); // усі піни — входи, шини закрити, налаштування забути

} // namespace ext
} // namespace nilka
