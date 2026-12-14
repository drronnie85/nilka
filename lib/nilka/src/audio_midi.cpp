// Програвач MIDI (SMF формат 0/1) з власним простим синтезатором: тембр — за групою інструментів General MIDI
// (хвиля + обвідна), канал 10 — ударні (шум / синус зі спадом висоти). Без SoundFont — звучить «чіптюново», зате мало пам'яті.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>

#include "audio.h"
#include "filesystem.h"
#include "os.h"

namespace nilka {
namespace audio {

namespace {

constexpr int MIDI_VOICES = 24;
constexpr int TABLE = 256;

enum WaveKind : uint8_t { W_SINE, W_TRI, W_SAW, W_SQUARE, W_PULSE, W_ORGAN, W_PIANO, W_COUNT };
int16_t (*tables)[TABLE + 1] = nullptr; // [W_COUNT][TABLE + 1], PSRAM; +1 — для інтерполяції без перевірки
bool tablesReady = false;

void buildTables() {
    if (tablesReady)
        return;
    tables = reinterpret_cast<int16_t(*)[TABLE + 1]>(os::permanentLarge<int16_t>(W_COUNT * (TABLE + 1)));
    for (int i = 0; i <= TABLE; i++) {
        const double ph = double(i % TABLE) / TABLE, a = ph * 6.283185307179586;
        const double tri = ph < 0.5 ? ph * 4 - 1 : 3 - ph * 4;
        // Пилка/квадрат з кількох гармонік — менше аліасингу, м'якше
        double saw = 0, sq = 0, pulse = 0;
        for (int h = 1; h <= 12; h++) {
            saw += std::sin(a * h) / h;
            if (h & 1)
                sq += std::sin(a * h) / h;
            pulse += std::sin(a * h) * std::sin(3.14159265 * h * 0.25) / h;
        }
        tables[W_SINE][i] = int16_t(std::sin(a) * 30000);
        tables[W_TRI][i] = int16_t(tri * 30000);
        tables[W_SAW][i] = int16_t(saw * 0.55 * 30000 / 1.0);
        tables[W_SQUARE][i] = int16_t(sq * 30000 / 1.2);
        tables[W_PULSE][i] = int16_t(pulse * 30000 / 1.3);
        tables[W_ORGAN][i] = int16_t((std::sin(a) + 0.5 * std::sin(a * 2) + 0.3 * std::sin(a * 3) + 0.2 * std::sin(a * 4)) * 30000 / 1.7);
        tables[W_PIANO][i] = int16_t((std::sin(a) + 0.4 * std::sin(a * 2) + 0.2 * std::sin(a * 3) + 0.1 * std::sin(a * 5)) * 30000 / 1.5);
    }
    tablesReady = true;
}

struct Patch {
    WaveKind wave;
    float attack, decay, sustain, release; // с, с (до sustain), 0..1, с
};

// За групою GM (програма / 8)
const Patch PATCHES[16] = {
    {W_PIANO, 0.002f, 1.6f, 0.0f, 0.15f},  // піаніно
    {W_SINE, 0.001f, 0.7f, 0.0f, 0.2f},    // хроматичні ударні (дзвіночки)
    {W_ORGAN, 0.01f, 0.05f, 1.0f, 0.06f},  // орган
    {W_SAW, 0.002f, 0.9f, 0.0f, 0.1f},     // гітара
    {W_TRI, 0.005f, 0.4f, 0.6f, 0.06f},    // бас
    {W_SAW, 0.08f, 0.2f, 0.85f, 0.25f},    // струнні
    {W_SAW, 0.06f, 0.2f, 0.8f, 0.25f},     // ансамбль/хор
    {W_PULSE, 0.03f, 0.1f, 0.8f, 0.08f},   // мідні
    {W_SQUARE, 0.02f, 0.1f, 0.8f, 0.06f},  // язичкові
    {W_SINE, 0.03f, 0.1f, 0.9f, 0.08f},    // флейти
    {W_SAW, 0.005f, 0.1f, 0.8f, 0.08f},    // синт-соло
    {W_TRI, 0.2f, 0.3f, 0.9f, 0.4f},       // синт-пади
    {W_TRI, 0.05f, 0.5f, 0.5f, 0.3f},      // синт-ефекти
    {W_SAW, 0.002f, 0.7f, 0.0f, 0.1f},     // етнічні (щипкові)
    {W_SINE, 0.001f, 0.3f, 0.0f, 0.05f},   // перкусійні
    {W_TRI, 0.01f, 0.3f, 0.3f, 0.2f},      // звукові ефекти
};

enum Drum : uint8_t { D_NONE, D_KICK, D_SNARE, D_HAT, D_OPENHAT, D_CYMBAL, D_TOM, D_CLICK };

struct SynthVoice {
    bool on = false;
    uint8_t ch = 0, note = 0;
    uint32_t order = 0;
    // тон
    WaveKind wave = W_SINE;
    uint32_t phase = 0;
    float baseInc = 0; // фаза/кадр без вигину
    // ударні
    Drum drum = D_NONE;
    float pitch = 0, pitchMul = 1; // для kick/tom: частота, множник на кадр
    uint32_t lfsr = 0x1234567u;
    int32_t prevNoise = 0;
    // обвідна
    int stage = 0; // 0 атака, 1 спад, 2 утримання, 3 затухання
    float level = 0, attackStep = 0, decayMul = 1, sustain = 0, releaseMul = 1;
    bool held = false; // note off прийшов, але тримає педаль
    float amp = 0; // гучність ноти (velocity)
};

struct MidiChannel {
    uint8_t program = 0;
    float volume = 100 / 127.0f, expression = 1, pan = 0.5f;
    float bend = 1; // множник частоти
    bool sustain = false;
};

struct Track {
    const uint8_t* p;
    const uint8_t* end;
    uint64_t next = 0; // абсолютний тік наступної події
    uint8_t status = 0;
    bool done = false;
};

uint32_t be32(const uint8_t* p) {
    return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}

bool readVar(const uint8_t*& p, const uint8_t* end, uint32_t& v) {
    v = 0;
    for (int i = 0; i < 4 && p < end; i++) {
        const uint8_t b = *p++;
        v = v << 7 | (b & 0x7F);
        if (!(b & 0x80))
            return true;
    }
    return false;
}

struct MidiFile {
    uint8_t* raw = nullptr;
    size_t size = 0;
    uint16_t division = 96;
    bool smpte = false;
    float smpteTicksPerSec = 0;
    std::vector<std::pair<const uint8_t*, const uint8_t*>> tracks;
    std::string title;
    ~MidiFile() {
        os::reallocLarge(raw, 0);
    }
};

class MidiPlayer : public Stream {
public:
    MidiPlayer(std::shared_ptr<MidiFile> f, uint32_t rate) : f(std::move(f)), outRate(rate) {
        buildTables();
        reset();
    }

