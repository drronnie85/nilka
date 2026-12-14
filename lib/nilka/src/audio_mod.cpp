// Програвач MOD (ProTracker і сумісні: M.K., M!K!, FLT4/8, 4CHN..8CHN, xxCH). Власна реалізація.
// Ефекти: 0 арпеджіо, 1/2 портаменто, 3 тонове портаменто, 4 вібрато, 5/6, 7 тремоло, 8 панорама, 9 зсув семпла,
// A гучність, B перехід, C гучність, D розрив, F швидкість/темп; E1 E2 E5 E6 E9 EA EB EC ED EE.
#include <cctype>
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

constexpr double PAL_CLOCK = 7093789.2;

struct ModSample {
    const int8_t* data = nullptr;
    uint32_t len = 0, loopStart = 0, loopLen = 0; // у байтах
    int8_t finetune = 0;
    uint8_t volume = 0;
};

struct Module {
    std::string title;
    int channels = 4;
    int songLen = 0;
    uint8_t order[128] = {};
    int patterns = 0;
    uint8_t* raw = nullptr; // увесь файл (PSRAM)
    const uint8_t* pat = nullptr;
    ModSample samples[32];
    ~Module() {
        os::reallocLarge(raw, 0);
    }
    const uint8_t* cell(int p, int row, int ch) const {
        return pat + ((size_t(p) * 64 + size_t(row)) * size_t(channels) + size_t(ch)) * 4;
    }
};

const uint8_t SINE[32] = {0, 24, 49, 74, 97, 120, 141, 161, 180, 197, 212, 224, 235, 244, 250, 253,
                          255, 253, 250, 244, 235, 224, 212, 197, 180, 161, 141, 120, 97, 74, 49, 24};

struct Channel {
    const ModSample* smp = nullptr;
    uint64_t pos = 0; // 32.32
    bool active = false;
    int period = 0, basePeriod = 0, target = 0;
    int finetune = 0;
    int volume = 0, outVol = 0;
    int pan = 64; // 0..128
    uint8_t fx = 0, param = 0;
    uint8_t portaSpeed = 0, vibSpeed = 0, vibDepth = 0, vibPos = 0, tremSpeed = 0, tremDepth = 0, tremPos = 0;
    uint8_t offsetMem = 0;
    int loopRow = 0, loopCount = 0;
    int delayTick = -1;
    int notePeriod = 0;
    int noteSample = 0;
    int arp = 0; // півтонів зверху у цьому тіку
};

class ModPlayer : public Stream {
public:
    ModPlayer(std::shared_ptr<Module> m, uint32_t rate) : m(std::move(m)), outRate(rate) {
        reset();
    }

    uint32_t rate() const override {
        return outRate;
    }
    float duration() const override {
        return dur;
    }
    std::string title() const override {
        return m->title;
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
        while (done < frames && !ended) {
            if (tickLeft == 0) {
                tick();
                if (ended)
                    break;
                tickLeft = samplesPerTick();
            }
            size_t n = frames - done;
            if (n > tickLeft)
                n = tickLeft;
            mix(lr + done * 2, n);
            done += n;
            tickLeft -= uint32_t(n);
        }
        return done;
    }

    // Пропустити без мікшування (для тривалості); повертає кадри
    uint64_t measure(uint32_t maxSeconds) {
        uint64_t frames = 0;
        const uint64_t limit = uint64_t(maxSeconds) * outRate;
        while (!ended && frames < limit) {
            tick();
            if (ended)
                break;
            frames += samplesPerTick();
        }
        return frames;
    }

private:
    uint32_t samplesPerTick() const {
        return uint32_t(outRate * 5 / (uint32_t(tempo) * 2));
    }

