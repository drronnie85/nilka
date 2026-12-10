#pragma once
// Звук: I2S-вихід (ЦАП/підсилювач) з мікшером на кілька голосів.
// Плата вмикає його NILKA_HAS_AUDIO і пінами NILKA_I2S_*; без нього available() == false, решта — no-op.
// Вихід — 44100 Гц стерео 16 біт. Голоси: звуки (PCM з WAV, у PSRAM) і тони (генератор хвиль).
// Потокобезпечно: викликати можна з будь-якого таску.
#include <cstdint>
#include <memory>
#include <string>

namespace nilka {
namespace audio {

constexpr uint32_t RATE = 44100;
constexpr int VOICES = 8; // одночасно; новий голос понад це витісняє найстаріший

enum class Wave : uint8_t { Square, Sine, Triangle, Saw, Noise };

// PCM 16 біт (моно або стерео, кадри підряд). Дані — у PSRAM.
struct Sound {
    int16_t* data = nullptr;
    uint32_t frames = 0;
    uint32_t rate = RATE;
    uint8_t channels = 1;
    ~Sound();
    float seconds() const {
        return rate ? float(frames) / float(rate) : 0;
    }
};
using SoundPtr = std::shared_ptr<Sound>;
using Voice = uint32_t; // 0 — нічого не грає

struct PlayOptions {
    int volume = 100; // 0..100
    bool loop = false;
    float speed = 1; // 2 — удвічі швидше й вище
};

bool available();
void begin();

// Загальна гучність 0..100 (системне налаштування)
int volume();
void setVolume(int v);

// WAV: PCM 8/16 біт, моно/стерео, будь-яка частота (перераховується при відтворенні)
SoundPtr loadWav(const std::string& path, std::string* error = nullptr);

Voice play(const SoundPtr& s, const PlayOptions& o = {});
// ms == 0 — доки не зупинять
Voice tone(float freq, uint32_t ms, Wave w = Wave::Square, int volume = 50);
// Змінити частоту тону, що грає (без клацання); false — голос уже не грає
bool setFreq(Voice v, float freq);
void stop(Voice v);
void stopAll();
bool playing(Voice v);
bool anyPlaying();

// Лише для налагодження плат із перемикачем джерела звуку (Knob: CH445P, GPIO0)
void setRoute(bool level);

} // namespace audio
} // namespace nilka
