// Мікшер звуку (спільний для ESP і симулятора). Залізо — audio_backend.h: audio_esp.cpp (I2S) / sim/sim_audio.cpp (waveOut).
// Потоки: таск "audio feed" декодує джерела (Stream) у кільцеві буфери, мікшер читає з них з інтерполяцією.
#include "audio.h"

#include <mutex>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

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

namespace {
std::string extOf(const std::string& path) {
    const size_t dot = path.rfind('.');
    if (dot == std::string::npos || path.find('/', dot) != std::string::npos)
        return "";
    std::string e = path.substr(dot + 1);
    for (char& c : e)
        c = char(tolower(static_cast<unsigned char>(c)));
    return e;
}
} // namespace

bool isAudioPath(const std::string& path) {
    const std::string e = extOf(path);
    return e == "wav" || e == "mp3" || e == "mod" || e == "mid" || e == "midi";
}

StreamPtr openStream(const std::string& path, std::string* error) {
    const std::string e = extOf(path);
    if (e == "wav")
        return openWavStream(path, error);
    if (e == "mp3")
        return openMp3Stream(path, error);
    if (e == "mod")
        return openModStream(path, error);
    if (e == "mid" || e == "midi")
        return openMidiStream(path, error);
    if (error)
        *error = "unsupported format";
    return nullptr;
}

SoundPtr load(const std::string& path, std::string* error) {
    if (extOf(path) == "wav")
        return loadWav(path, error);
    StreamPtr st = openStream(path, error);
    if (!st)
        return nullptr;
    const uint32_t rate = st->rate();
    const size_t maxFrames = size_t(rate) * LOAD_MAX_SECONDS;
    size_t cap = size_t(rate), frames = 0; // старт — 1 с, далі подвоюємо
    int16_t* data = static_cast<int16_t*>(os::reallocLarge(nullptr, cap * 4));
    while (data) {
        if (frames == cap) {
            if (cap >= maxFrames)
                break;
            cap = cap * 2 < maxFrames ? cap * 2 : maxFrames;
            int16_t* n = static_cast<int16_t*>(os::reallocLarge(data, cap * 4));
            if (!n)
                break;
            data = n;
        }
        const size_t n = st->read(data + frames * 2, cap - frames);
        if (!n)
            break;
        frames += n;
    }
    if (!data || !frames) {
        os::reallocLarge(data, 0);
        if (error)
            *error = data ? "empty" : "out of memory";
        return nullptr;
    }
    auto s = std::make_shared<Sound>();
    s->data = static_cast<int16_t*>(os::reallocLarge(data, frames * 4));
    if (!s->data)
        s->data = data;
    s->frames = uint32_t(frames);
    s->rate = rate;
    s->channels = 2;
    return s;
}

#if NILKA_HAS_AUDIO