    uint32_t rate() const override {
        return outRate;
    }
    float duration() const override {
        return dur;
    }
    std::string title() const override {
        return f->title;
    }
    bool rewind() override {
        reset();
        return true;
    }
    void setDuration(float d) {
        dur = d;
    }

    size_t read(int16_t* lr, size_t frames) override {
        size_t done = 0;
        while (done < frames) {
            if (!songDone && pending < 1) {
                events();
                continue;
            }
            if (songDone) {
                if (!anyVoice() || tail > outRate * 3) // хвости нот дозвучують, але не довше 3 с
                    break;
            }
            size_t n = frames - done;
            if (!songDone && double(n) > pending)
                n = size_t(pending) ? size_t(pending) : 1;
            if (n > 64)
                n = 64; // обвідні й вигин оновлюються блоками
            render(lr + done * 2, n);
            done += n;
            if (songDone)
                tail += uint32_t(n);
            else
                pending -= double(n);
        }
        return done;
    }

    uint64_t measure(uint32_t maxSeconds) {
        uint64_t frames = 0;
        const double limit = double(maxSeconds) * outRate;
        double t = 0;
        while (!songDone && t < limit) {
            events(false);
            t += pending;
            pending = 0;
        }
        frames = uint64_t(t);
        return frames;
    }

private:
    void reset() {
        tracks.clear();
        for (auto& t : f->tracks) {
            Track tr{t.first, t.second};
            uint32_t d;
            if (readVar(tr.p, tr.end, d))
                tr.next = d;
            else
                tr.done = true;
            tracks.push_back(tr);
        }
        for (auto& c : chans)
            c = MidiChannel();
        for (auto& v : voices)
            v = SynthVoice();
        usPerQuarter = 500000;
        updateTempo();
        now = 0;
        pending = 0;
        songDone = false;
        tail = 0;
    }

