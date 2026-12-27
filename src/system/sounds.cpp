#include "sounds.h"

#include <atomic>
#include <cstring>

#include <audio.h>
#include <battery.h>
#include <btaudio.h>
#include <ext.h>
#include <nilka.h>
#include <oom.h>
#include <rtttl.h>

#include "system/users.h"
#if NILKA_HAS_DISPLAY
#include "system/theme.h"
#endif

namespace ui {
namespace sounds {

namespace {

constexpr const char* NS = "sounds";
constexpr uint32_t MIN_GAP_MS = 2000;
constexpr int LOW_LEVELS[] = {15, 5};

constexpr const char* NAMES[] = {"notify", "error", "charge", "discharge", "battery_low", "screenshot", "connect",
                                 "disconnect"};
constexpr const char* BUILTIN[] = {
    "notify:d=16,o=6,b=200:c,e,g",
    "error:d=8,o=5,b=180:a,16p,f",
    "charge:d=16,o=5,b=200:c,e,g,c6",
    "discharge:d=16,o=6,b=200:c,g5",
    "battery_low:d=8,o=5,b=140:e,c,4a4",
    "screenshot:d=32,o=7,b=240:c,p,g6",
    "connect:d=16,o=6,b=200:g,c7",
    "disconnect:d=16,o=6,b=200:c7,g",
};
static_assert(sizeof(NAMES) / sizeof(NAMES[0]) == size_t(Event::COUNT), "NAMES");
static_assert(sizeof(BUILTIN) / sizeof(BUILTIN[0]) == size_t(Event::COUNT), "BUILTIN");

std::atomic<uint32_t> lastPlay[size_t(Event::COUNT)];
nilka::os::RecursiveMutex* playMtx = nullptr; // perform() з таску "sounds" і preview()
// play() лише ставить біт події: кличуть його таски з малим стеком (network — 4 КБ, notify при підключенні) —
// prefs, тема, розбір RTTTL і старт звуку робить таск "sounds"
std::atomic<uint32_t> pending{0};
nilka::os::Signal* wake = nullptr;

nilka::audio::Wave waveOf(const std::string& s) {
    using W = nilka::audio::Wave;
    if (s == "square")
        return W::Square;
    if (s == "triangle")
        return W::Triangle;
    if (s == "saw")
        return W::Saw;
    return W::Sine;
}

struct Choice {
    std::string file, rtttl, wave;
};

// Що звучить для події (без урахування виходу)
Choice choose(Event e, const std::string& v) {
    Choice c;
    if (v == "off")
        return c;
    if (!v.empty()) {
        if (v[0] == '/')
            c.file = v;
        else
            c.rtttl = v;
    } else {
#if NILKA_HAS_DISPLAY
        theme::SoundSpec s;
        if (theme::sound(name(e), s)) {
            c.file = s.file;
            c.rtttl = s.rtttl;
            c.wave = s.wave;
        }
#endif
    }
    if (c.file.empty() && c.rtttl.empty())
        c.rtttl = builtin(e);
    return c;
}

bool perform(const Choice& c, Output out, std::string* err) {
    if (out == Output::Off)
        return true;
    const bool speaker = out != Output::Buzzer && nilka::audio::available();
    if (speaker && !c.file.empty()) {
        nilka::audio::PlayOptions o;
        o.volume = 80;
        if (const nilka::audio::Voice v = nilka::audio::playFile(c.file, o, err)) {
            nilka::audio::markSystem(v);
            return true;
        }
        nilka::os::log("[sounds] %s: %s\n", c.file.c_str(), err ? err->c_str() : "error");
    }
    if (c.rtttl.empty()) {
        if (err && err->empty())
            *err = "no speaker for a sound file";
        return false;
    }
    nilka::rtttl::PlayOptions o;
    o.output = out == Output::Speaker ? nilka::rtttl::Output::Speaker
             : out == Output::Buzzer  ? nilka::rtttl::Output::Buzzer
                                      : nilka::rtttl::Output::Auto;
    o.wave = waveOf(c.wave);
    static nilka::rtttl::Player player(true); // власний: кінець скрипта (rtttl.stop, audio.stopAll) не обриває
    return player.play(c.rtttl, o, err);
}

// Стеження: USB, низький заряд, BT-колонка, модуль розширення
void playNow(Event e) {
    const Output out = output();
    if (out == Output::Off || nilka::audio::streaming())
        return;
    const Choice c = choose(e, setting(e));
    playMtx->lock();
    perform(c, out, nullptr);
    playMtx->unlock();
}

void playPending() {
    for (uint32_t bits = pending.exchange(0); bits; bits &= bits - 1) {
        int i = 0;
        while (!(bits >> i & 1))
            i++;
        playNow(Event(i));
    }
}

// Раз на секунду
void watch() {
    static int lastExt = -1;  // живлення ззовні: -1 — ще не знаємо
    static int lowStage = 0;  // скільки порогів LOW_LEVELS уже озвучено
    static int lastBt = -1, lastMod = -1;
    {
        const int mv = nilka::battery::millivolts();
        if (mv > 0) {
            const int ext = nilka::battery::external() ? 1 : 0;
            if (lastExt >= 0 && ext != lastExt)
                play(ext ? Event::Charge : Event::Discharge);
            lastExt = ext;
            const int level = nilka::battery::level();
            if (ext || level < 0) {
                lowStage = 0;
            } else {
                // поріг — один раз; знову — лише коли заряд піднявся на 3 % вище (шум АЦП)
                while (lowStage < 2 && level <= LOW_LEVELS[lowStage]) {
                    lowStage++;
                    play(Event::BatteryLow);
                }
                while (lowStage > 0 && level > LOW_LEVELS[lowStage - 1] + 3)
                    lowStage--;
            }
        }
        if (nilka::btaudio::available()) {
            const auto st = nilka::btaudio::state();
            const int on = st == nilka::btaudio::State::Connected || st == nilka::btaudio::State::Streaming;
            if (lastBt >= 0 && on != lastBt)
                play(on ? Event::Connect : Event::Disconnect);
            lastBt = on;
        }
        {
            const int on = nilka::ext::state() == nilka::ext::State::Connected;
            if (lastMod >= 0 && on != lastMod)
                play(on ? Event::Connect : Event::Disconnect);
            lastMod = on;
        }
    }
}

void watchTask(void*) {
    uint32_t lastWatch = 0;
    for (;;) {
        wake->wait(1000);
        playPending();
        const uint32_t now = nilka::os::millis();
        if (int32_t(now - lastWatch) < 1000)
            continue;
        lastWatch = now;
        watch();
    }
}

// Полегшена: постійного таску немає (стек 6 КБ) — спостереження веде "house", а звук грає короткий таск
std::atomic<bool> playingNow{false};
void playTask(void*) {
    do {
        playPending();
        playingNow = false;
    } while (pending && !playingNow.exchange(true)); // подія встигла між ними
}

} // namespace

const char* name(Event e) {
    return e < Event::COUNT ? NAMES[size_t(e)] : "";
}

bool fromName(const std::string& s, Event& e) {
    for (size_t i = 0; i < size_t(Event::COUNT); i++)
        if (s == NAMES[i]) {
            e = Event(i);
            return true;
        }
    return false;
}

const char* builtin(Event e) {
    return e < Event::COUNT ? BUILTIN[size_t(e)] : "";
}

void begin() {
    static bool started = false;
    if (started)
        return;
    started = true;
    playMtx = new nilka::os::RecursiveMutex();
    wake = new nilka::os::Signal();
    if (NILKA_LITE) {
        nilka::os::background("sounds", [] {
            watch();
            return uint32_t(1000);
        }, 3072);
    } else {
        nilka::os::NoAppTag clean; // спільна служба — не від імені застосунку, що перший її торкнувся
        nilka::os::startTask("sounds", watchTask, nullptr, 6144, 1, -1, true); // стек у PSRAM: prefs/fs — через runInternal
    }
}

void play(Event e) {
    if (e >= Event::COUNT || !wake)
        return;
    const uint32_t now = nilka::os::millis();
    const uint32_t last = lastPlay[size_t(e)].load();
    if (last && int32_t(now - last) < int32_t(MIN_GAP_MS))
        return;
    lastPlay[size_t(e)] = now ? now : 1;
    pending |= 1u << unsigned(e);
    if (!NILKA_LITE) {
        wake->give();
    } else if (!playingNow.exchange(true)) {
        nilka::os::NoAppTag clean;
        if (!nilka::os::roomForScript(6 * 1024) || !nilka::os::startTask("sounds", playTask, nullptr, 5120, 1, -1, true)) {
            pending = 0; // без звуку, зате з пам'яттю
            playingNow = false;
        }
    }
}

std::string setting(Event e) {
    return users::prefString(NS, name(e), "");
}

void setSetting(Event e, const std::string& v) {
    users::putPrefString(NS, name(e), v);
}

Output output() {
    const std::string s = users::prefString(NS, "output", "auto");
    for (int i = 0; i < 4; i++)
        if (s == outputName(Output(i)))
            return Output(i);
    return Output::Auto;
}

void setOutput(Output o) {
    users::putPrefString(NS, "output", outputName(o));
}

const char* outputName(Output o) {
    static const char* const N[] = {"auto", "speaker", "buzzer", "off"};
    return N[size_t(o) < 4 ? size_t(o) : 0];
}

bool preview(Event e, const std::string& v, std::string* err) {
    Output out = output();
    if (out == Output::Off)
        out = Output::Auto;
    if (playMtx)
        playMtx->lock();
    const bool ok = perform(choose(e, v), out, err);
    if (playMtx)
        playMtx->unlock();
    return ok;
}

} // namespace sounds
} // namespace ui
