#pragma once
// Мікрофон: 16 кГц моно 16 біт. Плата вмикає його NILKA_HAS_MIC і пінами NILKA_MIC_*; без нього available() == false.
// Залізо працює лише поки хтось слухає (Listener, Recorder): таск "mic" пише у спільне кільце (4 с у PSRAM), слухачів —
// скільки завгодно. Поки active(), статусбар показує червоний мікрофон (system/statusbar).
// Налаштування (prefs "mic", змінює root): enabled — загальний вимикач, gain — підсилення, дБ.
// Потокобезпечно: будь-який таск.
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

namespace nilka {
namespace mic {

constexpr uint32_t RATE = 16000;
constexpr int GAIN_MAX = 48; // дБ
constexpr float SILENCE_DB = -96; // рівні — дБ відносно максимуму (0 — межа); абсолютна тиша

bool available();
bool enabled();
bool setEnabled(bool on); // лише root; вимкнення обриває всіх слухачів
int gain();
bool setGain(int db); // лише root; діє одразу
bool active(); // зараз слухає

struct Level {
    float rms = SILENCE_DB, peak = SILENCE_DB;
};

class Listener {
public:
    ~Listener();
    // До n семплів з місця, де зупинились; чекає не довше timeoutMs. 0 — ще немає, -1 — мікрофон вимкнули
    int read(int16_t* out, int n, uint32_t timeoutMs);
    uint32_t lost() const { // скільки семплів пропущено (читали надто рідко)
        return lost_;
    }
    Listener(const Listener&) = delete;
    Listener& operator=(const Listener&) = delete;

private:
    friend std::unique_ptr<Listener> open(std::string* error);
    Listener() = default;
    uint32_t pos = 0, session = 0, lost_ = 0;
};
using ListenerPtr = std::unique_ptr<Listener>;
ListenerPtr open(std::string* error = nullptr); // nullptr — немає, вимкнено в налаштуваннях, не запустився

// За останні ms (до 1000) / спектр останніх 32 мс: n смуг від 80 Гц до 8 кГц, однакових на слух (логарифмічно), дБ.
// Працює, поки хтось слухає; інакше — тиша
Level level(int ms = 100);
void spectrum(float* out, int n);

// Запис у WAV окремим таском (права на файл — того, хто почав)
struct RecordOptions {
    float maxSeconds = 0; // 0 — доки не зупинять
    float silenceSeconds = 0; // стільки секунд тиші поспіль — кінець; 0 — не зважати
    float threshold = -35; // тихіше за це (rms, дБ) — тиша
};
class Recorder {
public:
    enum class State : uint8_t { Recording, Paused, Done, Error };
    ~Recorder(); // = stop()
    void stop(); // чекає, поки файл дописано
    void pause(bool on);
    State state() const;
    float seconds() const; // записано
    std::string error() const;
    Recorder(const Recorder&) = delete;
    Recorder& operator=(const Recorder&) = delete;
    struct Shared;

private:
    friend std::unique_ptr<Recorder> record(const std::string& path, const RecordOptions& o, std::string* error);
    explicit Recorder(std::shared_ptr<Shared> s);
    std::shared_ptr<Shared> s;
};
std::unique_ptr<Recorder> record(const std::string& path, const RecordOptions& o = {}, std::string* error = nullptr);

// Залізо: ESP — mic_esp.cpp (I2S PDM), симулятор — sim/sim_mic.cpp. Кличе лише таск "mic"
namespace backend {
bool begin();
int read(int16_t* out, int n); // семплів моно; блокує до ~100 мс; < 0 — помилка
void end();
} // namespace backend

} // namespace mic
} // namespace nilka
