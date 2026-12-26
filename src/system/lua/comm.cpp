// Lua: serial і http (імена й поведінка — як у KeiraOS, реалізація своя поверх nilka::uart / nilka::http).
//   serial.supported — чи є на платі UART за замовчуванням (Knob — немає: serial.begin без пінів дає помилку)
//   serial.begin([baud = 115200 [, config [, rx [, tx]]]])  — піни за замовчуванням — роз'єм розширення плати
//   serial.available() -> n;  serial.read() -> байт | -1;  serial.read(n) -> рядок (до n байт);  serial.peek()
//   serial.write(рядок | байт);  serial.print(...);  serial.println(...);  serial.flush();  serial.end()
//   http.execute{url = ..., method = "GET", body = ..., file = шлях}
//     -> {code = статус, size = байт, response = тіло (без file), error = текст (при помилці)}
//   http.request{...} -> job  — те саме у фоні (скрипт не чекає; запити йдуть по черзі, з'єднання тримається):
//     job:done() -> bool;  job:result() -> таблиця як у execute | nil (ще не готово);  job:cancel()
// Порт закривається наприкінці скрипта.
#include <atomic>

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

// Порт один на всі скрипти. Хто відкрив останнім — той і власник: кінець ІНШОГО скрипта (напр. Settings,
// відкритого поверх трекера) порт не закриває. owner — номер відкриття; у стані — свій номер (ключ OWNER_KEY).
std::atomic<uint32_t> owner{0};
const char* const OWNER_KEY = "nilka.serial.owner";

uint32_t ownedBy(lua_State* L) {
    lua_getfield(L, LUA_REGISTRYINDEX, OWNER_KEY);
    const uint32_t v = uint32_t(lua_tointeger(L, -1));
    lua_pop(L, 1);
    return v;
}

#ifdef NILKA_EXT_UART_RX
// Пін плати вже в шині чи порту ext (той самий роз'єм)
bool extHolds(int gpio) {
    for (const nilka::ext::PinInfo& p : nilka::ext::pins())
        if (p.id == (gpio | nilka::ext::LOCAL) && (p.used == "uart" || p.used == "i2c") && !uart::usesPin(gpio))
            return true;
    return false;
}
#endif

int s_begin(lua_State* L) {
    const lua_Integer baud = luaL_optinteger(L, 1, 115200);
    const int rx = int(luaL_optinteger(L, 3, -1));
    const int tx = int(luaL_optinteger(L, 4, -1));
#ifdef NILKA_EXT_UART_RX
    if (extHolds(rx < 0 ? NILKA_EXT_UART_RX : rx) || extHolds(tx < 0 ? NILKA_EXT_UART_TX : tx))
        return luaL_error(L, "serial: pins are in use by ext");
#endif
    if (!uart::begin(uint32_t(baud), rx, tx))
        return luaL_error(L, "serial: no UART pins on this board (pass rx, tx)");
    lua_pushinteger(L, lua_Integer(++owner));
    lua_setfield(L, LUA_REGISTRYINDEX, OWNER_KEY);
    return 0;
}