    void reset() {
        ch.assign(size_t(m->channels), Channel());
        for (int i = 0; i < m->channels; i++) {
            const int k = i % 4;
            ch[size_t(i)].pan = (k == 0 || k == 3) ? 32 : 96; // Amiga LRRL, не до кінця — у навушниках приємніше
        }
        speed = 6;
        tempo = 125;
        orderPos = 0;
        row = 0;
        tickNo = 0;
        tickLeft = 0;
        patDelay = 0;
        ended = false;
        memset(visited, 0, sizeof(visited));
        nextOrder = -1;
        nextRow = 0;
        firstTick = true;
        curOrder = -1;
    }

    static int clampPeriod(int p) {
        return p < 28 ? 28 : p > 6848 ? 6848 : p;
    }

    static int arpPeriod(int period, int semis) {
        return semis ? int(period / std::pow(2.0, semis / 12.0) + 0.5) : period;
    }

    void trigger(Channel& c) {
        c.pos = 0;
        c.active = c.smp && c.smp->len > 2;
        c.vibPos = 0;
        c.tremPos = 0;
    }

    // false — затримка патерна (EEx): той самий рядок без нових нот
    bool advanceRow() {
        if (patDelay > 0) {
            patDelay--;
            return false;
        }
        if (nextOrder >= 0) {
            orderPos = nextOrder;
            row = nextRow;
            nextOrder = -1;
        } else if (++row >= 64) {
            row = 0;
            orderPos++;
        }
        if (orderPos >= m->songLen)
            ended = true;
        return true;
    }

    // Новий рядок (тік 0)
    void processRow() {
        if (orderPos >= m->songLen) {
            ended = true;
            return;
        }
        if (orderPos != curOrder) {
            if (visited[orderPos]) { // повернулись на вже зіграну позицію — пісня закінчилась
                ended = true;
                return;
            }
            visited[orderPos] = true;
            curOrder = orderPos;
        }
        const int p = m->order[orderPos];
        for (int i = 0; i < m->channels; i++) {
            Channel& c = ch[size_t(i)];
            const uint8_t* d = m->cell(p, row, i);
            const int sample = (d[0] & 0xF0) | (d[2] >> 4);
            const int period = ((d[0] & 0x0F) << 8) | d[1];
            c.fx = d[2] & 0x0F;
            c.param = d[3];
            c.arp = 0;
            const int x = c.param >> 4, y = c.param & 0x0F;
            if (sample > 0 && sample <= 31) {
                c.smp = &m->samples[sample];
                c.volume = c.smp->volume;
                c.finetune = c.smp->finetune;
            }
            if (c.fx == 0xE && x == 5)
                c.finetune = y >= 8 ? y - 16 : y;
            c.delayTick = -1;
            if (period) {
                const int tuned = int(period * std::pow(2.0, -c.finetune / 96.0) + 0.5);
                if (c.fx == 3 || c.fx == 5) {
                    c.target = tuned;
                } else if (c.fx == 0xE && x == 0xD && y) {
                    c.notePeriod = tuned; // затримка ноти
                    c.delayTick = y;
                } else {
                    c.period = c.basePeriod = tuned;
                    trigger(c);
                }
            }
            switch (c.fx) {
                case 0x3:
                    if (c.param)
                        c.portaSpeed = c.param;
                    break;
                case 0x4:
                    if (x)
                        c.vibSpeed = uint8_t(x);
                    if (y)
                        c.vibDepth = uint8_t(y);
                    break;
                case 0x7:
                    if (x)
                        c.tremSpeed = uint8_t(x);
                    if (y)
                        c.tremDepth = uint8_t(y);
                    break;
                case 0x8:
                    c.pan = c.param * 128 / 255;
                    break;
                case 0x9:
                    if (c.param)
                        c.offsetMem = c.param;
                    if (period && c.smp) {
                        c.pos = uint64_t(c.offsetMem) * 256 << 32;
                        if ((c.pos >> 32) >= c.smp->len)
                            c.active = false;
                    }
                    break;
                case 0xB:
                    nextOrder = c.param;
                    nextRow = 0;
                    break;
                case 0xC:
                    c.volume = c.param > 64 ? 64 : c.param;
                    break;
                case 0xD:
                    if (nextOrder < 0)
                        nextOrder = orderPos + 1;
                    nextRow = x * 10 + y;
                    if (nextRow > 63)
                        nextRow = 0;
                    break;
                case 0xE:
                    switch (x) {
                        case 0x1:
                            c.period = c.basePeriod = clampPeriod(c.basePeriod - y);
                            break;
                        case 0x2:
                            c.period = c.basePeriod = clampPeriod(c.basePeriod + y);
                            break;
                        case 0x6:
                            if (y == 0) {
                                c.loopRow = row;
                            } else {
                                if (c.loopCount == 0)
                                    c.loopCount = y;
                                else
                                    c.loopCount--;
                                if (c.loopCount) {
                                    nextOrder = orderPos;
                                    nextRow = c.loopRow;
                                }
                            }
                            break;
                        case 0x8:
                            c.pan = y * 128 / 15;
                            break;
                        case 0xA:
                            c.volume = c.volume + y > 64 ? 64 : c.volume + y;
                            break;
                        case 0xB:
                            c.volume = c.volume - y < 0 ? 0 : c.volume - y;
                            break;
                        case 0xC:
                            if (y == 0)
                                c.volume = 0;
                            break;
                        case 0xE:
                            patDelay = y;
                            break;
                        default:
                            break;
                    }
                    break;
                case 0xF:
                    if (c.param == 0)
                        break;
                    if (c.param < 32)
                        speed = c.param;
                    else
                        tempo = c.param;
                    break;
                default:
                    break;
            }
        }
    }

