// Lua: serial і http (імена й поведінка — як у KeiraOS, реалізація своя поверх nilka::uart / nilka::http).
//   serial.supported — чи є на платі UART за замовчуванням (Knob — немає: serial.begin без пінів дає помилку)
//   serial.begin([baud = 115200 [, config [, rx [, tx]]]])  — піни за замовчуванням — роз'єм розширення плати
//   serial.available() -> n;  serial.read() -> байт | -1;  serial.read(n) -> рядок (до n байт);  serial.peek()
//   serial.write(рядок | байт);  serial.print(...);  serial.println(...);  serial.flush();  serial.end()
//   http.execute{url = ..., method = "GET", body = ..., file = шлях}
//     -> {code = статус, size = байт, response = тіло (без file), error = текст (при помилці)}
// Порт закривається наприкінці скрипта.
#include <lua.hpp>
#include <nilka.h>

#include "runtime.h"

namespace luart {

namespace {

namespace uart = nilka::uart;

void requireOpen(lua_State* L) {
    if (!uart::isOpen())
        luaL_error(L, "serial: call serial.begin() first");
}

int s_begin(lua_State* L) {
    const lua_Integer baud = luaL_optinteger(L, 1, 115200);
    const int rx = int(luaL_optinteger(L, 3, -1));
    const int tx = int(luaL_optinteger(L, 4, -1));
    if (!uart::begin(uint32_t(baud), rx, tx))
        return luaL_error(L, "serial: no UART pins on this board (pass rx, tx)");
    return 0;
}

int s_end(lua_State*) {
    uart::end();
    return 0;
}

int s_available(lua_State* L) {
    requireOpen(L);
    lua_pushinteger(L, lua_Integer(uart::available()));
    return 1;
}

int s_read(lua_State* L) {
    requireOpen(L);
    const lua_Integer n = luaL_optinteger(L, 1, 0);
    if (n <= 0) {
        lua_pushinteger(L, uart::read());
        return 1;
    }
    luaL_Buffer b;
    char* p = luaL_buffinitsize(L, &b, size_t(n));
    luaL_pushresultsize(&b, uart::read(reinterpret_cast<uint8_t*>(p), size_t(n)));
    return 1;
}

int s_peek(lua_State* L) {
    requireOpen(L);
    lua_pushinteger(L, uart::peek());
    return 1;
}

int s_write(lua_State* L) {
    requireOpen(L);
    size_t written = 0;
    if (lua_type(L, 1) == LUA_TNUMBER) {
        const uint8_t b = uint8_t(lua_tointeger(L, 1));
        written = uart::write(&b, 1);
    } else {
        size_t n = 0;
        const char* s = luaL_checklstring(L, 1, &n);
        written = uart::write(reinterpret_cast<const uint8_t*>(s), n);
    }
    lua_pushinteger(L, lua_Integer(written));
    return 1;
}

void printArgs(lua_State* L, bool newline) {
    requireOpen(L);
    const int n = lua_gettop(L);
    for (int i = 1; i <= n; i++) {
        size_t len = 0;
        const char* s = luaL_tolstring(L, i, &len);
        uart::write(reinterpret_cast<const uint8_t*>(s), len);
        lua_pop(L, 1);
        if (newline)
            uart::write(reinterpret_cast<const uint8_t*>("\r\n"), 2);
    }
}

int s_print(lua_State* L) {
    printArgs(L, false);
    return 0;
}

int s_println(lua_State* L) {
    printArgs(L, true);
    return 0;
}

int s_flush(lua_State* L) {
    requireOpen(L);
    uart::flush();
    return 0;
}

int s_noop(lua_State*) {
    return 0;
}

// Кінець скрипта (lua_close збирає сміття) — закрити порт
int s_gc(lua_State*) {
    uart::end();
    return 0;
}

const char* optField(lua_State* L, const char* key) {
    lua_getfield(L, 1, key);
    const char* s = lua_isstring(L, -1) ? lua_tostring(L, -1) : nullptr;
    lua_pop(L, 1); // рядок лишається живим у таблиці-аргументі
    return s;
}

// Виконання — у блоці з C++-об'єктами без Lua-викликів; результат складаємо після
int h_execute(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    const char* url = optField(L, "url");
    if (!url)
        return luaL_error(L, "http.execute: url is required");
    const char* method = optField(L, "method");
    const char* body = optField(L, "body");
    const char* file = optField(L, "file");
    std::string filePath;
    if (file) {
        filePath = resolve(L, file);
    }
    int code;
    size_t size;
    {
        nilka::http::Request r;
        r.url = url;
        if (method)
            r.method = method;
        if (body)
            r.body = body;
        r.file = filePath;
        nilka::http::Response res = nilka::http::execute(r);
        code = res.code;
        size = res.size;
        lua_newtable(L); // не кидає (крім out of memory — тоді витік рядків, прийнятно)
        lua_pushinteger(L, code);
        lua_setfield(L, -2, "code");
        lua_pushinteger(L, lua_Integer(size));
        lua_setfield(L, -2, "size");
        if (!file && !res.body.empty()) {
            lua_pushlstring(L, res.body.data(), res.body.size());
            lua_setfield(L, -2, "response");
        }
        if (!res.error.empty()) {
            lua_pushstring(L, res.error.c_str());
            lua_setfield(L, -2, "error");
        }
    }
    return 1;
}

} // namespace

void openComm(lua_State* L) {
    static const luaL_Reg serial[] = {
        {"begin", s_begin},       {"end", s_end},     {"available", s_available}, {"read", s_read},
        {"peek", s_peek},         {"write", s_write}, {"print", s_print},         {"println", s_println},
        {"flush", s_flush},       {"setTimeout", s_noop}, {nullptr, nullptr},
    };
    luaL_newlib(L, serial);
    lua_pushboolean(L, nilka::uart::supported());
    lua_setfield(L, -2, "supported");
    // Сторож: збирається при lua_close — закриває порт
    lua_newuserdatauv(L, 0, 0);
    lua_newtable(L);
    lua_pushcfunction(L, s_gc);
    lua_setfield(L, -2, "__gc");
    lua_setmetatable(L, -2);
    lua_setfield(L, -2, "_guard");
    lua_setglobal(L, "serial");

    static const luaL_Reg http[] = {
        {"execute", h_execute},
        {nullptr, nullptr},
    };
    luaL_newlib(L, http);
    lua_setglobal(L, "http");
}

} // namespace luart