int s_end(lua_State* L) {
    const uint32_t mine = ownedBy(L);
    if (mine && mine == owner.load()) // чужий порт не закриваємо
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
int s_gc(lua_State* L) {
    return s_end(L);
}

const char* optField(lua_State* L, const char* key) {
    lua_getfield(L, 1, key);
    const char* s = lua_isstring(L, -1) ? lua_tostring(L, -1) : nullptr;
    lua_pop(L, 1); // рядок лишається живим у таблиці-аргументі
    return s;
}

// Запит з таблиці-аргументу (url обов'язковий; file — відносно cwd скрипта)
nilka::http::Request requestFrom(lua_State* L, const char* fn) {
    luaL_checktype(L, 1, LUA_TTABLE);
    const char* url = optField(L, "url");
    if (!url)
        luaL_error(L, "%s: url is required", fn);
    const char* method = optField(L, "method");
    const char* body = optField(L, "body");
    const char* file = optField(L, "file");
    nilka::http::Request r;
    r.url = url;
    if (method)
        r.method = method;
    if (body)
        r.body = body;
    if (file)
        r.file = resolve(L, file);
    return r;
}

// Таблиця результату (не кидає, крім out of memory — тоді витік рядків, прийнятно)
void pushResponse(lua_State* L, const nilka::http::Response& res, bool toFile) {
    lua_newtable(L);
    lua_pushinteger(L, res.code);
    lua_setfield(L, -2, "code");
    lua_pushinteger(L, lua_Integer(res.size));
    lua_setfield(L, -2, "size");
    if (!toFile && !res.body.empty()) {
        lua_pushlstring(L, res.body.data(), res.body.size());
        lua_setfield(L, -2, "response");
    }
    if (!res.error.empty()) {
        lua_pushstring(L, res.error.c_str());
        lua_setfield(L, -2, "error");
    }
}

// Помилки Lua — longjmp, деструктори не викликаються: кидати може лише requestFrom (до створення запиту) і
// out of memory у pushResponse (тоді — витік рядків, прийнятно)
constexpr const char* NO_NET = "permission denied: net";

int h_execute(lua_State* L) {
    nilka::http::Request r = requestFrom(L, "http.execute");
    nilka::http::Response res;
    if (permit(L, "net")) {
        res = nilka::http::execute(r);
    } else {
        res.code = -1;
        res.error = NO_NET;
    }
    pushResponse(L, res, !r.file.empty());
    return 1;
}

// --- http.request: job — userdata з shared_ptr<Job>
const char* const JOB_MT = "nilka.http.job";

std::shared_ptr<nilka::http::Job>& jobOf(lua_State* L) {
    return *static_cast<std::shared_ptr<nilka::http::Job>*>(luaL_checkudata(L, 1, JOB_MT));
}

int h_request(lua_State* L) {
    nilka::http::Request r = requestFrom(L, "http.request");
    auto* ud = static_cast<std::shared_ptr<nilka::http::Job>*>(lua_newuserdatauv(L, sizeof(std::shared_ptr<nilka::http::Job>), 0));
    new (ud) std::shared_ptr<nilka::http::Job>();
    if (permit(L, "net")) {
        *ud = nilka::http::submit(std::move(r));
    } else { // уже готова відповідь з помилкою
        *ud = std::make_shared<nilka::http::Job>();
        (*ud)->request = std::move(r);
        (*ud)->response.code = -1;
        (*ud)->response.error = NO_NET;
        (*ud)->done = true;
    }
    luaL_setmetatable(L, JOB_MT);
    return 1;
}

int j_done(lua_State* L) {
    auto& j = jobOf(L);
    lua_pushboolean(L, j && j->done);
    return 1;
}

int j_result(lua_State* L) {
    auto& j = jobOf(L);
    if (!j || !j->done) {
        lua_pushnil(L);
        return 1;
    }
    pushResponse(L, j->response, !j->request.file.empty());
    return 1;
}

int j_cancel(lua_State* L) {
    auto& j = jobOf(L);
    if (j)
        j->cancelled = true;
    return 0;
}

int j_gc(lua_State* L) {
    auto* p = static_cast<std::shared_ptr<nilka::http::Job>*>(luaL_checkudata(L, 1, JOB_MT));
    if (*p)
        (*p)->cancelled = true; // скрипт закінчився / квиток забули — не виконувати
    p->~shared_ptr();
    return 0;
}

} // namespace

static void openSerial(lua_State* L) {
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
}

static void openHttp(lua_State* L) {
    static const luaL_Reg job[] = {
        {"done", j_done}, {"result", j_result}, {"cancel", j_cancel}, {"__gc", j_gc}, {nullptr, nullptr},
    };
    luaL_newmetatable(L, JOB_MT);
    luaL_setfuncs(L, job, 0);
    lua_pushvalue(L, -1);
    lua_setfield(L, -2, "__index");
    lua_pop(L, 1);

    static const luaL_Reg http[] = {
        {"execute", h_execute},
        {"request", h_request},
        {nullptr, nullptr},
    };
    luaL_newlib(L, http);
    lua_setglobal(L, "http");
}

extern const Module COMM_MODULES[];
const Module COMM_MODULES[] = {
    {"serial", openSerial, true},
    {"http", openHttp},
    {nullptr, nullptr},
};

} // namespace luart
