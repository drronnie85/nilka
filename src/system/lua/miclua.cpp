// Lua: мікрофон (lib/nilka/src/mic.h). mic.available — чи є він на пристрої.
//   mic.open() -> m | nil, err        слухати: m:level([ms=100]) -> rms, peak (дБ, 0 — межа); m:spectrum([n=16]) -> {дБ...}
//                                     m:read(ms) -> рядок PCM (16 біт LE, моно, mic.rate); m:close()
//   mic.record(path [, {max=, silence=, threshold=-35}]) -> r | nil, err   WAV у фоні: r:stop(), r:pause([bool]),
//                                     r:seconds(), r:level([ms]), r:state() -> "recording"|"paused"|"done"|"error" [, err]
//   mic.active() — зараз хтось слухає; mic.enabled(), mic.gain(); set_enabled / set_gain — root
// Сервісу потрібен дозвіл mic=yes. Наприкінці скрипта його слухачі закриваються, запис дописується (__gc).
#include <lua.hpp>
#include <nilka.h>

#include <algorithm>
#include <cstdio>
#include <memory>
#include <new>
#include <string>

#include "runtime.h"

namespace luart {

namespace {

namespace mic = nilka::mic;

const char* LISTENER = "nilka.mic";
const char* RECORDER = "nilka.recorder";
using RecorderPtr = std::unique_ptr<mic::Recorder>;

#ifdef _MSC_VER
#define NOINLINE __declspec(noinline)
#else
#define NOINLINE __attribute__((noinline))
#endif

int fail(lua_State* L, const char* err) {
    lua_pushnil(L);
    lua_pushstring(L, err);
    return 2;
}

// Сервіс слухає непомітно для людини — лише з явним дозволом
bool allowed(lua_State* L) {
    const Context* c = context(L);
    return !c || c->service.empty() || c->mic;
}
constexpr const char* DENIED = "service needs mic=yes";

// C++-рядки — поза кадрами, з яких можливий longjmp
NOINLINE bool openInto(mic::ListenerPtr* p, char* err, size_t n) {
    std::string e;
    *p = mic::open(&e);
    snprintf(err, n, "%s", e.c_str());
    return bool(*p);
}

NOINLINE bool recordInto(lua_State* L, RecorderPtr* p, const char* path, const mic::RecordOptions& o, char* err, size_t n) {
    std::string e;
    *p = mic::record(resolve(L, path), o, &e);
    snprintf(err, n, "%s", e.c_str());
    return bool(*p);
}

mic::ListenerPtr* listener(lua_State* L) {
    auto* p = static_cast<mic::ListenerPtr*>(luaL_checkudata(L, 1, LISTENER));
    if (!*p)
        luaL_error(L, "microphone is closed");
    return p;
}

int m_open(lua_State* L) {
    if (!allowed(L))
        return fail(L, DENIED);
    auto* p = static_cast<mic::ListenerPtr*>(lua_newuserdatauv(L, sizeof(mic::ListenerPtr), 0));
    new (p) mic::ListenerPtr();
    luaL_setmetatable(L, LISTENER);
    char err[96];
    return openInto(p, err, sizeof(err)) ? 1 : fail(L, err);
}

int pushLevel(lua_State* L, int i) {
    const mic::Level v = mic::level(int(luaL_optinteger(L, i, 100)));
    lua_pushnumber(L, v.rms);
    lua_pushnumber(L, v.peak);
    return 2;
}

int l_level(lua_State* L) {
    listener(L);
    return pushLevel(L, 2);
}

int l_spectrum(lua_State* L) {
    listener(L);
    const lua_Integer n = luaL_optinteger(L, 2, 16);
    luaL_argcheck(L, n >= 1 && n <= 64, 2, "1..64");
    float v[64];
    mic::spectrum(v, int(n));
    lua_createtable(L, int(n), 0);
    for (lua_Integer i = 0; i < n; i++) {
        lua_pushnumber(L, v[i]);
        lua_rawseti(L, -2, i + 1);
    }
    return 1;
}

int l_read(lua_State* L) {
    mic::ListenerPtr* p = listener(L);
    const lua_Integer ms = luaL_checkinteger(L, 2);
    luaL_argcheck(L, ms >= 1 && ms <= 10000, 2, "1..10000 ms");
    const int total = int(ms) * int(mic::RATE) / 1000;
    luaL_Buffer b;
    auto* out = reinterpret_cast<int16_t*>(luaL_buffinitsize(L, &b, size_t(total) * 2));
    int got = 0;
    while (got < total) {
        const int n = (*p)->read(out + got, total - got, 50);
        if (n < 0)
            return fail(L, "microphone was turned off");
        got += n;
        if (aborted(L))
            return luaL_error(L, "interrupted");
    }
    luaL_pushresultsize(&b, size_t(total) * 2);
    return 1;
}

int l_close(lua_State* L) {
    static_cast<mic::ListenerPtr*>(luaL_checkudata(L, 1, LISTENER))->reset();
    return 0;
}

int m_record(lua_State* L) {
    const char* path = luaL_checkstring(L, 1);
    mic::RecordOptions o;
    if (lua_istable(L, 2)) {
        lua_getfield(L, 2, "max");
        o.maxSeconds = float(luaL_optnumber(L, -1, 0));
        lua_getfield(L, 2, "silence");
        o.silenceSeconds = float(luaL_optnumber(L, -1, 0));
        lua_getfield(L, 2, "threshold");
        o.threshold = float(luaL_optnumber(L, -1, o.threshold));
        lua_pop(L, 3);
    }
    if (!allowed(L))
        return fail(L, DENIED);
    auto* p = static_cast<RecorderPtr*>(lua_newuserdatauv(L, sizeof(RecorderPtr), 0));
    new (p) RecorderPtr();
    luaL_setmetatable(L, RECORDER);
    char err[192];
    return recordInto(L, p, path, o, err, sizeof(err)) ? 1 : fail(L, err);
}

mic::Recorder& recorder(lua_State* L) {
    return **static_cast<RecorderPtr*>(luaL_checkudata(L, 1, RECORDER));
}

int r_stop(lua_State* L) {
    recorder(L).stop();
    return 0;
}

int r_pause(lua_State* L) {
    recorder(L).pause(lua_isnoneornil(L, 2) || lua_toboolean(L, 2));
    return 0;
}

int r_seconds(lua_State* L) {
    lua_pushnumber(L, recorder(L).seconds());
    return 1;
}

int r_level(lua_State* L) {
    recorder(L);
    return pushLevel(L, 2);
}

NOINLINE void errorOf(const mic::Recorder& r, char* err, size_t n) {
    snprintf(err, n, "%s", r.error().c_str());
}

int r_state(lua_State* L) {
    static const char* const NAMES[] = {"recording", "paused", "done", "error"};
    const mic::Recorder& r = recorder(L);
    const mic::Recorder::State s = r.state();
    lua_pushstring(L, NAMES[int(s)]);
    if (s != mic::Recorder::State::Error)
        return 1;
    char err[96];
    errorOf(r, err, sizeof(err));
    lua_pushstring(L, err);
    return 2;
}

template <class T>
int gc(lua_State* L) {
    static_cast<T*>(lua_touserdata(L, 1))->~T();
    return 0;
}

int m_active(lua_State* L) {
    lua_pushboolean(L, mic::active());
    return 1;
}

int m_enabled(lua_State* L) {
    lua_pushboolean(L, mic::enabled());
    return 1;
}

int m_set_enabled(lua_State* L) {
    mic::setEnabled(lua_toboolean(L, 1));
    return 0;
}

int m_gain(lua_State* L) {
    lua_pushinteger(L, mic::gain());
    return 1;
}

int m_set_gain(lua_State* L) {
    mic::setGain(int(std::clamp<lua_Integer>(luaL_checkinteger(L, 1), 0, mic::GAIN_MAX)));
    return 0;
}

void metatable(lua_State* L, const char* name, const luaL_Reg* methods, lua_CFunction collect) {
    luaL_newmetatable(L, name);
    lua_newtable(L);
    luaL_setfuncs(L, methods, 0);
    lua_setfield(L, -2, "__index");
    lua_pushcfunction(L, collect);
    lua_setfield(L, -2, "__gc");
    lua_pop(L, 1);
}

} // namespace

static void openMic(lua_State* L) {
    static const luaL_Reg lm[] = {
        {"level", l_level}, {"spectrum", l_spectrum}, {"read", l_read}, {"close", l_close}, {nullptr, nullptr},
    };
    metatable(L, LISTENER, lm, gc<mic::ListenerPtr>);
    static const luaL_Reg rm[] = {
        {"stop", r_stop}, {"pause", r_pause}, {"seconds", r_seconds}, {"level", r_level}, {"state", r_state}, {nullptr, nullptr},
    };
    metatable(L, RECORDER, rm, gc<RecorderPtr>);
    static const luaL_Reg fns[] = {
        {"open", m_open}, {"record", m_record}, {"active", m_active}, {"enabled", m_enabled},
        {"set_enabled", m_set_enabled}, {"gain", m_gain}, {"set_gain", m_set_gain}, {nullptr, nullptr},
    };
    luaL_newlib(L, fns);
    lua_pushboolean(L, mic::available());
    lua_setfield(L, -2, "available");
    lua_pushinteger(L, lua_Integer(mic::RATE));
    lua_setfield(L, -2, "rate");
    lua_pushinteger(L, mic::GAIN_MAX);
    lua_setfield(L, -2, "gain_max");
    lua_setglobal(L, "mic");
}

extern const Module MIC_MODULES[];
const Module MIC_MODULES[] = {
    {"mic", openMic},
    {nullptr, nullptr},
};

} // namespace luart
