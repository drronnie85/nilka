// Lua: ext — піни розширення (nilka::ext): модуль extbridge по ESP-NOW і власні піни плати (Лілка P3-P8), одночасно.
// PIN — назва: "EXT 4" (модуль; "ext4"), "P3" (плата), "LED" (підпис на модулі) або число — GPIO модуля.
//   ext.available;  ext.ready([pin]) -> bool — модуль на зв'язку (пін плати — завжди);  ext.state() -> "off"|"searching"|"connected"|"pairing"
//   ext.wait([sec = 5 [, pin]]) -> bool — дочекатися;  ext.error() -> текст останньої помилки
//   ext.info() -> {chip, firmware, mac, i2c, uart} модуля | nil
//   ext.pins(["in"|"out"|"adc"|"pwm"...]) -> {{name, label, module, gpio, input, output, adc, pwm, strapping, used, online}, ...}
//   ext.pin(x) -> назва | nil — чи є такий пін
//   ext.mode(pin, "in"|"out"|"pullup"|"pulldown"|"od" [, рівень]) -> bool
//   ext.write(pin, 0|1|bool [, at]) -> bool;  ext.read(pin) -> 0|1|nil;  ext.micros() — годинник для at
//   ext.pwm(pin, hz, duty 0..1) -> bool (hz 0 — вимкнути);  ext.adc(pin) -> мВ | nil
//   ext.watch(pin [, ms = 10]) / ext.stream(pin, ms) -> bool (0 — стоп);  ext.event() -> {type="pin"|"adc", pin, value, time} | nil
//   ext.i2c_begin(sda, scl [, hz]) -> bus | nil;  ext.i2c_end(bus);  ext.i2c_scan(bus) -> {адреси}
//   ext.i2c(bus, addr, write_str, read_n) -> статус (0 — ок), прочитаний рядок
//   ext.uart_begin(rx, tx, baud) -> port | nil (rx або tx nil / "" — не потрібен);  ext.uart_end(port);  ext.uart_write(port, str) -> n
//   ext.uart_available(port) -> n;  ext.uart_read(port [, n]) -> рядок
// Шини й порти закриваються з кінцем скрипта, що відкрив їх останнім (ext.keep_open() — лишити); режими пінів, ШІМ — живуть.
// Модуль повторює налаштування після перепідключення.
#include <lua.hpp>
#include <nilka.h>

#include <stdio.h>
#include <string.h>

#include <atomic>
#include <string>
#include <vector>

#include "runtime.h"