    void updateTempo() {
        if (f->smpte)
            samplesPerTick = double(outRate) / f->smpteTicksPerSec;
        else
            samplesPerTick = double(outRate) * usPerQuarter / 1e6 / f->division;
    }

    bool anyVoice() const {
        for (const auto& v : voices)
            if (v.on)
                return true;
        return false;
    }

    // Обробити всі події на поточному тіку; pending — скільки кадрів до наступної
    void events(bool sound = true) {
        for (;;) {
            Track* best = nullptr;
            for (Track& t : tracks)
                if (!t.done && (!best || t.next < best->next))
                    best = &t;
            if (!best) {
                songDone = true;
                return;
            }
            if (best->next > now) {
                pending += double(best->next - now) * samplesPerTick;
                now = best->next;
                return;
            }
            event(*best, sound);
            if (!best->done) {
                uint32_t d;
                if (readVar(best->p, best->end, d))
                    best->next += d;
                else
                    best->done = true;
            }
        }
    }

    void event(Track& t, bool sound) {
        if (t.p >= t.end) {
            t.done = true;
            return;
        }
        uint8_t st = *t.p;
        if (st & 0x80) {
            t.p++;
            if (st < 0xF0)
                t.status = st;
        } else {
            st = t.status; // running status
            if (!st) {
                t.done = true;
                return;
            }
        }
        if (st == 0xFF) {
            if (t.p >= t.end) {
                t.done = true;
                return;
            }
            const uint8_t type = *t.p++;
            uint32_t len;
            if (!readVar(t.p, t.end, len) || t.p + len > t.end) {
                t.done = true;
                return;
            }
            if (type == 0x51 && len == 3) {
                usPerQuarter = uint32_t(t.p[0]) << 16 | uint32_t(t.p[1]) << 8 | t.p[2];
                if (!usPerQuarter)
                    usPerQuarter = 500000;
                updateTempo();
            } else if (type == 0x2F) {
                t.done = true;
            }
            t.p += len;
            return;
        }
        if (st == 0xF0 || st == 0xF7) {
            uint32_t len;
            if (!readVar(t.p, t.end, len) || t.p + len > t.end) {
                t.done = true;
                return;
            }
            t.p += len;
            return;
        }
        const uint8_t type = st & 0xF0, ch = st & 0x0F;
        const int nData = (type == 0xC0 || type == 0xD0) ? 1 : 2;
        if (t.p + nData > t.end) {
            t.done = true;
            return;
        }
        const uint8_t a = t.p[0], b = nData > 1 ? t.p[1] : 0;
        t.p += nData;
        if (!sound)
            return;
        MidiChannel& c = chans[ch];
        switch (type) {
            case 0x90:
                if (b) {
                    noteOn(ch, a, b);
                    break;
                }
                // fallthrough: velocity 0 = note off
            case 0x80:
                noteOff(ch, a);
                break;
            case 0xB0:
                switch (a) {
                    case 7:
                        c.volume = b / 127.0f;
                        break;
                    case 10:
                        c.pan = b / 127.0f;
                        break;
                    case 11:
                        c.expression = b / 127.0f;
                        break;
                    case 64:
                        c.sustain = b >= 64;
                        if (!c.sustain)
                            for (auto& v : voices)
                                if (v.on && v.ch == ch && v.held) {
                                    v.held = false;
                                    v.stage = 3;
                                }
                        break;
                    case 120:
                    case 123:
                        for (auto& v : voices)
                            if (v.on && v.ch == ch)
                                v.stage = 3;
                        break;
                    case 121:
                        c.volume = 100 / 127.0f;
                        c.expression = 1;
                        c.pan = 0.5f;
                        c.bend = 1;
                        c.sustain = false;
                        break;
                    default:
                        break;
                }
                break;
            case 0xC0:
                c.program = a;
                break;
            case 0xE0: {
                const int v = (int(b) << 7 | a) - 8192; // ±2 півтони
                c.bend = float(std::pow(2.0, v / 8192.0 * 2.0 / 12.0));
                break;
            }
            default:
                break;
        }
    }