    void volSlide(Channel& c) {
        const int x = c.param >> 4, y = c.param & 0x0F;
        c.volume += x ? x : -y;
        c.volume = c.volume < 0 ? 0 : c.volume > 64 ? 64 : c.volume;
    }

    void tonePorta(Channel& c) {
        if (!c.target)
            return;
        if (c.basePeriod < c.target) {
            c.basePeriod += c.portaSpeed;
            if (c.basePeriod > c.target)
                c.basePeriod = c.target;
        } else if (c.basePeriod > c.target) {
            c.basePeriod -= c.portaSpeed;
            if (c.basePeriod < c.target)
                c.basePeriod = c.target;
        }
        c.period = c.basePeriod;
    }

    void vibrato(Channel& c) {
        const int delta = SINE[c.vibPos & 31] * c.vibDepth / 128;
        c.period = c.basePeriod + ((c.vibPos & 32) ? -delta : delta);
        c.vibPos = uint8_t((c.vibPos + c.vibSpeed) & 63);
    }

    // Ефекти тіків > 0
    void processTick() {
        for (Channel& c : ch) {
            const int x = c.param >> 4, y = c.param & 0x0F;
            c.period = c.basePeriod;
            c.arp = 0;
            switch (c.fx) {
                case 0x0:
                    if (c.param)
                        c.arp = (tickNo % 3) == 1 ? x : (tickNo % 3) == 2 ? y : 0;
                    break;
                case 0x1:
                    c.period = c.basePeriod = clampPeriod(c.basePeriod - c.param);
                    break;
                case 0x2:
                    c.period = c.basePeriod = clampPeriod(c.basePeriod + c.param);
                    break;
                case 0x3:
                    tonePorta(c);
                    break;
                case 0x4:
                    vibrato(c);
                    break;
                case 0x5:
                    tonePorta(c);
                    volSlide(c);
                    break;
                case 0x6:
                    vibrato(c);
                    volSlide(c);
                    break;
                case 0x7:
                    c.tremPos = uint8_t((c.tremPos + c.tremSpeed) & 63);
                    break;
                case 0xA:
                    volSlide(c);
                    break;
                case 0xE:
                    if (x == 0x9 && y && tickNo % y == 0)
                        trigger(c);
                    else if (x == 0xC && tickNo == y)
                        c.volume = 0;
                    else if (x == 0xD && tickNo == c.delayTick) {
                        c.period = c.basePeriod = c.notePeriod;
                        trigger(c);
                    }
                    break;
                default:
                    break;
            }
        }
    }

