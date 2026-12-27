#pragma once
// Звук: I2S-вихід (ЦАП/підсилювач) з мікшером на кілька голосів.
// Плата вмикає його NILKA_HAS_AUDIO і пінами NILKA_I2S_*; без нього available() == false, решта — no-op.
// Вихід — 44100 Гц стерео 16 біт. Голоси: звуки (PCM, цілком у PSRAM), потоки (декодуються на льоту окремим таском
// "audio feed" у кільцевий буфер — музика: MP3, MOD, MIDI, довгі WAV) і тони (генератор хвиль).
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
    uint8_t* adpcm = nullptr; // замість data: без PSRAM короткий звук стиснуто (IMA ADPCM, моно, 4 біти на кадр)
    uint32_t frames = 0;
    uint32_t rate = RATE;
    uint8_t channels = 1;
    std::string path; // без PSRAM, довгий: у пам'яті немає, play() читає файл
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
// Будь-який підтримуваний формат, декодований цілком (для коротких звуків; не довше LOAD_MAX_SECONDS)
constexpr int LOAD_MAX_SECONDS = 20;
SoundPtr load(const std::string& path, std::string* error = nullptr);

// Потокове джерело (декодер). read() викликається з таску "audio feed" (може читати файл).
class Stream {
public:
    virtual ~Stream() = default;
    virtual uint32_t rate() const = 0;
    virtual size_t read(int16_t* lr, size_t frames) = 0; // стерео; 0 — кінець
    virtual bool rewind() {
        return false;
    }
    virtual bool light() const { // просто читає файл: досить малого буфера й стека
        return false;
    }
    virtual float duration() const { // с; 0 — невідомо
        return 0;
    }
};
using StreamPtr = std::unique_ptr<Stream>;

// За розширенням: .wav .mp3 .mod .mid/.midi
StreamPtr openStream(const std::string& path, std::string* error = nullptr);
bool isAudioPath(const std::string& path);
StreamPtr openWavStream(const std::string& path, std::string* error);
StreamPtr openMp3Stream(const std::string& path, std::string* error);
StreamPtr openModStream(const std::string& path, std::string* error);
StreamPtr openMidiStream(const std::string& path, std::string* error);

Voice play(const SoundPtr& s, const PlayOptions& o = {});
// ms == 0 — доки не зупинять
Voice tone(float freq, uint32_t ms, Wave w = Wave::Square, int volume = 50);
// Змінити частоту тону, що грає (без клацання); false — голос уже не грає
bool setFreq(Voice v, float freq);
Voice playStream(StreamPtr s, const PlayOptions& o = {});
Voice playFile(const std::string& path, const PlayOptions& o = {}, std::string* error = nullptr); // openStream + playStream
void setPaused(Voice v, bool paused);
bool paused(Voice v);
void setVoiceVolume(Voice v, int volume);
float position(Voice v); // с від початку (потоки; для звуків — теж)
float duration(Voice v); // с; 0 — невідомо
// Останні n семплів виходу (моно, після гучності) — для осцилографа; повертає скільки скопійовано
int scope(int16_t* out, int n);
void stop(Voice v);
void stopAll(); // крім системних голосів (markSystem)
void markSystem(Voice v); // системний звук ОС: stopAll (кінець скрипта) його не обриває
bool playing(Voice v);
bool anyPlaying();
bool outputActive(); // вихід працює (щось звучить або щойно замовкло); з будь-якого таску
bool streaming(); // грає потік не на паузі (музика) — системні звуки тоді мовчать

// Лише для налагодження плат із перемикачем джерела звуку (Knob: CH445P, GPIO0)
void setRoute(bool level);

} // namespace audio
} // namespace nilka
