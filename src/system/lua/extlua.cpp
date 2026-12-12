// Lua: ext — піни розширення (nilka::ext): модуль extbridge по ESP-NOW або власні піни плати (Лілка P3-P8).
//   ext.available — є джерело пінів;  ext.ready() -> bool;  ext.state() -> "off"|"searching"|"connected"|"pairing"
//   ext.wait([sec = 5]) -> bool — дочекатися зв'язку;  ext.error() -> текст останньої помилки
//   ext.info() -> {chip, firmware, mac, i2c, uart, pins = {{gpio, name, input, output, adc, pwm}, ...}} | nil
//   ext.find(name) -> gpio | nil — пін за підписом ("LED", "P3")
//   ext.mode(pin, "in"|"out"|"pullup"|"pulldown"|"od" [, рівень]) -> bool
//   ext.write(pin, 0|1|bool [, at]) -> bool;  ext.read(pin) -> 0|1|nil;  ext.micros() — годинник для at
//   ext.pwm(pin, hz, duty 0..1) -> bool (hz 0 — вимкнути);  ext.adc(pin) -> мВ | nil
//   ext.watch(pin [, ms = 10]) / ext.stream(pin, ms) -> bool (0 — стоп);  ext.event() -> {type="pin"|"adc", pin, value, time} | nil
//   ext.i2c_begin(bus, sda, scl [, hz]);  ext.i2c_end(bus);  ext.i2c_scan(bus) -> {адреси}
//   ext.i2c(bus, addr, write_str, read_n) -> статус (0 — ок), прочитаний рядок
//   ext.uart_begin(port, rx, tx, baud);  ext.uart_end(port);  ext.uart_write(port, str) -> n
//   ext.uart_available(port) -> n;  ext.uart_read(port [, n]) -> рядок
// Налаштування пінів живуть і після скрипта (як у Arduino), модуль повторює їх після перепідключення.
#include <lua.hpp>
#include <nilka.h>

#include <string.h>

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

int pin(lua_State* L, int i = 1) {
    return int(luaL_checkinteger(L, i));
}

int result(lua_State* L, bool ok) {
    lua_pushboolean(L, ok);
    return 1;
}

int e_ready(lua_State* L) {
    return result(L, ext::ready());
}

int e_state(lua_State* L) {
    lua_pushstring(L, stateName(ext::state()));
    return 1;
}

int e_wait(lua_State* L) {
    const uint32_t ms = uint32_t(luaL_optnumber(L, 1, 5) * 1000);
    const uint32_t t0 = os::millis();
    while (!ext::ready() && os::millis() - t0 < ms)
        os::sleepMs(20); // хук переривання Lua не діє в C — але чекаємо недовго
    return result(L, ext::ready());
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
    lua_createtable(L, int(i.pins.size()), 0);
    for (size_t k = 0; k < i.pins.size(); k++) {
        const ext::Pin& p = i.pins[k];
        lua_createtable(L, 0, 6);
        lua_pushinteger(L, p.gpio);
        lua_setfield(L, -2, "gpio");
        lua_pushstring(L, p.name.c_str());
        lua_setfield(L, -2, "name");
        lua_pushboolean(L, p.caps & ext::CAP_IN);
        lua_setfield(L, -2, "input");
        lua_pushboolean(L, p.caps & ext::CAP_OUT);
        lua_setfield(L, -2, "output");
        lua_pushboolean(L, p.caps & ext::CAP_ADC);
        lua_setfield(L, -2, "adc");
        lua_pushboolean(L, p.caps & ext::CAP_PWM);
        lua_setfield(L, -2, "pwm");
        lua_rawseti(L, -2, lua_Integer(k + 1));
    }
    lua_setfield(L, -2, "pins");
    return 1;
}

int e_find(lua_State* L) {
    const char* name = luaL_checkstring(L, 1);
    ext::Info i;
    if (ext::info(i))
        for (const ext::Pin& p : i.pins)
            if (p.name == name) {
                lua_pushinteger(L, p.gpio);
                return 1;
            }
    return 0;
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
    lua_pushinteger(L, e.pin);
    lua_setfield(L, -2, "pin");
    lua_pushinteger(L, e.value);
    lua_setfield(L, -2, "value");
    lua_pushinteger(L, lua_Integer(e.time));
    lua_setfield(L, -2, "time");
    return 1;
}

int e_i2c_begin(lua_State* L) {
    return result(L, ext::i2cBegin(int(luaL_checkinteger(L, 1)), int(luaL_checkinteger(L, 2)),
                                   int(luaL_checkinteger(L, 3)), uint32_t(luaL_optinteger(L, 4, 100000))));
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
    return result(L, ext::uartBegin(int(luaL_checkinteger(L, 1)), int(luaL_checkinteger(L, 2)),
                                    int(luaL_checkinteger(L, 3)), uint32_t(luaL_checkinteger(L, 4)),
                                    uint8_t(luaL_optinteger(L, 5, 3))));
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

} // namespace

void openExt(lua_State* L) {
    static const luaL_Reg fns[] = {
        {"ready", e_ready},
        {"state", e_state},
        {"wait", e_wait},
        {"error", e_error},
        {"info", e_info},
        {"find", e_find},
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
    lua_setglobal(L, "ext");
}

} // namespace luart