    SynthVoice& allocVoice() {
        SynthVoice* best = nullptr;
        for (auto& v : voices)
            if (!v.on)
                return v;
        for (auto& v : voices) // спершу ті, що затухають
            if (v.stage == 3 && (!best || v.order < best->order))
                best = &v;
        if (!best)
            for (auto& v : voices)
                if (!best || v.order < best->order)
                    best = &v;
        return *best;
    }

    float stepFor(float seconds, float from, float to) const {
        // множник на кадр, щоб за seconds пройти від from до to (експонента)
        const float frames = seconds * outRate;
        return frames < 1 ? 0 : std::pow(to / from, 1.0f / frames);
    }

    void noteOn(uint8_t ch, uint8_t note, uint8_t vel) {
        // та сама нота на тому ж каналі — перезапуск
        for (auto& v : voices)
            if (v.on && v.ch == ch && v.note == note && v.stage != 3)
                v.stage = 3;
        SynthVoice& v = allocVoice();
        v = SynthVoice();
        v.on = true;
        v.ch = ch;
        v.note = note;
        v.order = ++orderCounter;
        v.amp = vel / 127.0f;
        v.lfsr = 0x1234567u ^ (note * 2654435761u);
        if (ch == 9) {
            setupDrum(v, note);
            return;
        }
        const Patch& p = PATCHES[(chans[ch].program >> 3) & 15];
        v.wave = p.wave;
        v.baseInc = float(440.0 * std::pow(2.0, (note - 69) / 12.0) * 4294967296.0 / outRate);
        v.attackStep = 1.0f / (p.attack * outRate + 1);
        v.sustain = p.sustain;
        v.decayMul = stepFor(p.decay, 1.0f, p.sustain > 0.01f ? p.sustain : 0.001f);
        v.releaseMul = stepFor(p.release, 1.0f, 0.001f);
        v.stage = 0;
    }

    void setupDrum(SynthVoice& v, uint8_t note) {
        float decay = 0.1f;
        switch (note) {
            case 35:
            case 36:
                v.drum = D_KICK, v.pitch = 160, decay = 0.25f;
                v.pitchMul = stepFor(0.08f, 160, 45);
                break;
            case 38:
            case 40:
                v.drum = D_SNARE, v.pitch = 190, decay = 0.16f;
                break;
            case 42:
            case 44:
                v.drum = D_HAT, decay = 0.05f;
                break;
            case 46:
                v.drum = D_OPENHAT, decay = 0.3f;
                break;
            case 49:
            case 52:
            case 55:
            case 57:
                v.drum = D_CYMBAL, decay = 0.9f;
                break;
            case 51:
            case 53:
            case 59:
                v.drum = D_CYMBAL, decay = 0.45f;
                break;
            case 41:
            case 43:
            case 45:
            case 47:
            case 48:
            case 50:
                v.drum = D_TOM, v.pitch = 80.0f + (note - 41) * 18.0f, decay = 0.3f;
                v.pitchMul = stepFor(0.2f, v.pitch, v.pitch * 0.6f);
                break;
            default:
                v.drum = D_CLICK, decay = 0.06f;
                break;
        }
        v.level = 1;
        v.stage = 1;
        v.sustain = 0;
        v.decayMul = stepFor(decay, 1.0f, 0.001f);
        v.releaseMul = v.decayMul;
    }

