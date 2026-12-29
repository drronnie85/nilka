// Lua: ext — піни розширення (nilka::ext): модуль extbridge по ESP-NOW і власні піни плати (Лілка P3-P8), одночасно.
// PIN — назва: "EXT 4" (модуль; "ext4"), "P3" (плата), підпис на модулі або число — GPIO модуля.
//   ext.available;  ext.ready([pin]) -> bool — модуль на зв'язку (пін плати — завжди);  ext.state() -> "off"|"searching"|"connected"|"pairing"
//   ext.wait([sec = 5 [, pin]]) -> bool — дочекатися;  ext.error() -> текст останньої помилки
//   ext.info() -> {chip, firmware, mac, i2c, spi, uart} модуля | nil
//   ext.pins(["in"|"out"|"adc"|"pwm"...]) -> {{name, label, module, gpio, input, output, adc, pwm, strapping, used, online}, ...}
//   ext.pin(x) -> назва | nil — чи є такий пін
//   ext.mode(pin, "in"|"out"|"pullup"|"pulldown"|"od" [, рівень]) -> bool
//   ext.write(pin, 0|1|bool [, at]) -> bool;  ext.read(pin) -> 0|1|nil;  ext.micros() — годинник для at
//   ext.pwm(pin, hz, duty 0..1) -> bool (hz 0 — вимкнути);  ext.adc(pin) -> мВ | nil
//   ext.watch(pin [, ms = 10]) / ext.stream(pin, ms) -> bool (0 — стоп);  ext.event() -> {type="pin"|"adc", pin, value, time} | nil
//   ext.i2c_begin(sda, scl [, hz]) -> bus | nil;  ext.i2c_end(bus);  ext.i2c_scan(bus) -> {адреси}
//   ext.i2c(bus, addr, write_str, read_n) -> статус (0 — ок), прочитаний рядок
//   ext.spi_begin(sck, miso, mosi [, hz = 4000000 [, mode = 0]]) -> bus | nil (miso або mosi nil — не потрібен);  ext.spi_end(bus)
//   ext.spi(bus, cs, str [, n]) -> прийняте (#str + n байтів; n — ще стільки ж нулів передати) | nil
//   ext.pulse_send(pin, {d1,d2,...} [, {first_high=true, repeat=1, gap=0, carrier=0, duty=0.33}]) -> bool, мкс кадру — відтворити
//       (замість таблиці — рядок "9000 4500 560"; carrier — Гц, ІЧ)
//   ext.pulse_in(pin, 0|1 [, timeout = 1000]) -> мкс | nil, помилка — перший імпульс цього рівня; {level=, timeout=, trigger=пін} — теж
//   ext.pulse_in(pin, {count = N [, level=, timeout=1000, trigger=]}) -> {N тривалостей мкс}, first_level — тиші не чекає (ШІМ, тахометр)
//   ext.pulse_in(pin, {gap=5000, min=60, timeout=5000, max=512}) -> {тривалості мкс}, first_level — пачка до тиші gap (пульти)
//   ext.spi_run(bus, {{"select", cs}, {"wait", pin, рівень, мкс}, {"xfer", str}, {"write", str}, {"read", n}, {"delay", мкс},
//       {"pin", pin, рівень}, {"deselect"}}) -> прийняте xfer і read підряд | nil — кроки одним повідомленням, виконує модуль
//   ext.uart_begin(rx, tx, baud) -> port | nil (rx або tx nil / "" — не потрібен);  ext.uart_end(port);  ext.uart_write(port, str) -> n
//   ext.uart_available(port) -> n;  ext.uart_read(port [, n]) -> рядок
// Шини й порти закриваються з кінцем скрипта, що відкрив їх останнім (ext.keep_open() — лишити); режими пінів, ШІМ — живуть.
// Модуль повторює налаштування після перепідключення.
#include <lua.hpp>
#include <nilka.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <atomic>
#include <string>
#include <vector>

#include "extproto.h"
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
std::atomic<uint32_t> owners[3][2][3]; // [вид][плата][номер]
std::atomic<uint32_t> nextOwner{0};
const char* const OWNER_KEY = "nilka.ext.owner";

enum Kind { K_I2C, K_UART, K_SPI };

std::atomic<uint32_t>& ownerOf(Kind kind, int n) {
    return owners[kind][(n & ext::LOCAL) != 0][(n & 0xFF) % 3];
}

