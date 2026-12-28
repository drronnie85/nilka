// Lua: звук, баззер, вібромотор. Кожен модуль має поле available — чи є це на пристрої (і sys.caps()).
//   audio.load(path) -> sound | nil, err     WAV, MP3, MOD, MIDI — декодується цілком (до 20 с; для коротких звуків);
//                                            sound.seconds/rate/channels, sound:play(opts), sound:free()
//   audio.stream(path [, opts]) -> voice | nil, err — музика: декодування на льоту (будь-якої довжини)
//   audio.pause(voice [, paused=true]), audio.position(voice), audio.duration(voice) — секунди
//   audio.play(sound [, opts]) -> voice      opts: гучність 0..100 або {volume, loop, speed}
//   audio.tone(freq, ms [, wave [, volume]]) -> voice   wave: "square" "sine" "triangle" "saw" "noise"; ms 0 — доки не stop
//   audio.freq(voice, hz), audio.stop([voice]), audio.playing([voice]), audio.volume([v]) — загальна гучність
//   buzzer.play(freq [, ms]), buzzer.play_melody({{freq, size}, ...}, tempo), buzzer.stop(), buzzer.playing()
//     buzzer.hardware — справжній баззер (інакше — емуляція через звук); notes.C4, notes.AS5, notes.REST ...
//   vibro.play(effect) — номер 1..123 (DRV2605) або "click" "sharp" "bump" "double" "triple" "tick" "buzz" "alert"
//   vibro.pulse(ms [, strength 0..100]), vibro.stop(), vibro._reg(r [, v]) — регістр DRV2605 (налагодження)
// Наприкінці скрипта його звук, баззер і вібро зупиняються (luart::close); звук інших скриптів — ні.
#include <lua.hpp>
#include <nilka.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>
#include <new>

#include "runtime.h"
#include "system/sounds.h"

#include <rtttl.h>

