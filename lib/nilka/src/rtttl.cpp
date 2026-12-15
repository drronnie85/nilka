#include "rtttl.h"

#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdlib>

#include "buzzer.h"
#include "os.h"

namespace nilka {
namespace rtttl {

namespace {

constexpr size_t MAX_TONES = 512;

// Півтони від C у межах октави: c d e f g a b
constexpr int SEMI[] = {9, 11, 0, 2, 4, 5, 7}; // a b c d e f g

uint16_t freqOf(int semitone, int octave) {
    // MIDI-номер: C4 = 60, A4 = 69 = 440 Гц
    const int midi = (octave + 1) * 12 + semitone;
    const double f = 440.0 * std::pow(2.0, (midi - 69) / 12.0);
    return uint16_t(f < 1 ? 1 : (f > 20000 ? 20000 : f));
}

bool fail(std::string* err, const std::string& e) {
    if (err)
        *err = e;
    return false;
}

void skipSpaces(const std::string& s, size_t& i) {
    while (i < s.size() && isspace((unsigned char)s[i]))
        i++;
}

int readInt(const std::string& s, size_t& i) {
    int v = 0;
    bool any = false;
    while (i < s.size() && isdigit((unsigned char)s[i])) {
        v = v * 10 + (s[i++] - '0');
        any = true;
        if (v > 100000)
            v = 100000;
    }
    return any ? v : -1;
}

struct Job {
    Player::State* st;
    uint32_t gen;
    std::vector<Tone> tones;
    audio::Wave wave;
    int volume;
    bool system;
};

bool speaker(Output o) {
    return o != Output::Buzzer && audio::available();
}

bool fail2(std::string* err, const char* e) {
    if (err)
        *err = e;
    return false;
}

} // namespace

bool parse(const std::string& text, std::vector<Tone>& out, std::string* name, std::string* err) {
    out.clear();
    const size_t c1 = text.find(':');
    const size_t c2 = c1 == std::string::npos ? std::string::npos : text.find(':', c1 + 1);
    if (c2 == std::string::npos)
        return fail(err, "rtttl: expected 'name:settings:notes'");
    if (name)
        *name = text.substr(0, c1);
    int defDur = 4, defOct = 6, bpm = 63;
    // Налаштування: d=4,o=5,b=120 (будь-який порядок)
    for (size_t i = c1 + 1; i < c2;) {
        skipSpaces(text, i);
        if (i >= c2)
            break;
        const char k = char(tolower((unsigned char)text[i++]));
        skipSpaces(text, i);
        if (i >= c2 || text[i] != '=')
            return fail(err, "rtttl: bad settings");
        i++;
        skipSpaces(text, i);
        const int v = readInt(text, i);
        if (v <= 0)
            return fail(err, "rtttl: bad settings value");
        if (k == 'd')
            defDur = v;
        else if (k == 'o')
            defOct = v;
        else if (k == 'b')
            bpm = v;
        skipSpaces(text, i);
        if (i < c2 && text[i] == ',')
            i++;
    }
    if (bpm < 1 || bpm > 1000 || defOct < 0 || defOct > 9)
        return fail(err, "rtttl: bad settings value");
    const double whole = 60000.0 / bpm * 4; // ціла нота, мс
    for (size_t i = c2 + 1; i < text.size();) {
        skipSpaces(text, i);
        if (i >= text.size())
            break;
        int dur = readInt(text, i);
        if (dur <= 0)
            dur = defDur;
        if (i >= text.size())
            return fail(err, "rtttl: note expected");
        const char n = char(tolower((unsigned char)text[i++]));
        int semi = -1;
        if (n == 'p')
            semi = -1;
        else if (n == 'h')
            semi = 11;
        else if (n >= 'a' && n <= 'g')
            semi = SEMI[n - 'a'];
        else
            return fail(err, std::string("rtttl: bad note '") + n + "'");
        if (i < text.size() && text[i] == '#') {
            if (semi >= 0)
                semi++;
            i++;
        }
        bool dotted = false;
        if (i < text.size() && text[i] == '.') {
            dotted = true;
            i++;
        }
        int oct = defOct;
        if (i < text.size() && isdigit((unsigned char)text[i]))
            oct = text[i++] - '0';
        if (i < text.size() && text[i] == '.') {
            dotted = true;
            i++;
        }
        skipSpaces(text, i);
        if (i < text.size() && text[i] == ',')
            i++;
        else if (i < text.size())
            return fail(err, "rtttl: ',' expected");
        double ms = whole / dur;
        if (dotted)
            ms *= 1.5;
        if (out.size() >= MAX_TONES)
            return fail(err, "rtttl: too long");
        int o2 = oct;
        if (semi == 12) { // b# -> c наступної октави
            semi = 0;
            o2++;
        }
        out.push_back({semi < 0 ? uint16_t(0) : freqOf(semi, o2), uint16_t(ms > 60000 ? 60000 : ms)});
    }
    if (out.empty())
        return fail(err, "rtttl: no notes");
    return true;
}

struct Player::State {
    std::atomic<uint32_t> generation{0};
    std::atomic<bool> busy{false};
    std::atomic<audio::Voice> voice{0};
};

namespace {
void speakerTask(void* p) {
    Job* job = static_cast<Job*>(p);
    Player::State& st = *job->st;
    uint32_t deadline = os::millis();
    for (const Tone& t : job->tones) {
        if (st.generation != job->gen)
            break;
        if (t.freq) {
            // Кожна нота — окремий тон з обвідною мікшера: чітка артикуляція, без клацань
            const uint32_t on = t.ms > 12 ? t.ms - 8 : t.ms;
            const audio::Voice v = audio::tone(float(t.freq), on, job->wave, job->volume);
            if (job->system)
                audio::markSystem(v);
            st.voice = v;
        }
        // до кінця ноти за годинником (сон буває грубіший за крок), шматками — щоб швидко помітити скасування
        deadline += t.ms;
        while (st.generation == job->gen) {
            const int32_t left = int32_t(deadline - os::millis());
            if (left <= 0)
                break;
            os::sleepMs(left < 10 ? uint32_t(left) : 10);
        }
    }
    if (st.generation == job->gen)
        st.busy = false;
    delete job;
}
} // namespace

bool available(Output o) {
    return speaker(o) || (o != Output::Speaker && buzzer::available());
}

bool Player::play(const std::vector<Tone>& tones, const PlayOptions& o) {
    if (!state_)
        state_ = new State(); // живе вічно: таск програвача може ще дочитувати
    stop();
    if (tones.empty())
        return true;
    if (speaker(o.output)) {
        auto* job = new Job{state_, ++state_->generation, tones, o.wave, o.volume, system_};
        state_->busy = true;
        os::startTask("rtttl", speakerTask, job, 3072, 3, -1, true); // стек у PSRAM
        return true;
    }
    if (o.output != Output::Speaker && buzzer::available()) {
        std::vector<buzzer::Note> notes;
        notes.reserve(tones.size());
        for (const Tone& t : tones)
            notes.push_back({t.freq, int16_t(t.ms > 32767 ? 32767 : t.ms)});
        buzzer::playMelody(notes, 0); // tempo 0 — розміри в мілісекундах
        usedBuzzer_ = true;
        return true;
    }
    return false;
}

bool Player::play(const std::string& text, const PlayOptions& o, std::string* err) {
    std::vector<Tone> t;
    if (!parse(text, t, nullptr, err))
        return false;
    if (!play(t, o))
        return fail2(err, "rtttl: no speaker or buzzer");
    return true;
}

void Player::stop() {
    if (!state_)
        return;
    ++state_->generation;
    state_->busy = false;
    if (const audio::Voice v = state_->voice.exchange(0))
        audio::stop(v);
    if (usedBuzzer_) {
        buzzer::stop();
        usedBuzzer_ = false;
    }
}

bool Player::playing() const {
    return (state_ && state_->busy) || (usedBuzzer_ && buzzer::playing());
}

namespace {
Player& defaultPlayer() {
    static Player p;
    return p;
}
} // namespace

bool play(const std::vector<Tone>& tones, const PlayOptions& o) {
    return defaultPlayer().play(tones, o);
}

bool play(const std::string& text, const PlayOptions& o, std::string* err) {
    return defaultPlayer().play(text, o, err);
}

void stop() {
    defaultPlayer().stop();
}

bool playing() {
    return defaultPlayer().playing();
}

} // namespace rtttl
} // namespace nilka