    void tick() {
        if (firstTick) {
            firstTick = false;
            tickNo = 0;
            processRow();
        } else if (++tickNo >= speed) {
            tickNo = 0;
            const bool next = advanceRow();
            if (ended)
                return;
            if (next)
                processRow();
            else
                processTick();
        } else {
            processTick();
        }
        if (ended)
            return;
        // вихідна гучність і крок
        for (Channel& c : ch) {
            int v = c.volume;
            if (c.fx == 0x7) {
                const int delta = SINE[c.tremPos & 31] * c.tremDepth / 64;
                v += (c.tremPos & 32) ? -delta : delta;
                v = v < 0 ? 0 : v > 64 ? 64 : v;
            }
            c.outVol = v;
        }
    }

    void mix(int16_t* out, size_t n) {
        static int32_t* const acc = os::permanentLarge<int32_t>(1152 * 2); // PSRAM
        while (n) {
            const size_t k = n < 1152 ? n : 1152;
            memset(acc, 0, k * 8);
            for (Channel& c : ch) {
                if (!c.active || !c.smp || !c.period || !c.outVol)
                    continue;
                const int per = clampPeriod(arpPeriod(c.period, c.arp));
                const uint64_t step = uint64_t(PAL_CLOCK / (per * 2.0) / outRate * 4294967296.0);
                const ModSample& s = *c.smp;
                const bool looped = s.loopLen > 2;
                const uint32_t end = looped ? s.loopStart + s.loopLen : s.len;
                const int lv = c.outVol * (128 - c.pan) / 64, rv = c.outVol * c.pan / 64; // 0..128
                for (size_t i = 0; i < k; i++) {
                    uint32_t idx = uint32_t(c.pos >> 32);
                    if (idx >= end) {
                        if (!looped) {
                            c.active = false;
                            break;
                        }
                        c.pos -= uint64_t(s.loopLen) << 32;
                        idx = uint32_t(c.pos >> 32);
                    }
                    uint32_t idx1 = idx + 1;
                    if (idx1 >= end)
                        idx1 = looped ? s.loopStart : idx;
                    const int32_t f = int32_t((c.pos >> 24) & 0xFF);
                    const int32_t a = s.data[idx], b = s.data[idx1];
                    const int32_t v = (a << 8) + (b - a) * f; // 16 біт
                    acc[i * 2] += v * lv >> 7;
                    acc[i * 2 + 1] += v * rv >> 7;
                    c.pos += step;
                }
            }
            const int shift = m->channels <= 4 ? 1 : m->channels <= 8 ? 2 : 3;
            for (size_t i = 0; i < k * 2; i++) {
                const int32_t v = acc[i] >> shift;
                out[i] = int16_t(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
            }
            out += k * 2;
            n -= k;
        }
    }

    std::shared_ptr<Module> m;
    uint32_t outRate;
    std::vector<Channel> ch;
    int speed = 6, tempo = 125;
    int orderPos = 0, row = 0, tickNo = 0, patDelay = 0;
    int nextOrder = -1, nextRow = 0, curOrder = -1;
    uint32_t tickLeft = 0;
    bool ended = false, firstTick = true;
    bool visited[128] = {};
    float dur = 0;
};

uint16_t be16(const uint8_t* p) {
    return uint16_t(p[0] << 8 | p[1]);
}

} // namespace

