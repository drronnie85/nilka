#include "mic.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

#ifndef NILKA_SIM
#include <unistd.h>
#endif

#include "config.h"
#include "filesystem.h"
#include "oom.h"
#include "os.h"
#include "prefs.h"

namespace nilka {
namespace mic {

#if NILKA_HAS_MIC

#ifndef NILKA_MIC_GAIN
#define NILKA_MIC_GAIN 26 // голос за 20-30 см — близько -20 дБ, тиша в кімнаті — близько -42
#endif

namespace {

constexpr uint32_t RING = NILKA_LITE ? 4096 : 65536; // семплів (4 с; без PSRAM — 0,26 с), степінь двійки
constexpr int CHUNK = 256; // 16 мс
constexpr uint32_t SETTLE = RATE / 5; // перші 200 мс після ввімкнення — клацання мікрофона й фільтра, не віддаємо
constexpr float PI = 3.14159265f;

os::RecursiveMutex& mutex() {
    static os::RecursiveMutex m;
    return m;
}
struct Guard {
    Guard() {
        mutex().lock();
    }
    ~Guard() {
        mutex().unlock();
    }
};

int16_t* ring = nullptr;
std::atomic<uint32_t> head{0}; // скільки семплів записано (лічильник переповнюється — різниці беззнакові)
std::atomic<uint32_t> fresh{0}; // скільки з них — цього сеансу (до RING): раніше — старий сеанс
std::atomic<uint32_t> session{0}; // номер запуску; слухач зі старим номером — мікрофон вимикали
std::atomic<bool> running{false}, failed{false};
std::atomic<bool> stopping{false}; // таск іде: нового запуску чекати, поки він віддасть I2S
std::atomic<int> users{0};
std::atomic<int> on{-1}, gainDb{-1}; // -1 — ще не читали prefs

void freeRing();

void captureTask(void*) {
    int16_t buf[CHUNK];
    const bool ok = backend::begin();
    os::log("[mic] %s\n", ok ? "on" : "failed to start");
    failed = !ok;
    float dc = 0;
    uint32_t skip = SETTLE;
    while (ok) {
        {
            Guard g;
            if (!users || on == 0) {
                stopping = true;
                break;
            }
        }
        const int n = backend::read(buf, CHUNK);
        if (n < 0) {
            failed = true;
            os::log("[mic] read error\n");
            break;
        }
        const float k = powf(10.0f, gainDb / 20.0f);
        const float a = skip ? 0.02f : 0.008f; // зріз постійної складової: ~20 Гц, спершу швидше
        uint32_t h = head;
        for (int i = 0; i < n; i++) {
            const float x = buf[i];
            dc += (x - dc) * a;
            if (skip) {
                skip--;
                continue;
            }
            const float y = (x - dc) * k;
            ring[h++ & (RING - 1)] = int16_t(y > 32767 ? 32767 : y < -32768 ? -32768 : y);
        }
        fresh = std::min<uint32_t>(RING, fresh + (h - head));
        head = h;
    }
    if (ok)
        backend::end();
    else
        os::log("[mic] can't start\n");
    os::log("[mic] off\n");
    Guard g;
    session++; // ті, хто ще слухає, бачать кінець
    running = stopping = false;
    freeRing();
}

// Полегшена: кільце (8 КБ) живе, лише поки хтось слухає. Під Guard
void freeRing() {
    if (NILKA_LITE && !users && !running) {
        os::reallocLarge(ring, 0);
        ring = nullptr;
    }
}

float toDb(float v) { // v — частка від максимуму
    return v > 1.6e-5f ? 20 * log10f(v) : SILENCE_DB;
}

// Останні n семплів (моно); старіших за цей сеанс немає — нулі
void latest(int16_t* out, uint32_t n) {
    const uint32_t h = head, have = running ? std::min<uint32_t>(n, fresh) : 0;
    const uint32_t pad = n - have;
    memset(out, 0, pad * 2);
    for (uint32_t i = 0; i < have; i++)
        out[pad + i] = ring[(h - have + i) & (RING - 1)];
}

} // namespace

bool available() {
    return true;
}

bool enabled() {
    if (on < 0)
        on = prefs::getInt("mic", "enabled", 1) ? 1 : 0;
    return on > 0;
}

bool setEnabled(bool v) {
    if (!os::requireRoot("microphone"))
        return false;
    prefs::putInt("mic", "enabled", v ? 1 : 0);
    on = v ? 1 : 0;
    return true;
}

int gain() {
    if (gainDb < 0)
        gainDb = std::clamp(prefs::getInt("mic", "gain", NILKA_MIC_GAIN), 0, GAIN_MAX);
    return gainDb;
}

bool setGain(int db) {
    if (!os::requireRoot("microphone gain"))
        return false;
    gainDb = std::clamp(db, 0, GAIN_MAX);
    prefs::putInt("mic", "gain", gainDb);
    return true;
}

bool active() {
    return running;
}

ListenerPtr open(std::string* error) {
    const char* err = nullptr;
    ListenerPtr l;
    if (!enabled()) {
        err = "microphone is turned off in settings";
    } else {
        gain();
        for (int i = 0; i < 200 && stopping; i++)
            os::sleepMs(5);
        Guard g;
        if (!ring && NILKA_LITE)
            ring = os::roomForScript(RING * 2, 12 * 1024) ? static_cast<int16_t*>(os::reallocLarge(nullptr, RING * 2)) : nullptr;
        else if (!ring)
            ring = os::permanentLarge<int16_t>(RING);
        if (!ring) {
            err = "out of memory";
        } else if (stopping) {
            err = "microphone is busy";
        } else {
            users++;
            if (!running) {
                fresh = 0;
                failed = false;
                running = true;
                {
                    os::NoAppTag clean; // спільна служба — не від імені застосунку, що перший її торкнувся
                    if (!os::startTask("mic", captureTask, nullptr, 4096, 5, 0, true)) {
                        users--;
                        running = false;
                        freeRing();
                        err = "out of memory";
                    }
                }
            }
            if (!err) {
                l.reset(new Listener());
                l->pos = head;
                l->session = session;
            }
        }
    }
    if (error && err)
        *error = err;
    return l;
}

Listener::~Listener() {
    Guard g;
    users--;
    freeRing();
}

int Listener::read(int16_t* out, int n, uint32_t timeoutMs) {
    const uint32_t t0 = os::millis();
    for (;;) {
        if (session != mic::session)
            return -1;
        const uint32_t h = head;
        uint32_t have = h - pos;
        if (have > RING - 2 * CHUNK) { // відстали: найстаріше вже перезаписано (або ось-ось)
            const uint32_t to = h - RING / 2;
            lost_ += to - pos;
            pos = to;
            have = RING / 2;
        }
        if (have) {
            const int k = std::min<int>(n, int(have));
            for (int i = 0; i < k; i++)
                out[i] = ring[(pos + uint32_t(i)) & (RING - 1)];
            pos += uint32_t(k);
            return k;
        }
        if (os::millis() - t0 >= timeoutMs)
            return 0;
        os::sleepMs(5);
    }
}

Level level(int ms) {
    Level r;
    Guard g; // без PSRAM кільце може зникнути
    if (!ring || !running)
        return r;
    const uint32_t n = std::min<uint32_t>(uint32_t(std::clamp(ms, 10, 1000)) * RATE / 1000, fresh);
    if (!n)
        return r;
    const uint32_t h = head;
    float sum = 0;
    int peak = 0;
    for (uint32_t i = 0; i < n; i++) {
        const int v = ring[(h - n + i) & (RING - 1)];
        sum += float(v) * float(v);
        peak = std::max(peak, v < 0 ? -v : v);
    }
    r.rms = toDb(sqrtf(sum / float(n)) / 32768);
    r.peak = toDb(float(peak) / 32768);
    return r;
}

void spectrum(float* out, int n) {
    constexpr int N = 512;
    for (int i = 0; i < n; i++)
        out[i] = SILENCE_DB;
    if (!ring || !running || n <= 0)
        return;
    std::vector<int16_t> pcm(N);
    std::vector<float> re(N), im(N);
    {
        Guard g;
        if (ring)
            latest(pcm.data(), N);
    }
    for (int i = 0, j = 0; i < N; i++) { // вікно Ганна + перестановка бітів
        re[size_t(j)] = float(pcm[size_t(i)]) / 32768 * (0.5f - 0.5f * cosf(2 * PI * float(i) / N));
        int bit = N >> 1;
        for (; j & bit; bit >>= 1)
            j ^= bit;
        j |= bit;
    }
    for (int len = 2; len <= N; len <<= 1) {
        const float wr = cosf(-2 * PI / float(len)), wi = sinf(-2 * PI / float(len));
        for (int s = 0; s < N; s += len) {
            float cr = 1, ci = 0;
            for (int k = 0; k < len / 2; k++) {
                const size_t a = size_t(s + k), b = a + size_t(len / 2);
                const float tr = re[b] * cr - im[b] * ci, ti = re[b] * ci + im[b] * cr;
                re[b] = re[a] - tr;
                im[b] = im[a] - ti;
                re[a] += tr;
                im[a] += ti;
                const float nr = cr * wr - ci * wi;
                ci = cr * wi + ci * wr;
                cr = nr;
            }
        }
    }
    constexpr float LOW = 80, HIGH = RATE / 2.0f;
    for (int i = 0; i < n; i++) {
        const float f0 = LOW * powf(HIGH / LOW, float(i) / float(n)), f1 = LOW * powf(HIGH / LOW, float(i + 1) / float(n));
        const int b0 = std::clamp(int(f0 * N / RATE + 0.5f), 1, N / 2 - 1);
        const int b1 = std::clamp(int(f1 * N / RATE + 0.5f), b0 + 1, N / 2);
        float m = 0;
        for (int b = b0; b < b1; b++)
            m = std::max(m, re[size_t(b)] * re[size_t(b)] + im[size_t(b)] * im[size_t(b)]);
        out[i] = toDb(sqrtf(m) * 4 / N); // синус на повну гучність — 0 дБ
    }
}

// ---------------------------------------------------------------- запис

struct Recorder::Shared {
    std::string path;
    RecordOptions o;
    ListenerPtr in;
    FILE* f = nullptr;
    std::vector<int16_t> buf; // наперед: забракне пам'яті — відмова одразу, а не порожній файл
    std::atomic<bool> stop{false}, paused{false}, finished{false};
    std::atomic<uint32_t> samples{0};
    std::atomic<const char*> error{nullptr}; // лише сталі рядки
};

namespace {

void put(uint8_t* p, uint32_t v, int n) {
    for (int i = 0; i < n; i++)
        p[i] = uint8_t(v >> (8 * i));
}

bool writeHeader(FILE* f, uint32_t samples) {
    uint8_t h[44] = {'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ', 16};
    put(h + 4, 36 + samples * 2, 4);
    put(h + 20, 1, 2); // PCM
    put(h + 22, 1, 2); // моно
    put(h + 24, RATE, 4);
    put(h + 28, RATE * 2, 4);
    put(h + 32, 2, 2);
    put(h + 34, 16, 2);
    memcpy(h + 36, "data", 4);
    put(h + 40, samples * 2, 4);
    return fseek(f, 0, SEEK_SET) == 0 && fwrite(h, 1, sizeof(h), f) == sizeof(h) && fseek(f, 0, SEEK_END) == 0;
}

constexpr int BLOCK = NILKA_LITE ? 1024 : 2048;

void capture(Recorder::Shared& s) {
    std::vector<int16_t>& buf = s.buf;
    uint32_t quiet = 0, saved = 0;
    const uint32_t maxN = s.o.maxSeconds > 0 ? uint32_t(std::min(s.o.maxSeconds, 60000.0f) * RATE) : 0x7FFFFFFF;
    const uint32_t quietN = uint32_t(std::max(0.0f, s.o.silenceSeconds) * RATE);
    int fill = 0;
    bool last = false;
    while (!last) {
        const int n = s.in->read(buf.data() + fill, BLOCK - fill, 100);
        if (n < 0)
            s.error = failed ? "microphone does not respond" : "microphone was turned off";
        last = n < 0 || s.stop;
        if (s.paused) { // що прийшло під час паузи — викидаємо
            fill = 0;
            continue;
        }
        fill += std::max(0, n);
        if (fill < BLOCK && !last)
            continue;
        const uint32_t done = s.samples;
        const int k = int(std::min<uint32_t>(uint32_t(fill), maxN - done));
        fill = 0;
        if (k && fwrite(buf.data(), 2, size_t(k), s.f) != size_t(k)) {
            s.error = "no space left";
            break;
        }
        s.samples = done + uint32_t(k);
        if (s.samples >= maxN)
            last = true;
        if (quietN) {
            float sum = 0;
            for (int i = 0; i < k; i++)
                sum += float(buf[size_t(i)]) * float(buf[size_t(i)]);
            quiet = k && toDb(sqrtf(sum / float(k)) / 32768) < s.o.threshold ? quiet + uint32_t(k) : 0;
            if (quiet >= quietN)
                last = true;
        }
        if (s.samples - saved > RATE * 10) { // зникне живлення — файл читатиметься до цього місця
            saved = s.samples;
            writeHeader(s.f, saved);
            fflush(s.f);
#ifndef NILKA_SIM
            fsync(fileno(s.f)); // FAT пише розмір файлу лише так або при закритті
#endif
        }
    }
}

void recordTask(void* p) {
    std::unique_ptr<std::shared_ptr<Recorder::Shared>> arg(static_cast<std::shared_ptr<Recorder::Shared>*>(p));
    Recorder::Shared& s = **arg;
    if (!os::survive("mic rec", [&] { capture(s); })) // записане досі збережеться
        s.error = "out of memory";
    if (s.in->lost())
        os::log("[mic] %s: lost %u samples\n", s.path.c_str(), unsigned(s.in->lost()));
    s.in.reset();
    const bool ok = writeHeader(s.f, s.samples);
    if ((!fs::close(s.f) || !ok) && !s.error)
        s.error = "no space left";
    s.f = nullptr;
    s.finished = true;
}

} // namespace

std::unique_ptr<Recorder> record(const std::string& path, const RecordOptions& o, std::string* error) {
    auto s = std::make_shared<Recorder::Shared>();
    s->path = path;
    s->o = o;
    // Кільце 8 КБ, DMA 3, два стеки 8, буфер 2, файл 4 — ~26 КБ; бракує — сказати до того, як з'явиться файл
    if (NILKA_LITE && !os::roomForScript(26 * 1024)) {
        if (error)
            *error = "out of memory";
        return nullptr;
    }
    s->buf.resize(size_t(BLOCK));
    s->in = open(error);
    if (!s->in)
        return nullptr;
    s->f = fs::open(path, "wb");
    if (NILKA_LITE && s->f)
        setvbuf(s->f, nullptr, _IONBF, 0); // пишемо по 2 КБ — буфер файлу зайвий
    if (!s->f || !writeHeader(s->f, 0)) {
        if (s->f)
            fs::close(s->f);
        if (error)
            *error = "can't write " + path;
        return nullptr;
    }
    // Стек у PSRAM: запис у /flash такий таск передає "flashio" сам
    auto arg = std::make_unique<std::shared_ptr<Recorder::Shared>>(s);
    if (!os::startTask("mic rec", recordTask, arg.get(), (NILKA_LITE ? 4 : 8) * 1024, 2, 0, true)) {
        fs::close(s->f);
        fs::remove(path);
        if (error)
            *error = "out of memory";
        return nullptr;
    }
    arg.release();
    return std::unique_ptr<Recorder>(new Recorder(s));
}

#else // немає мікрофона

struct Recorder::Shared {
    std::atomic<bool> stop{false}, paused{false}, finished{true};
    std::atomic<uint32_t> samples{0};
    std::atomic<const char*> error{nullptr};
};

bool available() {
    return false;
}
bool enabled() {
    return false;
}
bool setEnabled(bool) {
    return false;
}
int gain() {
    return 0;
}
bool setGain(int) {
    return false;
}
bool active() {
    return false;
}
ListenerPtr open(std::string* error) {
    if (error)
        *error = "no microphone on this device";
    return nullptr;
}
Listener::~Listener() = default;
int Listener::read(int16_t*, int, uint32_t) {
    return -1;
}
Level level(int) {
    return {};
}
void spectrum(float* out, int n) {
    for (int i = 0; i < n; i++)
        out[i] = SILENCE_DB;
}
std::unique_ptr<Recorder> record(const std::string&, const RecordOptions&, std::string* error) {
    open(error);
    return nullptr;
}

#endif

Recorder::Recorder(std::shared_ptr<Shared> p) : s(std::move(p)) {
}

Recorder::~Recorder() {
    stop();
}

void Recorder::stop() {
    s->stop = true;
    for (int i = 0; i < 500 && !s->finished; i++) // повільна картка — до 5 с
        os::sleepMs(10);
}

void Recorder::pause(bool v) {
    s->paused = v;
}

Recorder::State Recorder::state() const {
    if (s->finished)
        return s->error.load() ? State::Error : State::Done;
    return s->paused ? State::Paused : State::Recording;
}

float Recorder::seconds() const {
    return float(s->samples) / float(RATE);
}

std::string Recorder::error() const {
    const char* e = s->error;
    return e ? e : "";
}

} // namespace mic
} // namespace nilka