    void noteOff(uint8_t ch, uint8_t note) {
        if (ch == 9)
            return; // ударні затухають самі
        for (auto& v : voices)
            if (v.on && v.ch == ch && v.note == note && v.stage != 3) {
                if (chans[ch].sustain)
                    v.held = true;
                else
                    v.stage = 3;
            }
    }

    inline int32_t noise(SynthVoice& v) {
        v.lfsr ^= v.lfsr << 13;
        v.lfsr ^= v.lfsr >> 17;
        v.lfsr ^= v.lfsr << 5;
        return int32_t(v.lfsr & 0xFFFF) - 32768;
    }

    void render(int16_t* out, size_t n) {
        float acc[64 * 2];
        memset(acc, 0, sizeof(float) * n * 2);
        for (auto& v : voices) {
            if (!v.on)
                continue;
            const MidiChannel& c = chans[v.ch];
            const float gain = v.amp * c.volume * c.expression * 0.22f;
            const float lg = gain * (c.pan <= 0.5f ? 1.0f : (1 - c.pan) * 2), rg = gain * (c.pan >= 0.5f ? 1.0f : c.pan * 2);
            const uint32_t inc = uint32_t(v.baseInc * c.bend);
            const int16_t* tab = tables[v.wave];
            for (size_t i = 0; i < n; i++) {
                // обвідна
                switch (v.stage) {
                    case 0:
                        v.level += v.attackStep;
                        if (v.level >= 1) {
                            v.level = 1;
                            v.stage = 1;
                        }
                        break;
                    case 1:
                        v.level *= v.decayMul;
                        if (v.level <= v.sustain || v.level < 0.001f) {
                            v.level = v.sustain;
                            v.stage = 2;
                        }
                        break;
                    case 3:
                        v.level *= v.releaseMul;
                        break;
                    default:
                        break;
                }
                if (v.level < 0.001f && v.stage >= 1) {
                    v.on = false;
                    break;
                }
                int32_t s;
                if (v.drum == D_NONE) {
                    const uint32_t idx = v.phase >> 24;
                    const int32_t fr = int32_t((v.phase >> 16) & 0xFF);
                    s = tab[idx] + (((tab[idx + 1] - tab[idx]) * fr) >> 8);
                    v.phase += inc;
                } else {
                    switch (v.drum) {
                        case D_KICK:
                        case D_TOM:
                            s = tables[W_SINE][v.phase >> 24];
                            v.phase += uint32_t(v.pitch * 4294967296.0f / outRate);
                            v.pitch *= v.pitchMul;
                            if (v.drum == D_KICK && v.pitch < 45)
                                v.pitch = 45;
                            break;
                        case D_SNARE:
                            s = (noise(v) * 2 + tables[W_SINE][v.phase >> 24]) / 3;
                            v.phase += uint32_t(v.pitch * 4294967296.0f / outRate);
                            break;
                        case D_HAT:
                        case D_OPENHAT:
                        case D_CYMBAL: { // шум з «високочастотним» фільтром — різниця сусідніх
                            const int32_t nz = noise(v);
                            s = (nz - v.prevNoise) / 2;
                            v.prevNoise = nz;
                            break;
                        }
                        default:
                            s = noise(v) / 2;
                            break;
                    }
                }
                const float x = float(s) * v.level;
                acc[i * 2] += x * lg;
                acc[i * 2 + 1] += x * rg;
            }
        }
        for (size_t i = 0; i < n * 2; i++) {
            float x = acc[i];
            // м'яке обмеження замість жорсткого кліпу
            if (x > 24000)
                x = 24000 + (x - 24000) * 0.25f;
            else if (x < -24000)
                x = -24000 + (x + 24000) * 0.25f;
            out[i] = int16_t(x > 32767 ? 32767 : x < -32768 ? -32768 : x);
        }
    }