namespace luart {

namespace {

namespace audio = nilka::audio;
namespace buzzer = nilka::buzzer;
namespace vibro = nilka::vibro;

const char* SOUND = "nilka.sound";

audio::SoundPtr* checkSound(lua_State* L, int i) {
    auto* p = static_cast<audio::SoundPtr*>(luaL_checkudata(L, i, SOUND));
    if (!*p)
        luaL_error(L, "sound was freed");
    return p;
}

audio::PlayOptions options(lua_State* L, int i) {
    audio::PlayOptions o;
    if (lua_isnumber(L, i)) {
        o.volume = int(lua_tointeger(L, i));
    } else if (lua_istable(L, i)) {
        lua_getfield(L, i, "volume");
        if (lua_isnumber(L, -1))
            o.volume = int(lua_tonumber(L, -1));
        lua_getfield(L, i, "loop");
        o.loop = lua_toboolean(L, -1);
        lua_getfield(L, i, "speed");
        if (lua_isnumber(L, -1))
            o.speed = float(lua_tonumber(L, -1));
        lua_pop(L, 3);
    }
    return o;
}

void pushVoice(lua_State* L, audio::Voice v) {
    if (v) {
        std::vector<uint32_t>& own = context(L)->voices;
        if (own.size() >= 16) // ті, що вже відіграли
            own.erase(std::remove_if(own.begin(), own.end(), [](uint32_t x) { return !audio::playing(x); }), own.end());
        own.push_back(v);
        lua_pushinteger(L, lua_Integer(v));
    } else {
        lua_pushnil(L);
    }
}

int a_load(lua_State* L) {
    const std::string path = resolve(L, luaL_checkstring(L, 1));
    std::string err;
    audio::SoundPtr s = audio::load(path, &err);
    if (!s) {
        lua_pushnil(L);
        lua_pushstring(L, err.c_str());
        return 2;
    }
    void* ud = lua_newuserdatauv(L, sizeof(audio::SoundPtr), 0); // без longjmp далі — s можна перемістити
    new (ud) audio::SoundPtr(std::move(s));
    luaL_setmetatable(L, SOUND);
    return 1;
}

int a_play(lua_State* L) {
    if (lua_isnoneornil(L, 1)) // Keira-ігри: звук не завантажився — просто тиша
        return 0;
    audio::SoundPtr* s = checkSound(L, 1);
    const audio::PlayOptions o = options(L, 2);
    audio::Voice v = audio::play(*s, o);
    if (NILKA_LITE && !v) {
        // Виходу звуку треба ~12 КБ, а їх часто тримає сміття скрипта. Не помогло — секунду не прибирати знову: гра не має гальмувати
        static uint32_t failed = 0;
        if (!failed || nilka::os::millis() - failed > 1000) {
            lua_gc(L, LUA_GCCOLLECT);
            v = audio::play(*s, o);
            failed = v ? 0 : nilka::os::millis();
        }
    }
    pushVoice(L, v);
    return 1;
}

int a_stream(lua_State* L) {
    const audio::PlayOptions o = options(L, 2);
    audio::Voice v;
    char err[96] = "";
    // Без PSRAM: щойно закрите меню віддає пам'ять, лише коли скінчиться анімація (~350 мс)
    for (int i = 0; i < (NILKA_LITE ? 12 : 1); i++) {
        if (i == 1)
            lua_gc(L, LUA_GCCOLLECT);
        if (i)
            nilka::os::sleepMs(60);
        const std::string path = resolve(L, luaL_checkstring(L, 1));
        std::string e;
        v = audio::playFile(path, o, &e);
        snprintf(err, sizeof(err), "%s", e.c_str());
        if (v || e != "out of memory")
            break;
    }
    if (!v) {
        lua_pushnil(L);
        lua_pushstring(L, err);
        return 2;
    }
    pushVoice(L, v);
    return 1;
}

int a_pause(lua_State* L) {
    const audio::Voice v = audio::Voice(luaL_checkinteger(L, 1));
    audio::setPaused(v, lua_isnone(L, 2) ? true : lua_toboolean(L, 2) != 0);
    return 0;
}

int a_position(lua_State* L) {
    lua_pushnumber(L, audio::position(audio::Voice(luaL_checkinteger(L, 1))));
    return 1;
}

int a_duration(lua_State* L) {
    lua_pushnumber(L, audio::duration(audio::Voice(luaL_checkinteger(L, 1))));
    return 1;
}

audio::Wave waveOf(lua_State* L, int i) {
    static const char* const names[] = {"square", "sine", "triangle", "saw", "noise", nullptr};
    return audio::Wave(luaL_checkoption(L, i, "square", names));
}

int a_tone(lua_State* L) {
    const float freq = float(luaL_checknumber(L, 1));
    const lua_Integer ms = luaL_optinteger(L, 2, 0);
    const audio::Wave w = waveOf(L, 3);
    const int vol = int(luaL_optinteger(L, 4, 50));
    pushVoice(L, audio::tone(freq, uint32_t(ms < 0 ? 0 : ms), w, vol));
    return 1;
}

int a_freq(lua_State* L) {
    lua_pushboolean(L, audio::setFreq(audio::Voice(luaL_checkinteger(L, 1)), float(luaL_checknumber(L, 2))));
    return 1;
}

void stopVoices(Context* ctx) {
    for (uint32_t v : ctx->voices)
        audio::stop(v);
    ctx->voices.clear();
}

int a_stop(lua_State* L) {
    if (lua_isnoneornil(L, 1))
        stopVoices(context(L)); // усі голоси цього скрипта
    else
        audio::stop(audio::Voice(luaL_checkinteger(L, 1)));
    return 0;
}

int a_playing(lua_State* L) {
    lua_pushboolean(L, lua_isnoneornil(L, 1) ? audio::anyPlaying() : audio::playing(audio::Voice(luaL_checkinteger(L, 1))));
    return 1;
}

int a_volume(lua_State* L) {
    if (!lua_isnoneornil(L, 1))
        audio::setVolume(int(luaL_checknumber(L, 1)));
    lua_pushinteger(L, audio::volume());
    return 1;
}

int a_route(lua_State* L) {
    // У Lua 0 — істина, тож число перевіряємо окремо
    audio::setRoute(lua_isnumber(L, 1) ? lua_tonumber(L, 1) != 0 : lua_toboolean(L, 1) != 0);
    return 0;
}

// --- sound: поля і методи
int s_play(lua_State* L) {
    return a_play(L);
}
int s_free(lua_State* L) {
    auto* p = static_cast<audio::SoundPtr*>(luaL_checkudata(L, 1, SOUND));
    p->reset(); // якщо ще грає — дограє: голос тримає свою копію
    return 0;
}
int s_gc(lua_State* L) {
    auto* p = static_cast<audio::SoundPtr*>(luaL_checkudata(L, 1, SOUND));
    p->~shared_ptr();
    return 0;
}
int s_index(lua_State* L) {
    audio::SoundPtr* p = static_cast<audio::SoundPtr*>(luaL_checkudata(L, 1, SOUND));
    const char* k = luaL_checkstring(L, 2);
    if (!strcmp(k, "play")) {
        lua_pushcfunction(L, s_play);
    } else if (!strcmp(k, "free")) {
        lua_pushcfunction(L, s_free);
    } else if (!*p) {
        lua_pushnil(L);
    } else if (!strcmp(k, "seconds")) {
        lua_pushnumber(L, (*p)->seconds());
    } else if (!strcmp(k, "rate")) {
        lua_pushinteger(L, (*p)->rate);
    } else if (!strcmp(k, "channels")) {
        lua_pushinteger(L, (*p)->channels);
    } else if (!strcmp(k, "frames")) {
        lua_pushinteger(L, (*p)->frames);
    } else {
        lua_pushnil(L);
    }
    return 1;
}

// --- buzzer
int b_play(lua_State* L) {
    const lua_Integer f = luaL_checkinteger(L, 1);
    const lua_Integer ms = luaL_optinteger(L, 2, 0);
    context(L)->usedBuzzer = true;
    buzzer::play(uint32_t(f < 0 ? 0 : f), uint32_t(ms < 0 ? 0 : ms));
    return 0;
}

int b_melody(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    const lua_Integer tempo = luaL_checkinteger(L, 2);
    const lua_Integer n = luaL_len(L, 1);
    if (n <= 0 || tempo <= 0)
        return 0;
    // Перевірка до створення vector: luaL_* можуть кинути (longjmp)
    for (lua_Integer i = 1; i <= n; i++) {
        lua_geti(L, 1, i);
        luaL_checktype(L, -1, LUA_TTABLE);
        lua_rawgeti(L, -1, 1);
        lua_rawgeti(L, -2, 2);
        luaL_checkinteger(L, -2);
        luaL_checkinteger(L, -1);
        lua_pop(L, 3);
    }
    {
        std::vector<buzzer::Note> notes(static_cast<size_t>(n));
        for (lua_Integer i = 1; i <= n; i++) {
            lua_geti(L, 1, i);
            lua_rawgeti(L, -1, 1);
            lua_rawgeti(L, -2, 2);
            notes[size_t(i - 1)] = {uint16_t(lua_tointeger(L, -2)), int16_t(lua_tointeger(L, -1))};
            lua_pop(L, 3);
        }
        context(L)->usedBuzzer = true;
        buzzer::playMelody(notes, uint32_t(tempo));
    }
    return 0;
}

int b_stop(lua_State*) {
    buzzer::stop();
    return 0;
}

int b_playing(lua_State* L) {
    lua_pushboolean(L, buzzer::playing());
    return 1;
}

// --- vibro
int v_play(lua_State* L) {
    static const struct {
        const char* name;
        int effect;
    } NAMES[] = {
        {"click", vibro::StrongClick}, {"sharp", vibro::SharpClick}, {"bump", vibro::SoftBump}, {"double", vibro::DoubleClick},
        {"triple", vibro::TripleClick}, {"tick", vibro::Tick}, {"buzz", vibro::Buzz}, {"alert", vibro::Alert},
    };
    int effect = vibro::StrongClick;
    if (lua_type(L, 1) == LUA_TSTRING) {
        const char* s = lua_tostring(L, 1);
        effect = 0;
        for (const auto& e : NAMES)
            if (!strcmp(e.name, s))
                effect = e.effect;
        if (!effect)
            return luaL_argerror(L, 1, "unknown effect");
    } else if (!lua_isnoneornil(L, 1)) {
        effect = int(luaL_checkinteger(L, 1));
    }
    context(L)->usedVibro = true;
    vibro::play(effect);
    return 0;
}

int v_pulse(lua_State* L) {
    const lua_Integer ms = luaL_checkinteger(L, 1);
    const int strength = int(luaL_optinteger(L, 2, 100));
    context(L)->usedVibro = true;
    vibro::pulse(uint32_t(ms < 0 ? 0 : ms), strength);
    return 0;
}

int v_reg(lua_State* L) {
    const int r = int(luaL_checkinteger(L, 1));
    const int v = int(luaL_optinteger(L, 2, -1));
    lua_pushinteger(L, vibro::reg(uint8_t(r), v));
    return 1;
}

int v_stop(lua_State*) {
    vibro::stop();
    return 0;
}

// --- rtttl: мелодії-рингтони (lib/nilka/src/rtttl.h) ---

#ifdef _MSC_VER
#define NOINLINE __declspec(noinline)
#else
#define NOINLINE __attribute__((noinline))
#endif

// C++-рядки — лише тут: у кадрі з luaL_error longjmp їх не розкрутить (MSVC псує купу)
NOINLINE bool rtttlPlay(const char* text, const nilka::rtttl::PlayOptions& o, char* err, size_t n) {
    std::string e;
    const bool ok = nilka::rtttl::play(text, o, &e);
    snprintf(err, n, "%s", e.c_str());
    return ok;
}

nilka::rtttl::Output outputOf(lua_State* L, int i, const char* def) {
    static const char* const names[] = {"auto", "speaker", "buzzer", nullptr};
    return nilka::rtttl::Output(luaL_checkoption(L, i, def, names));
}

// rtttl.play(text [, {wave = "sine", output = "auto", volume = 60}]) -> true | nil, err
int r_play(lua_State* L) {
    const char* text = luaL_checkstring(L, 1);
    nilka::rtttl::PlayOptions o;
    if (lua_istable(L, 2)) {
        lua_getfield(L, 2, "wave");
        if (!lua_isnil(L, -1))
            o.wave = waveOf(L, -1);
        lua_pop(L, 1);
        lua_getfield(L, 2, "output");
        if (!lua_isnil(L, -1))
            o.output = outputOf(L, -1, "auto");
        lua_pop(L, 1);
        lua_getfield(L, 2, "volume");
        if (!lua_isnil(L, -1))
            o.volume = int(luaL_checkinteger(L, -1));
        lua_pop(L, 1);
    }
    context(L)->usedRtttl = true;
    char err[96];
    if (!rtttlPlay(text, o, err, sizeof(err))) {
        lua_pushnil(L);
        lua_pushstring(L, err);
        return 2;
    }
    lua_pushboolean(L, 1);
    return 1;
}

NOINLINE int rtttlParse(lua_State* L, const char* text) {
    std::vector<nilka::rtttl::Tone> t;
    std::string name, err;
    if (!nilka::rtttl::parse(text, t, &name, &err)) {
        lua_pushnil(L);
        lua_pushstring(L, err.c_str());
        return 2;
    }
    lua_createtable(L, int(t.size()), 0);
    for (size_t i = 0; i < t.size(); i++) {
        lua_createtable(L, 0, 2);
        lua_pushinteger(L, t[i].freq);
        lua_setfield(L, -2, "freq");
        lua_pushinteger(L, t[i].ms);
        lua_setfield(L, -2, "ms");
        lua_rawseti(L, -2, lua_Integer(i + 1));
    }
    lua_pushstring(L, name.c_str());
    return 2;
}

// rtttl.parse(text) -> {{freq, ms}, ...}, name | nil, err
int r_parse(lua_State* L) {
    return rtttlParse(L, luaL_checkstring(L, 1));
}

int r_stop(lua_State*) {
    nilka::rtttl::stop();
    return 0;
}

int r_playing(lua_State* L) {
    lua_pushboolean(L, nilka::rtttl::playing());
    return 1;
}

// --- sounds: системні звуки (system/sounds.h), налаштування — особисті ---

ui::sounds::Event eventOf(lua_State* L, int i) {
    const char* s = luaL_checkstring(L, i);
    for (int e = 0; e < int(ui::sounds::Event::COUNT); e++)
        if (strcmp(s, ui::sounds::name(ui::sounds::Event(e))) == 0)
            return ui::sounds::Event(e);
    luaL_argerror(L, i, "unknown sound event");
    return ui::sounds::Event::Notify;
}

int so_events(lua_State* L) {
    lua_createtable(L, int(ui::sounds::Event::COUNT), 0);
    for (int e = 0; e < int(ui::sounds::Event::COUNT); e++) {
        lua_pushstring(L, ui::sounds::name(ui::sounds::Event(e)));
        lua_rawseti(L, -2, e + 1);
    }
    return 1;
}

NOINLINE void pushSetting(lua_State* L, ui::sounds::Event e) {
    const std::string v = ui::sounds::setting(e);
    lua_pushlstring(L, v.data(), v.size());
}

int so_get(lua_State* L) {
    pushSetting(L, eventOf(L, 1));
    return 1;
}

NOINLINE void putSetting(ui::sounds::Event e, const char* v) {
    ui::sounds::setSetting(e, v);
}

int so_set(lua_State* L) {
    const ui::sounds::Event e = eventOf(L, 1);
    putSetting(e, luaL_optstring(L, 2, ""));
    return 0;
}

int so_builtin(lua_State* L) {
    lua_pushstring(L, ui::sounds::builtin(eventOf(L, 1)));
    return 1;
}

int so_output(lua_State* L) {
    lua_pushstring(L, ui::sounds::outputName(ui::sounds::output()));
    return 1;
}

int so_set_output(lua_State* L) {
    static const char* const names[] = {"auto", "speaker", "buzzer", "off", nullptr};
    ui::sounds::setOutput(ui::sounds::Output(luaL_checkoption(L, 1, nullptr, names)));
    return 0;
}

int so_play(lua_State* L) {
    ui::sounds::play(eventOf(L, 1));
    return 0;
}

NOINLINE bool soPreview(ui::sounds::Event e, const char* v, char* err, size_t n) {
    std::string er;
    const bool ok = ui::sounds::preview(e, v ? v : "", &er);
    snprintf(err, n, "%s", er.c_str());
    return ok;
}

// sounds.preview(event [, value]) — прослухати (value як у sounds.set; немає — що звучить зараз)
int so_preview(lua_State* L) {
    const ui::sounds::Event e = eventOf(L, 1);
    const char* v = luaL_optstring(L, 2, nullptr);
    char err[96];
    if (!soPreview(e, v, err, sizeof(err))) {
        lua_pushnil(L);
        lua_pushstring(L, err);
        return 2;
    }
    lua_pushboolean(L, 1);
    return 1;
}

void lib(lua_State* L, const char* name, const luaL_Reg* fns, bool available) {
    lua_newtable(L);
    luaL_setfuncs(L, fns, 0);
    lua_pushboolean(L, available);
    lua_setfield(L, -2, "available");
    lua_setglobal(L, name);
}

} // namespace

static void openAudio(lua_State* L) {
    luaL_newmetatable(L, SOUND);
    lua_pushcfunction(L, s_index);
    lua_setfield(L, -2, "__index");
    lua_pushcfunction(L, s_gc);
    lua_setfield(L, -2, "__gc");
    lua_pop(L, 1);

    static const luaL_Reg al[] = {
        {"load", a_load}, {"play", a_play}, {"tone", a_tone}, {"freq", a_freq}, {"stop", a_stop},
        {"playing", a_playing}, {"volume", a_volume}, {"stream", a_stream},
        {"pause", a_pause}, {"position", a_position}, {"duration", a_duration}, {"_route", a_route}, {nullptr, nullptr},
    };
    lib(L, "audio", al, audio::available());
    keiraAudio(L);
}

static void openBuzzer(lua_State* L) {

    static const luaL_Reg bl[] = {
        {"play", b_play}, {"play_melody", b_melody}, {"stop", b_stop}, {"playing", b_playing}, {nullptr, nullptr},
    };
    lib(L, "buzzer", bl, buzzer::available());
    lua_getglobal(L, "buzzer");
    lua_pushboolean(L, buzzer::hardware() && buzzer::available());
    lua_setfield(L, -2, "hardware");
    lua_pop(L, 1);
}

static void openVibro(lua_State* L) {
    static const luaL_Reg vl[] = {
        {"play", v_play}, {"pulse", v_pulse}, {"stop", v_stop}, {"_reg", v_reg}, {nullptr, nullptr},
    };
    lib(L, "vibro", vl, vibro::available());
}

static void openRtttl(lua_State* L) {
    static const luaL_Reg rl[] = {
        {"play", r_play}, {"parse", r_parse}, {"stop", r_stop}, {"playing", r_playing}, {nullptr, nullptr},
    };
    lib(L, "rtttl", rl, nilka::rtttl::available());
}

static void openSounds(lua_State* L) {
    static const luaL_Reg sl[] = {
        {"events", so_events}, {"get", so_get}, {"set", so_set}, {"builtin", so_builtin}, {"output", so_output},
        {"set_output", so_set_output}, {"play", so_play}, {"preview", so_preview}, {nullptr, nullptr},
    };
    lib(L, "sounds", sl, nilka::rtttl::available());
}

static void openNotes(lua_State* L) {
    // notes.C4 = 262 ... (рівномірна темперація, як Arduino pitches.h: B0..DS8), notes.REST = 0
    static const char* const NAMES[] = {"C", "CS", "D", "DS", "E", "F", "FS", "G", "GS", "A", "AS", "B"};
    lua_newtable(L);
    for (int midi = 23; midi <= 111; midi++) { // B0 .. DS8
        char name[8];
        snprintf(name, sizeof(name), "%s%d", NAMES[midi % 12], midi / 12 - 1);
        lua_pushinteger(L, lua_Integer(std::lround(440.0 * std::pow(2.0, (midi - 69) / 12.0))));
        lua_setfield(L, -2, name);
    }
    lua_pushinteger(L, 0);
    lua_setfield(L, -2, "REST");
    lua_setglobal(L, "notes");
}

void stopSound(Context* ctx) {
    stopVoices(ctx);
    if (ctx->usedRtttl)
        nilka::rtttl::stop();
    if (ctx->usedBuzzer)
        buzzer::stop();
    if (ctx->usedVibro)
        vibro::stop();
}

extern const Module SOUND_MODULES[];
const Module SOUND_MODULES[] = {
    {"audio", openAudio},
    {"buzzer", openBuzzer},
    {"vibro", openVibro},
    {"rtttl", openRtttl},
    {"sounds", openSounds},
    {"notes", openNotes},
    {nullptr, nullptr},
};

} // namespace luart