namespace {

constexpr int CHUNK = 256; // кадрів за прохід мікшера (~6 мс)
constexpr int ENV_MAX = 1024;
constexpr int ATTACK_STEP = ENV_MAX / int(RATE * 2 / 1000); // 2 мс
constexpr int RELEASE_STEP = ENV_MAX / int(RATE * 6 / 1000); // 6 мс
constexpr int RELEASE_FRAMES = ENV_MAX / RELEASE_STEP;
constexpr uint32_t IDLE_MS = 1000; // скільки тиші до вимкнення виходу
constexpr uint32_t RING_FRAMES = NILKA_LITE ? 4096 : 16384; // буфер потоку (~0.37 с), степінь двійки
constexpr int FEED_FRAMES = 1152; // скільки декодувати за раз
constexpr int SCOPE = 1024;

// Потік: декодер + кільце. Пише лише feed-таск, читає лише мікшер.
struct StreamState {
    StreamPtr src;
    uint32_t rate = RATE;
    float dur = 0;
    bool loop = false;
    int16_t* ring = nullptr; // RING_FRAMES * 2
    std::atomic<uint32_t> head{0}, tail{0};
    std::atomic<bool> ended{false}; // декодер дійшов до кінця
    std::atomic<bool> dead{false}; // мікшер покинув потік — feed-таск його видалить
    std::atomic<uint64_t> consumed{0};
    ~StreamState() {
        os::reallocLarge(ring, 0);
    }
};
using StreamStatePtr = std::shared_ptr<StreamState>;

struct Slot {
    Voice id = 0;
    uint32_t order = 0;
    // звук
    SoundPtr sound;
    uint64_t pos = 0, step = 0; // кадри, 32.32
    bool loop = false;
    // потік
    StreamStatePtr st;
    uint32_t frac = 0;
    bool paused = false;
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
    bool system = false;
};

os::RecursiveMutex* mtx = nullptr;
Slot slots[VOICES];
Voice nextId = 1;
uint32_t nextOrder = 1;
int masterVolume = 70;
int16_t sine[256];
int16_t* scopeBuf = nullptr; // SCOPE (PSRAM, з begin)
int scopePos = 0;

// Feed-таск
os::RecursiveMutex* feedMtx = nullptr;
std::vector<StreamStatePtr> feeds;
bool feedRunning = false; // feed-таск живий лише поки є потоки (стек 12 КБ внутрішньої RAM)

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

void release(Slot& s) {
    if (s.st) {
        s.st->dead = true;
        s.st.reset();
    }
    s.sound.reset();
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
    release(*best);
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
    static int32_t* const acc = os::permanentLarge<int32_t>(CHUNK * 2); // PSRAM: внутрішня RAM дорожча
    memset(acc, 0, CHUNK * 2 * sizeof(int32_t));
    bool any = false;
    const int master = gainOf(masterVolume);
    for (Slot& s : slots) {
        if (!s.id || s.paused)
            continue;
        any = true;
        const Sound* snd = s.sound.get();
        StreamState* st = s.st.get();
        uint32_t tail = 0, head = 0, advanced = 0;
        if (st) {
            tail = st->tail.load(std::memory_order_relaxed);
            head = st->head.load(std::memory_order_acquire);
        }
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
            if (st) {
                if (head - tail < 2) {
                    head = st->head.load(std::memory_order_acquire);
                    if (head - tail < 2) {
                        if (st->ended) {
                            s.id = 0;
                            break;
                        }
                        continue; // декодер не встиг — тиша, позицію не рухаємо
                    }
                }
                const int16_t* a = st->ring + (tail & (RING_FRAMES - 1)) * 2;
                const int16_t* b = st->ring + ((tail + 1) & (RING_FRAMES - 1)) * 2;
                const int32_t f = int32_t(s.frac >> 17);
                l = a[0] + (((b[0] - a[0]) * f) >> 15);
                r = a[1] + (((b[1] - a[1]) * f) >> 15);
                const uint64_t nf = uint64_t(s.frac) + s.step;
                const uint32_t adv = uint32_t(nf >> 32);
                s.frac = uint32_t(nf);
                tail += adv;
                advanced += adv;
                if (head - tail > RING_FRAMES) // перескочили за head (дуже швидкий speed) — не читати сміття
                    tail = head;
            } else if (s.isTone) {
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
        if (st) {
            st->tail.store(tail, std::memory_order_release);
            st->consumed += advanced;
        }
        if (!s.id)
            release(s);
    }
    for (int i = 0; i < CHUNK * 2; i++) {
        const int32_t v = acc[i];
        out[i] = int16_t(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    }
    if (any)
        for (int i = 0; i < CHUNK; i++) {
            scopeBuf[scopePos] = int16_t((out[i * 2] + out[i * 2 + 1]) / 2);
            scopePos = (scopePos + 1) % SCOPE;
        }
    return any;
}

std::atomic<bool> outOn{true};

void task(void*) {
    static int16_t* const buf = os::permanentLarge<int16_t>(CHUNK * 2);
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
        outOn = !paused;
        if (paused)
            os::sleepMs(5);
        else
            backend::write(buf, CHUNK);
    }
}

// Декодування потоків наперед. Видалення декодерів — теж тут (закриття файлів не в мікшері).
void feedTask(void*) {
    static int16_t* const tmp = os::permanentLarge<int16_t>(FEED_FRAMES * 2);
    std::vector<StreamStatePtr> list;
    uint32_t idleSince = os::millis();
    for (;;) {
        bool worked = false;
        feedMtx->lock();
        if (feeds.empty() && os::millis() - idleSince > 3000) {
            feedRunning = false;
            feedMtx->unlock();
            return;
        }
        if (!feeds.empty())
            idleSince = os::millis();
        for (size_t i = 0; i < feeds.size();) {
            StreamStatePtr& f = feeds[i];
            // ended — мікшер ще дограє залишок з кільця; прибираємо, коли мікшер його покинув
            if (f->dead || (f->ended && f.use_count() == 1)) {
                feeds.erase(feeds.begin() + long(i));
                continue;
            }
            if (!f->ended)
                list.push_back(f);
            i++;
        }
        feedMtx->unlock();
        for (StreamStatePtr& st : list) {
            for (int k = 0; k < 4 && !st->dead; k++) { // не більше ~100 мс за раз — щоб інші потоки не чекали
                const uint32_t used = st->head.load(std::memory_order_relaxed) - st->tail.load(std::memory_order_acquire);
                if (RING_FRAMES - used < uint32_t(FEED_FRAMES))
                    break;
                size_t n = st->src->read(tmp, FEED_FRAMES);
                if (!n && st->loop && st->src->rewind())
                    n = st->src->read(tmp, FEED_FRAMES);
                if (!n) {
                    st->ended = true;
                    break;
                }
                uint32_t h = st->head.load(std::memory_order_relaxed);
                for (size_t j = 0; j < n; j++, h++) {
                    int16_t* d = st->ring + (h & (RING_FRAMES - 1)) * 2;
                    d[0] = tmp[j * 2];
                    d[1] = tmp[j * 2 + 1];
                }
                st->head.store(h, std::memory_order_release);
                worked = true;
            }
            if (st->ended || st->dead)
                st->src.reset(); // закрити файл одразу
        }
        list.clear(); // останнє посилання може бути тут — декодер видаляється в цьому таску
        os::sleepMs(worked ? 1 : 5);
    }
}

} // namespace

bool available() {
    return mtx != nullptr;
}

namespace {
void open();
// Полегшена: вихід (DMA, таск — 10 КБ) — з першим звуком, а не на старті
void ready() {
    static std::once_flag once;
    if (NILKA_LITE)
        std::call_once(once, open);
}
} // namespace

void begin() {
    if (!NILKA_LITE)
        open();
}

namespace {
void open() {
    if (mtx)
        return;
    for (int i = 0; i < 256; i++)
        sine[i] = int16_t(std::lround(std::sin(i * 6.283185307 / 256) * 24000));
    if (!backend::begin()) {
        os::log("[audio] output init failed\n");
        return;
    }
    scopeBuf = os::permanentLarge<int16_t>(SCOPE);
    mtx = new os::RecursiveMutex();
    feedMtx = new os::RecursiveMutex();
    // Ядро 0, вищий пріоритет: тиша під час рендеру LVGL / Lua — «хрипи»
    {
        os::NoAppTag clean; // спільна служба — не від імені застосунку, що перший її торкнувся
        os::startTask("audio", task, nullptr, NILKA_STACK(4096, 2560), 5, 0, true); // стек у PSRAM: лише мікшує (файли читає "audio feed")
    }
}
} // namespace

int volume() {
    return masterVolume;
}
void setVolume(int v) {
    masterVolume = v < 0 ? 0 : v > 100 ? 100 : v;
}

Voice play(const SoundPtr& snd, const PlayOptions& o) {
    ready();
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

Voice playStream(StreamPtr src, const PlayOptions& o) {
    ready();
    if (!mtx || !src)
        return 0;
    auto st = std::make_shared<StreamState>();
    st->ring = static_cast<int16_t*>(os::reallocLarge(nullptr, RING_FRAMES * 4));
    if (!st->ring)
        return 0;
    st->rate = src->rate() ? src->rate() : RATE;
    st->dur = src->duration();
    st->loop = o.loop;
    st->src = std::move(src);
    Voice v;
    {
        Guard g;
        Slot& s = allocSlot();
        s = Slot();
        s.st = st;
        const double speed = o.speed > 0.01f ? o.speed : 0.01;
        s.step = uint64_t(double(st->rate) / RATE * speed * 4294967296.0);
        s.gain = gainOf(o.volume);
        s.env = ENV_MAX;
        v = start(s);
    }
    feedMtx->lock();
    feeds.push_back(std::move(st));
    if (!feedRunning) {
        feedRunning = true;
        // Декодер — нижче за мікшер; стек — під MP3/MIDI
        {
            os::NoAppTag clean; // спільна служба — не від імені застосунку, що перший її торкнувся
            os::startTask("audio feed", feedTask, nullptr, 12288, 4, 0);
        }
    }
    feedMtx->unlock();
    return v;
}

Voice tone(float freq, uint32_t ms, Wave w, int vol) {
    ready();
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

void setPaused(Voice v, bool p) {
    if (!mtx)
        return;
    Guard g;
    if (Slot* s = find(v)) {
        if (p && !s->paused)
            s->env = 0; // відновлення — з короткої атаки, без клацання
        s->paused = p;
    }
}

bool paused(Voice v) {
    if (!mtx)
        return false;
    Guard g;
    Slot* s = find(v);
    return s && s->paused;
}

void setVoiceVolume(Voice v, int vol) {
    if (!mtx)
        return;
    Guard g;
    if (Slot* s = find(v))
        s->gain = gainOf(vol);
}

float position(Voice v) {
    if (!mtx)
        return 0;
    Guard g;
    Slot* s = find(v);
    if (!s)
        return 0;
    if (s->st)
        return float(double(s->st->consumed.load()) / s->st->rate);
    if (s->sound)
        return float(double(s->pos >> 32) / s->sound->rate);
    return 0;
}

float duration(Voice v) {
    if (!mtx)
        return 0;
    Guard g;
    Slot* s = find(v);
    if (!s)
        return 0;
    if (s->st)
        return s->st->dur;
    if (s->sound)
        return s->sound->seconds();
    return 0;
}

int scope(int16_t* out, int n) {
    if (!mtx)
        return 0;
    if (n > SCOPE)
        n = SCOPE;
    Guard g;
    for (int i = 0; i < n; i++)
        out[i] = scopeBuf[(scopePos - n + i + SCOPE) % SCOPE];
    return n;
}

void stop(Voice v) {
    if (!mtx)
        return;
    Guard g;
    if (Slot* s = find(v)) {
        s->releasing = true;
        s->paused = false;
    }
}

void stopAll() {
    if (!mtx)
        return;
    Guard g;
    for (Slot& s : slots)
        if (s.id && !s.system) {
            s.releasing = true;
            s.paused = false;
        }
}

void markSystem(Voice v) {
    if (!mtx)
        return;
    Guard g;
    if (Slot* s = find(v))
        s->system = true;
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

bool outputActive() {
    return mtx && outOn;
}

bool streaming() {
    if (!mtx)
        return false;
    Guard g;
    for (Slot& s : slots)
        if (s.id && s.st && !s.paused && !s.releasing)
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
bool outputActive() {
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
Voice playStream(StreamPtr, const PlayOptions&) {
    return 0;
}
Voice tone(float, uint32_t, Wave, int) {
    return 0;
}
bool setFreq(Voice, float) {
    return false;
}
void setPaused(Voice, bool) {
}
bool paused(Voice) {
    return false;
}
void setVoiceVolume(Voice, int) {
}
float position(Voice) {
    return 0;
}
float duration(Voice) {
    return 0;
}
int scope(int16_t*, int) {
    return 0;
}
void stop(Voice) {
}
void stopAll() {
}
void markSystem(Voice) {
}
bool playing(Voice) {
    return false;
}
bool anyPlaying() {
    return false;
}
bool streaming() {
    return false;
}
void setRoute(bool) {
}

#endif

Voice playFile(const std::string& path, const PlayOptions& o, std::string* error) {
    if (!available()) {
        if (error)
            *error = "no audio output";
        return 0;
    }
    StreamPtr s = openStream(path, error);
    if (!s)
        return 0;
    const Voice v = playStream(std::move(s), o);
    if (!v && error)
        *error = "out of memory";
    return v;
}

// --- WAV (працює й без звуку: файл можна завантажити, просто не буде де грати)
namespace {
uint32_t le32(const uint8_t* p) {
    return p[0] | (p[1] << 8) | (p[2] << 16) | (uint32_t(p[3]) << 24);
}
uint16_t le16(const uint8_t* p) {
    return uint16_t(p[0] | (p[1] << 8));
}

struct WavInfo {
    uint16_t channels = 0, bits = 0;
    uint32_t rate = 0, frames = 0;
};

// Розбирає заголовок; файл лишається на початку даних. nullptr — успіх, інакше текст помилки
const char* wavHeader(FILE* f, WavInfo& w) {
    uint8_t h[12];
    if (fread(h, 1, 12, f) != 12 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4))
        return "not a WAV file";
    uint16_t format = 0;
    for (;;) {
        uint8_t c[8];
        if (fread(c, 1, 8, f) != 8)
            return "no data chunk";
        const uint32_t size = le32(c + 4);
        if (!memcmp(c, "fmt ", 4)) {
            uint8_t fmt[40] = {};
            const size_t n = size < sizeof(fmt) ? size : sizeof(fmt);
            if (n < 16 || fread(fmt, 1, n, f) != n)
                return "bad fmt chunk";
            format = le16(fmt);
            w.channels = le16(fmt + 2);
            w.rate = le32(fmt + 4);
            w.bits = le16(fmt + 14);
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
        if (format != 1 || (w.bits != 8 && w.bits != 16) || w.channels < 1 || w.channels > 2 || !w.rate)
            return "only PCM 8/16 bit mono/stereo";
        w.frames = size / (w.bits / 8 * w.channels);
        return w.frames ? nullptr : "empty";
    }
}

class WavStream : public Stream {
public:
    WavStream(FILE* f, const WavInfo& w) : f(f), w(w), start(ftell(f)) {
    }
    ~WavStream() override {
        fclose(f);
    }
    uint32_t rate() const override {
        return w.rate;
    }
    float duration() const override {
        return float(w.frames) / float(w.rate);
    }
    bool rewind() override {
        pos = 0;
        return fseek(f, start, SEEK_SET) == 0;
    }
    size_t read(int16_t* lr, size_t frames) override {
        if (frames > w.frames - pos)
            frames = w.frames - pos;
        if (!frames)
            return 0;
        const size_t bpf = size_t(w.bits / 8 * w.channels);
        // Сирі дані читаємо в кінець того ж буфера (вони не більші за стерео 16 біт) і розгортаємо вперед
        uint8_t* raw = reinterpret_cast<uint8_t*>(lr) + frames * 4 - frames * bpf;
        frames = fread(raw, bpf, frames, f);
        for (size_t i = 0; i < frames; i++) {
            const uint8_t* p = raw + i * bpf;
            int16_t l, r;
            if (w.bits == 16) {
                l = int16_t(le16(p));
                r = w.channels == 2 ? int16_t(le16(p + 2)) : l;
            } else {
                l = int16_t((int(p[0]) - 128) << 8);
                r = w.channels == 2 ? int16_t((int(p[1]) - 128) << 8) : l;
            }
            lr[i * 2] = l;
            lr[i * 2 + 1] = r;
        }
        pos += uint32_t(frames);
        return frames;
    }

private:
    FILE* f;
    WavInfo w;
    long start;
    uint32_t pos = 0;
};
} // namespace

StreamPtr openWavStream(const std::string& path, std::string* error) {
    FILE* f = fs::open(path, "rb");
    if (!f) {
        if (error)
            *error = "can't open";
        return nullptr;
    }
    WavInfo w;
    if (const char* e = wavHeader(f, w)) {
        fclose(f);
        if (error)
            *error = e;
        return nullptr;
    }
    return StreamPtr(new WavStream(f, w));
}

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
    WavInfo w;
    if (const char* e = wavHeader(f, w))
        return fail(e);
    const uint32_t frames = w.frames, channels = w.channels;
    auto s = std::make_shared<Sound>();
    s->data = static_cast<int16_t*>(os::reallocLarge(nullptr, size_t(frames) * channels * 2));
    if (!s->data)
        return fail("out of memory");
    s->frames = frames;
    s->rate = w.rate;
    s->channels = uint8_t(channels);
    if (w.bits == 16) {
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

} // namespace audio
} // namespace nilka