    std::shared_ptr<MidiFile> f;
    uint32_t outRate;
    std::vector<Track> tracks;
    MidiChannel chans[16];
    SynthVoice voices[MIDI_VOICES];
    uint32_t orderCounter = 0;
    uint32_t usPerQuarter = 500000;
    double samplesPerTick = 1;
    uint64_t now = 0;
    double pending = 0;
    bool songDone = false;
    uint32_t tail = 0;
    float dur = 0;
};

} // namespace

StreamPtr openMidiStream(const std::string& path, std::string* error) {
    auto fail = [&](const char* why) {
        if (error)
            *error = why;
        return StreamPtr();
    };
    FILE* fp = fs::open(path, "rb");
    if (!fp)
        return fail("can't open");
    fseek(fp, 0, SEEK_END);
    const long size = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    if (size < 22 || size > 4 * 1024 * 1024) {
        fclose(fp);
        return fail("not a MIDI file");
    }
    auto m = std::make_shared<MidiFile>();
    m->raw = static_cast<uint8_t*>(os::reallocLarge(nullptr, size_t(size)));
    if (!m->raw) {
        fclose(fp);
        return fail("out of memory");
    }
    const size_t got = fread(m->raw, 1, size_t(size), fp);
    fclose(fp);
    if (got != size_t(size))
        return fail("read error");
    m->size = size_t(size);
    const uint8_t* d = m->raw;
    const uint8_t* end = d + size;
    // RIFF RMID — MIDI всередині
    if (!memcmp(d, "RIFF", 4) && size > 20 && !memcmp(d + 8, "RMID", 4)) {
        const uint8_t* p = d + 12;
        while (p + 8 <= end && memcmp(p, "data", 4))
            p += 8 + (p[4] | p[5] << 8 | p[6] << 16 | uint32_t(p[7]) << 24);
        if (p + 8 > end)
            return fail("bad RMID");
        d = p + 8;
    }
    if (memcmp(d, "MThd", 4) || be32(d + 4) < 6)
        return fail("not a MIDI file");
    const uint16_t format = uint16_t(d[8] << 8 | d[9]);
    const uint16_t ntracks = uint16_t(d[10] << 8 | d[11]);
    const uint16_t div = uint16_t(d[12] << 8 | d[13]);
    if (format > 1)
        return fail("MIDI format 2 is not supported");
    if (div & 0x8000) {
        m->smpte = true;
        const int fps = -int8_t(div >> 8);
        m->smpteTicksPerSec = float((fps == 29 ? 29.97 : fps) * (div & 0xFF));
        if (m->smpteTicksPerSec <= 0)
            return fail("bad MIDI timing");
    } else {
        m->division = div ? div : 96;
    }
    const uint8_t* p = d + 8 + be32(d + 4);
    for (int i = 0; i < ntracks && p + 8 <= end; i++) {
        const uint32_t len = be32(p + 4);
        const uint8_t* body = p + 8;
        const uint8_t* bend = body + len > end ? end : body + len;
        if (!memcmp(p, "MTrk", 4))
            m->tracks.push_back({body, bend});
        p = body + len;
    }
    if (m->tracks.empty())
        return fail("no tracks");
    // Назва — перша мета-подія 0x03 першої доріжки
    {
        const uint8_t* q = m->tracks[0].first;
        const uint8_t* e = m->tracks[0].second;
        for (int k = 0; k < 16 && q + 4 < e; k++) {
            uint32_t dt;
            if (!readVar(q, e, dt) || q + 2 > e || q[0] != 0xFF)
                break;
            const uint8_t type = q[1];
            q += 2;
            uint32_t len;
            if (!readVar(q, e, len) || q + len > e)
                break;
            if (type == 0x03 && len) {
                for (uint32_t j = 0; j < len && j < 64; j++)
                    m->title += char(q[j] >= 32 && q[j] < 127 ? q[j] : ' ');
                break;
            }
            q += len;
        }
    }
    MidiPlayer probe(m, RATE);
    const float dur = float(double(probe.measure(60 * 60)) / RATE);
    auto pl = std::unique_ptr<MidiPlayer>(new MidiPlayer(m, RATE));
    pl->setDuration(dur);
    return StreamPtr(pl.release());
}

} // namespace audio
} // namespace nilka