int opened(lua_State* L, Kind kind, int n) {
    if (n < 0)
        return 0;
    lua_getfield(L, LUA_REGISTRYINDEX, OWNER_KEY);
    ownerOf(kind, n) = uint32_t(lua_tointeger(L, -1));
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
            if (owners[K_UART][local][n].compare_exchange_strong(mine, 0))
                ext::uartEnd(id);
            mine = me;
            if (owners[K_I2C][local][n].compare_exchange_strong(mine, 0))
                ext::i2cEnd(id);
            mine = me;
            if (owners[K_SPI][local][n].compare_exchange_strong(mine, 0))
                ext::spiEnd(id);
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
    lua_createtable(L, 0, 7);
    lua_pushstring(L, i.chip.c_str());
    lua_setfield(L, -2, "chip");
    lua_pushstring(L, i.firmware.c_str());
    lua_setfield(L, -2, "firmware");
    lua_pushstring(L, i.mac.c_str());
    lua_setfield(L, -2, "mac");
    lua_pushinteger(L, i.i2c);
    lua_setfield(L, -2, "i2c");
    lua_pushinteger(L, i.spi);
    lua_setfield(L, -2, "spi");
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
    return opened(L, K_I2C, ext::i2cOpen(sda, scl, uint32_t(luaL_optinteger(L, 3, 100000))));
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

int e_spi_begin(lua_State* L) {
    const int sck = pin(L, 1), miso = optPin(L, 2), mosi = optPin(L, 3);
    const lua_Integer hz = luaL_optinteger(L, 4, 4000000);
    luaL_argcheck(L, hz > 0, 4, "frequency");
    return opened(L, K_SPI, ext::spiOpen(sck, miso, mosi, uint32_t(hz), int(luaL_optinteger(L, 5, 0))));
}

int e_spi_end(lua_State* L) {
    ext::spiEnd(int(luaL_checkinteger(L, 1)));
    return 0;
}

// ext.spi(bus, cs, str [, n])
int e_spi(lua_State* L) {
    const int bus = int(luaL_checkinteger(L, 1)), cs = pin(L, 2);
    size_t wn = 0;
    const char* wr = luaL_optlstring(L, 3, "", &wn);
    const lua_Integer rn = luaL_optinteger(L, 4, 0);
    luaL_argcheck(L, rn >= 0 && rn <= 65536, 4, "0..65536");
    const size_t n = wn + size_t(rn);
    luaL_argcheck(L, n > 0, 3, "nothing to transfer");
    luaL_Buffer b;
    char* p = luaL_buffinitsize(L, &b, n); // передаємо з нього ж
    memcpy(p, wr, wn);
    memset(p + wn, 0, size_t(rn));
    uint8_t* d = reinterpret_cast<uint8_t*>(p);
    if (!ext::spiTransfer(bus, cs, d, d, n))
        return 0;
    luaL_pushresultsize(&b, n);
    return 1;
}

// Пін кроку: на тому ж пристрої, що й шина
uint8_t stepPin(lua_State* L, int i, int bus) {
    const int p = pin(L, i);
    if ((p & ext::LOCAL) != (bus & ext::LOCAL))
        luaL_error(L, "ext.spi_run: pin is on another device");
    return uint8_t(p);
}

int e_spi_run(lua_State* L) {
    const int bus = int(luaL_checkinteger(L, 1));
    luaL_checktype(L, 2, LUA_TTABLE);
    uint8_t ops[extp::SPI_MAX_OPS];
    extp::Writer w(ops, sizeof ops);
    static const char* const names[] = {"select", "deselect", "xfer", "write", "read", "delay", "pin", "wait", nullptr};
    static const uint8_t codes[] = {extp::SO_SELECT, extp::SO_DESELECT, extp::SO_XFER, extp::SO_WRITE,
                                    extp::SO_READ, extp::SO_DELAY, extp::SO_PIN, extp::SO_WAIT};
    const lua_Integer count = luaL_len(L, 2);
    for (lua_Integer i = 1; i <= count; i++) {
        lua_settop(L, 2);
        lua_rawgeti(L, 2, i);
        luaL_checktype(L, 3, LUA_TTABLE);
        for (int k = 1; k <= 4; k++)
            lua_rawgeti(L, 3, k); // 4 — назва, 5..7 — аргументи
        const uint8_t op = codes[luaL_checkoption(L, 4, nullptr, names)];
        w.u8(op);
        auto level = [L](int idx) { return uint8_t(lua_isboolean(L, idx) ? lua_toboolean(L, idx) : luaL_checkinteger(L, idx) != 0); };
        auto micros = [L](int idx) {
            const lua_Integer us = luaL_checkinteger(L, idx);
            luaL_argcheck(L, us >= 0 && us <= 65535, 2, "0..65535 us");
            return uint16_t(us);
        };
        if (op == extp::SO_SELECT) {
            w.u8(stepPin(L, 5, bus));
        } else if (op == extp::SO_XFER || op == extp::SO_WRITE) {
            size_t n = 0;
            const char* d = luaL_checklstring(L, 5, &n);
            luaL_argcheck(L, n > 0 && n <= sizeof ops, 2, "data of a step: 1..240 bytes");
            w.u8(uint8_t(n));
            w.bytes(d, n);
        } else if (op == extp::SO_READ) {
            const lua_Integer n = luaL_checkinteger(L, 5);
            luaL_argcheck(L, n > 0 && n <= lua_Integer(extp::SPI_MAX_READ), 2, "read: 1..242 bytes");
            w.u8(uint8_t(n));
        } else if (op == extp::SO_DELAY) {
            w.u16(micros(5));
        } else if (op == extp::SO_PIN || op == extp::SO_WAIT) {
            w.u8(stepPin(L, 5, bus));
            w.u8(level(6));
            if (op == extp::SO_WAIT)
                w.u16(micros(7));
        }
        luaL_argcheck(L, w.ok, 2, "too many steps for one message");
    }
    lua_settop(L, 2);
    uint8_t rd[extp::SPI_MAX_READ];
    const int n = ext::spiSequence(bus, ops, w.n, rd, sizeof rd);
    if (n < 0)
        return 0;
    lua_pushlstring(L, reinterpret_cast<const char*>(rd), size_t(n));
    return 1;
}

int e_pulse_send(lua_State* L) {
    const int p = pin(L, 1);
    if (lua_type(L, 2) != LUA_TSTRING)
        luaL_checktype(L, 2, LUA_TTABLE);
    bool first = true;
    int repeat = 1, gap = 0, carrier = 0, duty = 33;
    if (lua_istable(L, 3)) {
        lua_getfield(L, 3, "first_high");
        if (!lua_isnil(L, -1))
            first = lua_toboolean(L, -1);
        lua_pop(L, 1);
        lua_getfield(L, 3, "repeat");
        repeat = int(luaL_optinteger(L, -1, 1));
        lua_pop(L, 1);
        lua_getfield(L, 3, "gap");
        gap = int(luaL_optinteger(L, -1, 0));
        lua_pop(L, 1);
        lua_getfield(L, 3, "carrier");
        carrier = int(luaL_optinteger(L, -1, 0));
        lua_pop(L, 1);
        lua_getfield(L, 3, "duty");
        duty = int(luaL_optnumber(L, -1, 0.33f) * 100 + 0.5f);
        lua_pop(L, 1);
        luaL_argcheck(L, carrier == 0 || (carrier >= 1000 && carrier <= 1000000), 3, "carrier 1000..1000000 Hz");
    }
    // Буфер — userdata, не vector: помилка нижче — longjmp
    constexpr size_t MAX = extp::PULSE_MAX_SEND;
    auto* d = static_cast<uint16_t*>(lua_newuserdatauv(L, (MAX + 1) * 2, 0));
    size_t n = 0;
    lua_Integer us = 0;
    auto add = [&](lua_Integer v) {
        luaL_argcheck(L, v >= 1 && v <= 65535, 2, "duration 1..65535 us");
        d[n++] = uint16_t(v);
        us += v;
    };
    if (const char* text = lua_type(L, 2) == LUA_TSTRING ? lua_tostring(L, 2) : nullptr) {
        char* end = nullptr;
        for (long v = strtol(text, &end, 10); end != text && n <= MAX; v = strtol(text, &end, 10)) {
            add(v);
            text = end;
        }
    } else {
        for (lua_Integer i = 1, len = luaL_len(L, 2); i <= len && n <= MAX; i++) {
            lua_rawgeti(L, 2, i);
            add(luaL_checkinteger(L, -1));
            lua_pop(L, 1);
        }
    }
    lua_pushboolean(L, ext::pulseSend(p, d, n, first, repeat, gap, carrier, duty)); // 0 чи понад MAX — помилка там
    lua_pushinteger(L, us);
    return 2;
}

int optField(lua_State* L, int t, const char* k, int dflt) {
    lua_getfield(L, t, k);
    const int v = lua_isboolean(L, -1) ? lua_toboolean(L, -1) : int(luaL_optinteger(L, -1, dflt));
    lua_pop(L, 1);
    return v;
}

int pulseFailed(lua_State* L) {
    lua_pushnil(L);
    lua_pushstring(L, ext::lastError());
    return 2;
}

// Пачка імпульсів до тиші (RMT)
int pulseBurst(lua_State* L, int p) {
    const int gap = optField(L, 2, "gap", 5000), minv = optField(L, 2, "min", 60), tmo = optField(L, 2, "timeout", 5000);
    int maxe = optField(L, 2, "max", 512);
    if (maxe > 512)
        maxe = 512;
    uint16_t out[512];
    int first = 0;
    const int n = ext::pulseCapture(p, out, 512, &first, gap, minv, tmo, maxe);
    if (n < 0)
        return pulseFailed(L);
    lua_createtable(L, n, 0);
    for (int i = 0; i < n; i++) {
        lua_pushinteger(L, out[i]);
        lua_rawseti(L, -2, i + 1);
    }
    lua_pushinteger(L, first);
    return 2;
}

int e_pulse_in(lua_State* L) {
    const int p = pin(L, 1);
    int level = -1, count = 0, tmo = 1000, trigger = -1;
    if (lua_istable(L, 2)) {
        level = optField(L, 2, "level", -1);
        count = optField(L, 2, "count", 0);
        lua_getfield(L, 2, "trigger");
        trigger = optPin(L, lua_gettop(L)); // значення лишається на стеку — не заважає
        if (level < 0 && count == 0) {
            luaL_argcheck(L, trigger < 0, 2, "trigger needs level or count");
            return pulseBurst(L, p);
        }
        tmo = optField(L, 2, "timeout", tmo);
        luaL_argcheck(L, count >= 0 && count <= int(extp::PULSE_IN_MAX), 2, "count: 1..200");
    } else {
        level = lua_isboolean(L, 2) ? lua_toboolean(L, 2) : int(luaL_checkinteger(L, 2) != 0);
        tmo = int(luaL_optinteger(L, 3, tmo));
    }
    uint32_t out[extp::PULSE_IN_MAX];
    int first = 0;
    const int n = ext::pulseIn(p, level, out, count ? size_t(count) : 1, &first, tmo, trigger);
    if (n < 0)
        return pulseFailed(L);
    if (count == 0) { // один імпульс — просто число
        if (n == 0) {
            lua_pushnil(L);
            lua_pushliteral(L, "timeout");
            return 2;
        }
        lua_pushinteger(L, lua_Integer(out[0]));
        return 1;
    }
    lua_createtable(L, n, 0);
    for (int i = 0; i < n; i++) {
        lua_pushinteger(L, lua_Integer(out[i]));
        lua_rawseti(L, -2, i + 1);
    }
    lua_pushinteger(L, first);
    return 2;
}

int e_uart_begin(lua_State* L) {
    const int rx = optPin(L, 1), tx = optPin(L, 2);
    return opened(L, K_UART, ext::uartOpen(rx, tx, uint32_t(luaL_checkinteger(L, 3)), uint8_t(luaL_optinteger(L, 4, 3))));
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
// received, dropped, activity, pairings}
int e_status(lua_State* L) {
    lua_createtable(L, 0, 13);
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
    lua_pushinteger(L, lua_Integer(st.activity));
    lua_setfield(L, -2, "activity");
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

// Відкрити — лише самі позичені піни (обидва); далі — лише порт, який відкрив цей самий скрипт
bool lentUart(lua_State* L, int (*fn)(lua_State*)) {
    const std::vector<std::string>& lent = context(L)->lentPins;
    if (lent.empty())
        return false;
    if (fn == e_uart_begin) {
        const auto ok = [&](int i, bool optional) {
            if (lua_type(L, i) != LUA_TSTRING || !*lua_tostring(L, i))
                return optional && (lua_isnoneornil(L, i) || lua_type(L, i) == LUA_TSTRING);
            const int p = pinOf(lua_tostring(L, i));
            for (const std::string& n : lent)
                if (p >= 0 && p == pinOf(n.c_str()))
                    return true;
            return false;
        };
        return ok(1, false) && ok(2, true);
    }
    if ((fn != e_uart_read && fn != e_uart_write && fn != e_uart_available) || !lua_isinteger(L, 1))
        return false;
    lua_getfield(L, LUA_REGISTRYINDEX, OWNER_KEY);
    const uint32_t me = uint32_t(lua_tointeger(L, -1));
    lua_pop(L, 1);
    return me && ownerOf(K_UART, int(lua_tointeger(L, 1))) == me;
}

static void openExt(lua_State* L) {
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
        {"spi_begin", e_spi_begin},
        {"spi_end", e_spi_end},
        {"spi", e_spi},
        {"spi_run", e_spi_run},
        {"pulse_send", e_pulse_send},
        {"pulse_in", e_pulse_in},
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

extern const Module EXT_MODULES[];
const Module EXT_MODULES[] = {
    {"ext", openExt, true},
    {nullptr, nullptr},
};

} // namespace luart
