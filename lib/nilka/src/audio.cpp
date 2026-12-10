// Мікшер звуку (спільний для ESP і симулятора). Залізо — audio_backend.h: audio_esp.cpp (I2S) / sim/sim_audio.cpp (waveOut).
#include "audio.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "audio_backend.h"
#include "btaudio.h"
#include "config.h"
#include "filesystem.h"
#include "os.h"

namespace nilka {
namespace audio {

Sound::~Sound() {
    free(data);
}

#if NILKA_HAS_AUDIO

namespace {

constexpr int CHUNK = 256; // кадрів за прохід мікшера (~6 мс)
constexpr int ENV_MAX = 1024;
constexpr int ATTACK_STEP = ENV_MAX / int(RATE * 2 / 1000); // 2 мс
constexpr int RELEASE_STEP = ENV_MAX / int(RATE * 6 / 1000); // 6 мс
constexpr int RELEASE_FRAMES = ENV_MAX / RELEASE_STEP;
constexpr uint32_t IDLE_MS = 1000; // скільки тиші до вимкнення виходу

struct Slot {
    Voice id = 0;
    uint32_t order = 0;
    // звук
    SoundPtr sound;
    uint64_t pos = 0, step = 0; // кадри, 32.32
    bool loop = false;
    // тон
    bool isTone = false;
    Wave wave = Wave::Square;
    uint32_t phase = 0, inc = 0;
    uint32_t lfsr = 0xACE1u;
    int32_t noise = 0;
    int64_t remaining = -1; // кадрів до кінця тону; -1 — безкінечно
    // гучність і обвідна
    int gain = 256; // 0..256
    int env = 0;
    bool releasing = false;
};

os::RecursiveMutex* mtx = nullptr;
Slot slots[VOICES];
Voice nextId = 1;
uint32_t nextOrder = 1;
int masterVolume = 70;
int16_t sine[256];

struct Guard {
    Guard() {
        mtx->lock();
    }
    ~Guard() {
        mtx->unlock();
    }
};

int gainOf(int volume) {
    if (volume < 0)
        volume = 0;
    if (volume > 100)
        volume = 100;
    return volume * 256 / 100;
}

uint32_t incOf(float freq) {
    if (freq <= 0)
        return 0;
    return uint32_t(double(freq) * 4294967296.0 / RATE);
}

Slot* find(Voice v) {
    if (!v)
        return nullptr;
    for (Slot& s : slots)
        if (s.id == v)
            return &s;
    return nullptr;
}

// Вільний слот або найстаріший (витісняємо)
Slot& allocSlot() {
    Slot* best = nullptr;
    for (Slot& s : slots) {
        if (!s.id)
            return s;
        if (!best || s.order < best->order)
            best = &s;
    }
    return *best;
}

Voice start(Slot& s) {
    s.id = nextId++;
    if (!nextId)
        nextId = 1;
    s.order = nextOrder++;
    s.releasing = false;
    return s.id;
}

inline int32_t toneSample(Slot& s) {
    const uint32_t p = s.phase;
    const uint32_t next = p + s.inc;
    int32_t v;
    switch (s.wave) {
        case Wave::Square:
            v = p < 0x80000000u ? 24000 : -24000;
            break;
        case Wave::Sine:
            v = sine[p >> 24];
            break;
        case Wave::Triangle: {
            const int32_t t = int32_t(p >> 16);
            v = t < 32768 ? t * 2 - 32768 : (65535 - t) * 2 - 32768;
            break;
        }
        case Wave::Saw:
            v = int32_t(p >> 16) - 32768;
            break;
        default: // шум: нове значення на кожен період частоти
            if (next < p || !s.noise) {
                s.lfsr ^= s.lfsr << 13;
                s.lfsr ^= s.lfsr >> 17;
                s.lfsr ^= s.lfsr << 5;
                s.noise = int32_t(s.lfsr & 0xFFFF) - 32768;
            }
            v = s.noise;
            break;
    }
    s.phase = next;
    return v;
}

// Мікшує CHUNK кадрів; false — жодного голосу (тиша)
bool mix(int16_t* out) {
    static int32_t acc[CHUNK * 2];
    memset(acc, 0, sizeof(acc));
    bool any = false;
    const int master = gainOf(masterVolume);
    for (Slot& s : slots) {
        if (!s.id)
            continue;
        any = true;
        const Sound* snd = s.sound.get();
        for (int i = 0; i < CHUNK; i++) {
            // обвідна: плавний старт і кінець — без клацань
            if (s.releasing) {
                s.env -= RELEASE_STEP;
                if (s.env <= 0) {
                    s.id = 0;
                    break;
                }
            } else if (s.env < ENV_MAX) {
                s.env += ATTACK_STEP;
                if (s.env > ENV_MAX)
                    s.env = ENV_MAX;
            }
            const int32_t g = ((s.gain * s.env) >> 10) * master >> 8; // 0..256
            int32_t l, r;
            if (s.isTone) {
                if (s.remaining >= 0 && --s.remaining <= RELEASE_FRAMES)
                    s.releasing = true;
                l = r = toneSample(s);
            } else {
                uint32_t idx = uint32_t(s.pos >> 32);
                if (idx >= snd->frames) {
                    if (!s.loop || !snd->frames) {
                        s.id = 0;
                        break;
                    }
                    s.pos -= uint64_t(snd->frames) << 32;
                    idx = uint32_t(s.pos >> 32);
                }
                const int32_t f = int32_t((s.pos >> 17) & 0x7FFF); // 15 біт: різниця * f влазить у int32
                uint32_t idx1 = idx + 1;
                if (idx1 >= snd->frames)
                    idx1 = s.loop ? 0 : idx;
                if (snd->channels == 2) {
                    const int16_t* a = snd->data + idx * 2;
                    const int16_t* b = snd->data + idx1 * 2;
                    l = a[0] + (((b[0] - a[0]) * f) >> 15);
                    r = a[1] + (((b[1] - a[1]) * f) >> 15);
                } else {
                    const int32_t a = snd->data[idx], b = snd->data[idx1];
                    l = r = a + (((b - a) * f) >> 15);
                }
                s.pos += s.step;
            }
            acc[i * 2] += (l * g) >> 8;
            acc[i * 2 + 1] += (r * g) >> 8;
        }
        if (!s.id)
            s.sound.reset();
    }
    for (int i = 0; i < CHUNK * 2; i++) {
        const int32_t v = acc[i];
        out[i] = int16_t(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    }
    return any;
}

void task(void*) {
    static int16_t buf[CHUNK * 2];
    uint32_t lastActive = os::millis();
    bool paused = false;
    for (;;) {
        bool active;
#if NILKA_HAS_BTAUDIO
        // Звук іде на BT-колонку: I2S вимкнено, темп задають кредити мосту. Тиша не передається (міст доповнить сам).
        if (btaudio::state() == btaudio::State::Streaming) {
            if (!paused) {
                backend::pause(true);
                paused = true;
            }
            if (btaudio::credit() < CHUNK * 4) {
                os::sleepMs(2);
                continue;
            }
            {
                Guard g;
                active = mix(buf);
            }
            if (active)
                btaudio::writePcm(buf, CHUNK);
            else
                os::sleepMs(5);
            lastActive = os::millis() - IDLE_MS; // після відключення колонки — одразу на I2S, якщо щось грає
            continue;
        }
#endif
        {
            Guard g;
            active = mix(buf);
        }
        if (active) {
            lastActive = os::millis();
            if (paused) {
                backend::pause(false);
                paused = false;
            }
        } else if (!paused && os::millis() - lastActive > IDLE_MS) {
            backend::pause(true);
            paused = true;
        }
        if (paused)
            os::sleepMs(5);
        else
            backend::write(buf, CHUNK);
    }
}

} // namespace

bool available() {
    return mtx != nullptr;
}

void begin() {
    if (mtx)
        return;
    for (int i = 0; i < 256; i++)
        sine[i] = int16_t(std::lround(std::sin(i * 6.283185307 / 256) * 24000));
    if (!backend::begin()) {
        os::log("[audio] output init failed\n");
        return;
    }
    mtx = new os::RecursiveMutex();
    // Ядро 0, вищий пріоритет: тиша під час рендеру LVGL / Lua — «хрипи»
    os::startTask("audio", task, nullptr, 4096, 5, 0);
}

int volume() {
    return masterVolume;
}
void setVolume(int v) {
    masterVolume = v < 0 ? 0 : v > 100 ? 100 : v;
}

Voice play(const SoundPtr& snd, const PlayOptions& o) {
    if (!mtx || !snd || !snd->data || !snd->frames)
        return 0;
    Guard g;
    Slot& s = allocSlot();
    s = Slot();
    s.sound = snd;
    s.loop = o.loop;
    const double speed = o.speed > 0.01f ? o.speed : 0.01;
    s.step = uint64_t(double(snd->rate) / RATE * speed * 4294967296.0);
    s.gain = gainOf(o.volume);
    s.env = ENV_MAX; // звуки — без атаки (у них своя форма)
    return start(s);
}

Voice tone(float freq, uint32_t ms, Wave w, int vol) {
    if (!mtx || freq <= 0)
        return 0;
    Guard g;
    Slot& s = allocSlot();
    s = Slot();
    s.isTone = true;
    s.wave = w;
    s.inc = incOf(freq);
    s.remaining = ms ? int64_t(ms) * RATE / 1000 : -1;
    s.gain = gainOf(vol);
    return start(s);
}

bool setFreq(Voice v, float freq) {
    if (!mtx)
        return false;
    Guard g;
    Slot* s = find(v);
    if (!s || !s->isTone)
        return false;
    s->inc = incOf(freq);
    return true;
}

void stop(Voice v) {
    if (!mtx)
        return;
    Guard g;
    if (Slot* s = find(v))
        s->releasing = true;
}

void stopAll() {
    if (!mtx)
        return;
    Guard g;
    for (Slot& s : slots)
        if (s.id)
            s.releasing = true;
}

bool playing(Voice v) {
    if (!mtx)
        return false;
    Guard g;
    Slot* s = find(v);
    return s && !s->releasing;
}

bool anyPlaying() {
    if (!mtx)
        return false;
    Guard g;
    for (Slot& s : slots)
        if (s.id && !s.releasing)
            return true;
    return false;
}

void setRoute(bool level) {
    backend::route(level);
}

#else // !NILKA_HAS_AUDIO

bool available() {
    return false;
}
void begin() {
}
int volume() {
    return 0;
}
void setVolume(int) {
}
Voice play(const SoundPtr&, const PlayOptions&) {
    return 0;
}
Voice tone(float, uint32_t, Wave, int) {
    return 0;
}
bool setFreq(Voice, float) {
    return false;
}
void stop(Voice) {
}
void stopAll() {
}
bool playing(Voice) {
    return false;
}
bool anyPlaying() {
    return false;
}
void setRoute(bool) {
}

#endif

// --- WAV (працює й без звуку: файл можна завантажити, просто не буде де грати)
namespace {
uint32_t le32(const uint8_t* p) {
    return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24);
}
uint16_t le16(const uint8_t* p) {
    return uint16_t(p[0] | (p[1] << 8));
}
} // namespace

SoundPtr loadWav(const std::string& path, std::string* error) {
    auto fail = [&](const char* why) {
        if (error)
            *error = why;
        return SoundPtr();
    };
    FILE* f = fs::open(path, "rb");
    if (!f)
        return fail("can't open");
    struct Closer {
        FILE* f;
        ~Closer() {
            fclose(f);
        }
    } closer{f};
    uint8_t h[12];
    if (fread(h, 1, 12, f) != 12 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4))
        return fail("not a WAV file");
    uint16_t format = 0, channels = 0, bits = 0;
    uint32_t rate = 0;
    for (;;) {
        uint8_t c[8];
        if (fread(c, 1, 8, f) != 8)
            return fail("no data chunk");
        const uint32_t size = le32(c + 4);
        if (!memcmp(c, "fmt ", 4)) {
            uint8_t fmt[40] = {};
            const size_t n = size < sizeof(fmt) ? size : sizeof(fmt);
            if (n < 16 || fread(fmt, 1, n, f) != n)
                return fail("bad fmt chunk");
            format = le16(fmt);
            channels = le16(fmt + 2);
            rate = le32(fmt + 4);
            bits = le16(fmt + 14);
            if (format == 0xFFFE && n >= 26) // WAVE_FORMAT_EXTENSIBLE: справжній формат — у SubFormat
                format = le16(fmt + 24);
            if (size > n)
                fseek(f, long(size - n + (size & 1)), SEEK_CUR);
            else if (size & 1)
                fseek(f, 1, SEEK_CUR);
            continue;
        }
        if (memcmp(c, "data", 4)) {
            fseek(f, long(size + (size & 1)), SEEK_CUR);
            continue;
        }
        if (format != 1 || (bits != 8 && bits != 16) || channels < 1 || channels > 2 || !rate)
            return fail("only PCM 8/16 bit mono/stereo");
        const uint32_t bytesPer = bits / 8 * channels;
        const uint32_t frames = size / bytesPer;
        if (!frames)
            return fail("empty");
        auto s = std::make_shared<Sound>();
        s->data = static_cast<int16_t*>(os::reallocLarge(nullptr, size_t(frames) * channels * 2));
        if (!s->data)
            return fail("out of memory");
        s->frames = frames;
        s->rate = rate;
        s->channels = uint8_t(channels);
        if (bits == 16) {
            if (fread(s->data, 2 * channels, frames, f) != frames)
                return fail("truncated");
        } else {
            // 8 біт — беззнакові: читаємо в кінець буфера і розгортаємо вперед
            uint8_t* raw = reinterpret_cast<uint8_t*>(s->data) + size_t(frames) * channels;
            if (fread(raw, channels, frames, f) != frames)
                return fail("truncated");
            for (uint32_t i = 0; i < frames * channels; i++)
                s->data[i] = int16_t((int(raw[i]) - 128) << 8);
        }
        return s;
    }
}

} // namespace audio
} // namespace nilka