StreamPtr openModStream(const std::string& path, std::string* error) {
    auto fail = [&](const char* why) {
        if (error)
            *error = why;
        return StreamPtr();
    };
    FILE* f = fs::open(path, "rb");
    if (!f)
        return fail("can't open");
    fseek(f, 0, SEEK_END);
    const long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size < 1084) {
        fclose(f);
        return fail("not a MOD file");
    }
    auto m = std::make_shared<Module>();
    m->raw = static_cast<uint8_t*>(os::reallocLarge(nullptr, size_t(size)));
    if (!m->raw) {
        fclose(f);
        return fail("out of memory");
    }
    const size_t got = fread(m->raw, 1, size_t(size), f);
    fclose(f);
    if (got != size_t(size))
        return fail("read error");
    const uint8_t* d = m->raw;
    const char* sig = reinterpret_cast<const char*>(d + 1080);
    int channels = 0;
    if (!memcmp(sig, "M.K.", 4) || !memcmp(sig, "M!K!", 4) || !memcmp(sig, "FLT4", 4) || !memcmp(sig, "4CHN", 4))
        channels = 4;
    else if (!memcmp(sig, "FLT8", 4) || !memcmp(sig, "8CHN", 4) || !memcmp(sig, "OCTA", 4) || !memcmp(sig, "CD81", 4))
        channels = 8;
    else if (sig[1] == 'C' && sig[2] == 'H' && sig[3] == 'N' && sig[0] >= '1' && sig[0] <= '9')
        channels = sig[0] - '0';
    else if (sig[2] == 'C' && (sig[3] == 'H' || sig[3] == 'N') && isdigit(static_cast<unsigned char>(sig[0])) &&
             isdigit(static_cast<unsigned char>(sig[1])))
        channels = (sig[0] - '0') * 10 + (sig[1] - '0');
    if (channels < 1 || channels > 32)
        return fail("unsupported MOD (need M.K./xCHN)");
    m->channels = channels;
    char title[21] = {};
    memcpy(title, d, 20);
    for (char& c : title)
        if (c && (c < 32 || c > 126))
            c = ' ';
    m->title = title;
    while (!m->title.empty() && m->title.back() == ' ')
        m->title.pop_back();
    m->songLen = d[950];
    if (m->songLen < 1 || m->songLen > 128)
        return fail("bad song length");
    memcpy(m->order, d + 952, 128);
    int maxPat = 0;
    for (int i = 0; i < 128; i++)
        if (m->order[i] > maxPat)
            maxPat = m->order[i];
    m->patterns = maxPat + 1;
    const size_t patBytes = size_t(m->patterns) * 64 * size_t(channels) * 4;
    if (1084 + patBytes > size_t(size))
        return fail("truncated MOD");
    m->pat = d + 1084;
    size_t off = 1084 + patBytes;
    for (int i = 1; i <= 31; i++) {
        const uint8_t* h = d + 20 + (i - 1) * 30;
        ModSample& s = m->samples[i];
        s.len = uint32_t(be16(h + 22)) * 2;
        s.finetune = int8_t((h[24] & 0x0F) >= 8 ? (h[24] & 0x0F) - 16 : (h[24] & 0x0F));
        s.volume = h[25] > 64 ? 64 : h[25];
        s.loopStart = uint32_t(be16(h + 26)) * 2;
        s.loopLen = uint32_t(be16(h + 28)) * 2;
        if (off + s.len > size_t(size))
            s.len = off < size_t(size) ? uint32_t(size_t(size) - off) : 0;
        s.data = reinterpret_cast<const int8_t*>(d + off);
        if (s.loopStart >= s.len) {
            s.loopStart = 0;
            s.loopLen = 0;
        } else if (s.loopStart + s.loopLen > s.len) {
            s.loopLen = s.len - s.loopStart;
        }
        off += s.len;
    }
    // Тривалість — сухим прогоном (без мікшування)
    ModPlayer probe(m, RATE);
    const float dur = float(double(probe.measure(30 * 60)) / RATE);
    auto p = std::unique_ptr<ModPlayer>(new ModPlayer(m, RATE));
    p->setDuration(dur);
    return StreamPtr(p.release());
}

} // namespace audio
} // namespace nilka