namespace luart {

namespace {

namespace ext = nilka::ext;
namespace os = nilka::os;

const char* stateName(ext::State s) {
    switch (s) {
    case ext::State::Searching:
        return "searching";
    case ext::State::Connected:
        return "connected";
    case ext::State::Pairing:
        return "pairing";
    default:
        return "off";
    }
}

int pinOf(const char* name) {
    return ext::pinByName(name);
}

int pin(lua_State* L, int i = 1) {
    if (lua_type(L, i) == LUA_TNUMBER)
        return int(luaL_checkinteger(L, i)) & 0xFF;
    const char* name = luaL_checkstring(L, i);
    const int p = pinOf(name);
    if (p < 0)
        luaL_error(L, "ext: unknown pin '%s'", name);
    return p;
}

// Необов'язковий пін: nil, "", від'ємне число — немає
int optPin(lua_State* L, int i) {
    if (lua_isnoneornil(L, i) || (lua_type(L, i) == LUA_TNUMBER && lua_tointeger(L, i) < 0) ||
        (lua_type(L, i) == LUA_TSTRING && !*lua_tostring(L, i)))
        return -1;
    return pin(L, i);
}

void pushPin(lua_State* L, int id) {
    char name[16]; // без std::string під час виклику Lua
    snprintf(name, sizeof name, "%s", ext::pinName(id).c_str());
    lua_pushstring(L, name);
}

// Власники шин і портів: хто відкрив останнім, той і закриває з кінцем скрипта. Номер скрипта — у реєстрі.
std::atomic<uint32_t> owners[2][2][3]; // [uart][плата][номер]
std::atomic<uint32_t> nextOwner{0};
const char* const OWNER_KEY = "nilka.ext.owner";

std::atomic<uint32_t>& ownerOf(bool uart, int n) {
    return owners[uart][(n & ext::LOCAL) != 0][(n & 0xFF) % 3];
}

int opened(lua_State* L, bool uart, int n) {
    if (n < 0)
        return 0;
    lua_getfield(L, LUA_REGISTRYINDEX, OWNER_KEY);
    ownerOf(uart, n) = uint32_t(lua_tointeger(L, -1));
    lua_pushinteger(L, n);
    return 1;
}

int e_gc(lua_State* L) {
    lua_getfield(L, LUA_REGISTRYINDEX, OWNER_KEY);
    const uint32_t me = uint32_t(lua_tointeger(L, -1));
    for (int local = 0; me && local < 2; local++)
        for (int n = 0; n < 3; n++) {
            const int id = local ? n | ext::LOCAL : n;
            uint32_t mine = me;
            if (owners[1][local][n].compare_exchange_strong(mine, 0))
                ext::uartEnd(id);
            mine = me;
            if (owners[0][local][n].compare_exchange_strong(mine, 0))
                ext::i2cEnd(id);
        }
    return 0;
}

int e_keep_open(lua_State* L) {
    lua_pushinteger(L, 0);
    lua_setfield(L, LUA_REGISTRYINDEX, OWNER_KEY);
    return 0;
}

int result(lua_State* L, bool ok) {
    lua_pushboolean(L, ok);
    return 1;
}

int e_ready(lua_State* L) {
    return result(L, ext::ready(optPin(L, 1) < 0 ? 0 : pin(L, 1)));
}

int e_state(lua_State* L) {
    lua_pushstring(L, stateName(ext::state()));
    return 1;
}

int e_wait(lua_State* L) {
    const uint32_t ms = uint32_t(luaL_optnumber(L, 1, 5) * 1000);
    const int p = optPin(L, 2) < 0 ? 0 : pin(L, 2);
    const uint32_t t0 = os::millis();
    while (!ext::ready(p) && os::millis() - t0 < ms)
        os::sleepMs(20); // хук переривання Lua не діє в C — але чекаємо недовго
    return result(L, ext::ready(p));
}

int e_error(lua_State* L) {
    lua_pushstring(L, ext::lastError());
    return 1;
}

int e_info(lua_State* L) {
    ext::Info i;
    if (!ext::info(i))
        return 0;
    lua_createtable(L, 0, 6);
    lua_pushstring(L, i.chip.c_str());
    lua_setfield(L, -2, "chip");
    lua_pushstring(L, i.firmware.c_str());
    lua_setfield(L, -2, "firmware");
    lua_pushstring(L, i.mac.c_str());
    lua_setfield(L, -2, "mac");
    lua_pushinteger(L, i.i2c);
    lua_setfield(L, -2, "i2c");
    lua_pushinteger(L, i.uart);
    lua_setfield(L, -2, "uart");
    return 1;
}

// ext.pins([need...]) — дозволені піни плати й модуля; need: "in", "out", "adc", "pwm" (усі разом, через кому — теж)
int e_pins(lua_State* L) {
    uint8_t need = 0;
    for (int i = 1; i <= lua_gettop(L); i++) {
        const char* n = luaL_optstring(L, i, "");
        need |= (strstr(n, "in") ? ext::CAP_IN : 0) | (strstr(n, "out") ? ext::CAP_OUT : 0) |
                (strstr(n, "adc") ? ext::CAP_ADC : 0) | (strstr(n, "pwm") ? ext::CAP_PWM : 0);
    }
    const std::vector<ext::PinInfo> list = ext::pins(need);
    lua_createtable(L, int(list.size()), 0);
    for (size_t k = 0; k < list.size(); k++) {
        const ext::PinInfo& p = list[k];
        lua_createtable(L, 0, 11);
        lua_pushstring(L, p.name.c_str());
        lua_setfield(L, -2, "name");
        lua_pushstring(L, p.label.c_str());
        lua_setfield(L, -2, "label");
        lua_pushboolean(L, !(p.id & ext::LOCAL));
        lua_setfield(L, -2, "module");
        lua_pushinteger(L, p.id & 0xFF);
        lua_setfield(L, -2, "gpio");
        if (!p.used.empty()) {
            lua_pushstring(L, p.used.c_str());
            lua_setfield(L, -2, "used");
        }
        lua_pushboolean(L, p.online);
        lua_setfield(L, -2, "online");
        static const struct {
            const char* name;
            uint8_t cap;
        } CAPS[] = {{"input", ext::CAP_IN}, {"output", ext::CAP_OUT}, {"adc", ext::CAP_ADC}, {"pwm", ext::CAP_PWM},
                    {"strapping", ext::CAP_STRAP}};
        for (const auto& c : CAPS) {
            lua_pushboolean(L, p.caps & c.cap);
            lua_setfield(L, -2, c.name);
        }
        lua_rawseti(L, -2, lua_Integer(k + 1));
    }
    return 1;
}

// ext.pin(x) -> назва | nil
int e_pin(lua_State* L) {
    const int p = lua_type(L, 1) == LUA_TNUMBER ? int(luaL_checkinteger(L, 1)) : pinOf(luaL_checkstring(L, 1));
    if (p < 0)
        return 0;
    pushPin(L, p);
    return 1;
}

int e_mode(lua_State* L) {
    static const char* const names[] = {"in", "out", "pullup", "pulldown", "od", nullptr};
    static const ext::Mode modes[] = {ext::Mode::Input, ext::Mode::Output, ext::Mode::PullUp, ext::Mode::PullDown,
                                      ext::Mode::OpenDrain};
    const int p = pin(L);
    const int m = luaL_checkoption(L, 2, nullptr, names);
    const int v = lua_isboolean(L, 3) ? lua_toboolean(L, 3) : int(luaL_optinteger(L, 3, 0));
    return result(L, ext::pinMode(p, modes[m], v));
}

int e_write(lua_State* L) {
    const int p = pin(L);
    const int v = lua_isboolean(L, 2) ? lua_toboolean(L, 2) : int(luaL_checkinteger(L, 2) != 0);
    return result(L, ext::digitalWrite(p, v, uint64_t(luaL_optinteger(L, 3, 0))));
}

int e_read(lua_State* L) {
    const int v = ext::digitalRead(pin(L));
    if (v < 0)
        return 0;
    lua_pushinteger(L, v);
    return 1;
}

int e_micros(lua_State* L) {
    lua_pushinteger(L, lua_Integer(ext::micros()));
    return 1;
}

int e_pwm(lua_State* L) {
    const int p = pin(L);
    return result(L, ext::pwm(p, uint32_t(luaL_checkinteger(L, 2)), float(luaL_optnumber(L, 3, 0.5)),
                              uint64_t(luaL_optinteger(L, 4, 0))));
}

int e_adc(lua_State* L) {
    const int v = ext::adcRead(pin(L));
    if (v < 0)
        return 0;
    lua_pushinteger(L, v);
    return 1;
}

int e_watch(lua_State* L) {
    return result(L, ext::watch(pin(L), int(luaL_optinteger(L, 2, 10))));
}

int e_stream(lua_State* L) {
    return result(L, ext::adcStream(pin(L), int(luaL_checkinteger(L, 2))));
}

int e_event(lua_State* L) {
    ext::Event e;
    if (!ext::pollEvent(e))
        return 0;
    lua_createtable(L, 0, 4);
    lua_pushstring(L, e.type == ext::Event::Adc ? "adc" : "pin");
    lua_setfield(L, -2, "type");
    pushPin(L, e.pin);
    lua_setfield(L, -2, "pin");
    lua_pushinteger(L, e.value);
    lua_setfield(L, -2, "value");
    lua_pushinteger(L, lua_Integer(e.time));
    lua_setfield(L, -2, "time");
    return 1;
}

int e_i2c_begin(lua_State* L) {
    const int sda = pin(L, 1), scl = pin(L, 2);
    return opened(L, false, ext::i2cOpen(sda, scl, uint32_t(luaL_optinteger(L, 3, 100000))));
}

int e_i2c_end(lua_State* L) {
    ext::i2cEnd(int(luaL_checkinteger(L, 1)));
    return 0;
}

int e_i2c_scan(lua_State* L) {
    const std::vector<uint8_t> found = ext::i2cScan(int(luaL_checkinteger(L, 1)));
    lua_createtable(L, int(found.size()), 0);
    for (size_t i = 0; i < found.size(); i++) {
        lua_pushinteger(L, found[i]);
        lua_rawseti(L, -2, lua_Integer(i + 1));
    }
    return 1;
}

int e_i2c(lua_State* L) {
    const int bus = int(luaL_checkinteger(L, 1));
    const int addr = int(luaL_checkinteger(L, 2));
    size_t wn = 0;
    const char* wr = luaL_optlstring(L, 3, "", &wn);
    const lua_Integer rn = luaL_optinteger(L, 4, 0);
    luaL_argcheck(L, rn >= 0 && rn <= 240, 4, "0..240");
    uint8_t rd[240];
    const int st = ext::i2cTransfer(bus, uint8_t(addr), reinterpret_cast<const uint8_t*>(wr), wn, rd, size_t(rn));
    lua_pushinteger(L, st);
    if (st != 0)
        return 1;
    lua_pushlstring(L, reinterpret_cast<const char*>(rd), size_t(rn));
    return 2;
}

int e_uart_begin(lua_State* L) {
    const int rx = optPin(L, 1), tx = optPin(L, 2);
    return opened(L, true, ext::uartOpen(rx, tx, uint32_t(luaL_checkinteger(L, 3)), uint8_t(luaL_optinteger(L, 4, 3))));
}

int e_uart_end(lua_State* L) {
    ext::uartEnd(int(luaL_checkinteger(L, 1)));
    return 0;
}

int e_uart_write(lua_State* L) {
    size_t n = 0;
    const char* s = luaL_checklstring(L, 2, &n);
    lua_pushinteger(L, lua_Integer(ext::uartWrite(int(luaL_checkinteger(L, 1)), reinterpret_cast<const uint8_t*>(s), n)));
    return 1;
}

int e_uart_available(lua_State* L) {
    lua_pushinteger(L, lua_Integer(ext::uartAvailable(int(luaL_checkinteger(L, 1)))));
    return 1;
}

int e_uart_read(lua_State* L) {
    const int port = int(luaL_checkinteger(L, 1));
    const lua_Integer want = luaL_optinteger(L, 2, 256);
    luaL_argcheck(L, want > 0 && want <= 2048, 2, "1..2048");
    luaL_Buffer b;
    char* p = luaL_buffinitsize(L, &b, size_t(want));
    const size_t n = ext::uartRead(port, reinterpret_cast<uint8_t*>(p), size_t(want));
    luaL_pushresultsize(&b, n);
    return 1;
}

int e_shutdown(lua_State*) {
    ext::shutdown();
    return 0;
}

// ext.status() -> {enabled, has_local, state, paired, mac, channel, rtt_ms, sent, resent,
// received, dropped, pairings}
int e_status(lua_State* L) {
    lua_createtable(L, 0, 12);
    lua_pushboolean(L, ext::enabled());
    lua_setfield(L, -2, "enabled");
    lua_pushboolean(L, ext::hasLocal());
    lua_setfield(L, -2, "has_local");
    lua_pushstring(L, ext::toString(ext::state()));
    lua_setfield(L, -2, "state");
    lua_pushboolean(L, ext::paired());
    lua_setfield(L, -2, "paired");
    {
        const std::string mac = ext::pairedMac();
        lua_pushstring(L, mac.c_str());
    }
    lua_setfield(L, -2, "mac");
    const ext::LinkStats st = ext::stats();
    lua_pushinteger(L, st.channel);
    lua_setfield(L, -2, "channel");
    lua_pushnumber(L, st.rttUs / 1000.0);
    lua_setfield(L, -2, "rtt_ms");
    lua_pushinteger(L, lua_Integer(st.sent));
    lua_setfield(L, -2, "sent");
    lua_pushinteger(L, lua_Integer(st.resent));
    lua_setfield(L, -2, "resent");
    lua_pushinteger(L, lua_Integer(st.received));
    lua_setfield(L, -2, "received");
    lua_pushinteger(L, lua_Integer(st.dropped));
    lua_setfield(L, -2, "dropped");
    lua_pushinteger(L, lua_Integer(ext::pairingCount()));
    lua_setfield(L, -2, "pairings");
    return 1;
}

int e_set_enabled(lua_State* L) {
    ext::setEnabled(lua_toboolean(L, 1));
    return 0;
}

// ext.pair() — почати сполучення (60 с), ext.pair_stop(); результат — ext.status().pairings зріс
int e_pair(lua_State* L) {
    ext::startPairing();
    return 0;
}

int e_pair_stop(lua_State* L) {
    ext::stopPairing();
    return 0;
}

int e_forget(lua_State* L) {
    ext::forget();
    return 0;
}

} // namespace

void openExt(lua_State* L) {
    static const luaL_Reg fns[] = {
        {"status", e_status},
        {"set_enabled", e_set_enabled},
        {"pair", e_pair},
        {"pair_stop", e_pair_stop},
        {"forget", e_forget},
        {"ready", e_ready},
        {"state", e_state},
        {"wait", e_wait},
        {"error", e_error},
        {"info", e_info},
        {"pins", e_pins},
        {"pin", e_pin},
        {"keep_open", e_keep_open},
        {"mode", e_mode},
        {"write", e_write},
        {"read", e_read},
        {"micros", e_micros},
        {"pwm", e_pwm},
        {"adc", e_adc},
        {"watch", e_watch},
        {"stream", e_stream},
        {"event", e_event},
        {"i2c_begin", e_i2c_begin},
        {"i2c_end", e_i2c_end},
        {"i2c_scan", e_i2c_scan},
        {"i2c", e_i2c},
        {"uart_begin", e_uart_begin},
        {"uart_end", e_uart_end},
        {"uart_write", e_uart_write},
        {"uart_available", e_uart_available},
        {"uart_read", e_uart_read},
        {"shutdown", e_shutdown},
        {nullptr, nullptr},
    };
    luaL_newlib(L, fns);
    lua_pushboolean(L, ext::supported());
    lua_setfield(L, -2, "available");
    lua_pushinteger(L, lua_Integer(++nextOwner));
    lua_setfield(L, LUA_REGISTRYINDEX, OWNER_KEY);
    lua_newuserdatauv(L, 0, 0); // сторож: lua_close закриває наші шини й порти
    lua_newtable(L);
    lua_pushcfunction(L, e_gc);
    lua_setfield(L, -2, "__gc");
    lua_setmetatable(L, -2);
    lua_setfield(L, LUA_REGISTRYINDEX, "nilka.ext.guard");
    lua_setglobal(L, "ext");
}

} // namespace luart
