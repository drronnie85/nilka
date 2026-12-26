#pragma once
// Звук на Bluetooth-аудіопристрій (колонка, навушники) через співпроцесор (Knob: ESP32 з прошивкою btbridge/, UART до S3).
// Плата вмикає NILKA_HAS_BTAUDIO і піни NILKA_BTLINK_*; supported() — плата з мостом; available() — міст відповів (на
// співпроцесорі саме btbridge, а не заводська прошивка). Поки state() == Streaming, мікшер audio віддає звук сюди замість I2S.
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace nilka {
namespace btaudio {

enum class State : uint8_t { Idle, Connecting, Connected, Streaming };

struct Device {
    std::string addr; // "aa:bb:cc:dd:ee:ff"
    std::string name;
    int rssi;
};

bool supported(); // плата з мостом (NILKA_HAS_BTAUDIO): пункт у налаштуваннях є, навіть коли міст мовчить
bool available();
void begin();
// Вимкнений — без таска й UART (~4,6 КБ внутрішньої RAM), звук — на динамік; зберігається. Міст мовчить PROBE_MS після
// вмикання — теж вимикається сам, до наступного старту чи setEnabled(true).
bool enabled();
void setEnabled(bool on);

State state();
const char* stateName(State s);
std::string peer(); // адреса пристрою (поточного або останньої); "" — немає
std::string peerName();

void scan(); // ~10 с; результати — devices()
bool scanning();
std::vector<Device> devices();
uint32_t revision(); // змінюється при будь-якій зміні стану/списку — для UI

void connect(const std::string& addr, const std::string& name);
void connectLast();
void disconnect();
void forget();

// Для мікшера: скільки байт PCM (44100, стерео, 16 біт) можна передати зараз, і передати
size_t credit();
void writePcm(const int16_t* lr, size_t frames);

} // namespace btaudio
} // namespace nilka
