// Lua: serial і http (імена й поведінка — як у KeiraOS, реалізація своя поверх nilka::uart / nilka::http).
//   serial.supported — чи є на платі UART за замовчуванням (Knob — немає: serial.begin без пінів дає помилку)
//   serial.begin([baud = 115200 [, config [, rx [, tx]]]])  — піни за замовчуванням — роз'єм розширення плати
//   serial.available() -> n;  serial.read() -> байт | -1;  serial.read(n) -> рядок (до n байт);  serial.peek()
//   serial.write(рядок | байт);  serial.print(...);  serial.println(...);  serial.flush();  serial.end()
//   http.execute{url = ..., method = "GET", body = ..., headers = {ІМ'Я = ЗНАЧЕННЯ}, file = шлях}
//     -> {code = статус, size = байт, response = тіло (без file), error = текст (при помилці)}
//   http.request{...} -> job  — те саме у фоні (скрипт не чекає; запити йдуть по черзі, з'єднання тримається):
//     job:done() -> bool;  job:result() -> таблиця як у execute | nil (ще не готово);  job:cancel()
//   http.download{url =, image = | file =, names =, title =} -> true | nil, err;  http.downloading() -> n, err — docs/lua/network.md
// Порт закривається наприкінці скрипта.
#include <string.h>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <vector>

#include <lua.hpp>
#include <nilka.h>

#include "runtime.h"
#include "apps/luarunner/luarunner.h"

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
    const bool headers = lua_getfield(L, 1, "headers") == LUA_TTABLE; // лишається на стеку: рядки живі
    if (headers) {
        for (lua_pushnil(L); lua_next(L, -2); lua_pop(L, 1))
            if (lua_type(L, -2) != LUA_TSTRING || lua_type(L, -1) != LUA_TSTRING || strpbrk(lua_tostring(L, -2), "\r\n:") ||
                strpbrk(lua_tostring(L, -1), "\r\n"))
                luaL_error(L, "%s: bad header", fn);
    } else if (!lua_isnil(L, -1)) {
        luaL_error(L, "%s: headers must be a table", fn);
    }
    nilka::http::Request r;
    r.url = url;
    if (method)
        r.method = method;
    if (body)
        r.body = body;
    if (file)
        r.file = resolve(L, file);
    if (headers)
        for (lua_pushnil(L); lua_next(L, -2); lua_pop(L, 1))
            r.headers.emplace_back(lua_tostring(L, -2), lua_tostring(L, -1));
    lua_pop(L, 1);
    return r;
}

// Таблиця результату (не кидає, крім out of memory — тоді витік рядків, прийнятно)
void pushResponse(lua_State* L, nilka::http::Response& res, bool toFile) {
    lua_newtable(L);
    lua_pushinteger(L, res.code);
    lua_setfield(L, -2, "code");
    lua_pushinteger(L, lua_Integer(res.size));
    lua_setfield(L, -2, "size");
    if (!toFile && !res.body.empty()) {
        pushOwned(L, res.body);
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
        if (NILKA_LITE) // TLS просить 30+ КБ: сміття розбору скрипта (~20 КБ) — геть
            lua_gc(L, LUA_GCCOLLECT);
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

// --- http.download / http.downloading: довантажити файли, яких немає. Черга — userdata в реєстрі: зникла зі скриптом — скасовано
constexpr uint32_t RETRY_MS = 30000;
struct Failed {
    std::string url, error;
    uint32_t at;
};
nilka::os::RecursiveMutex failedMutex;
std::vector<Failed> failed; // спільне: без PSRAM скрипт між спробами перезапускається

std::string failedLately(const std::string& url) {
    std::lock_guard<nilka::os::RecursiveMutex> g(failedMutex);
    const uint32_t now = nilka::os::millis();
    failed.erase(std::remove_if(failed.begin(), failed.end(), [now](const Failed& f) { return now - f.at > RETRY_MS; }), failed.end());
    for (const Failed& f : failed)
        if (f.url == url)
            return f.error;
    return "";
}

struct Wanted {
    std::string url, path;
    bool image;
};

const char DOWNLOADS = 0; // ключ реєстру
struct Downloads {
    std::vector<std::shared_ptr<nilka::http::Job>> jobs; // пишуть у ФАЙЛ.part; готове перейменовує poll
    std::string error;

    static std::string target(const nilka::http::Job& j) {
        return j.request.file.substr(0, j.request.file.size() - 5);
    }
    size_t poll() {
        size_t left = 0;
        for (size_t i = 0; i < jobs.size();) {
            nilka::http::Job& j = *jobs[i];
            if (!j.done) {
                left += j.cancelled ? 0 : 1;
                i++;
                continue;
            }
            std::string e = j.response.error;
            if (e.empty() && j.response.code >= 0 && j.response.code != 200)
                e = "HTTP " + std::to_string(j.response.code);
            if (j.cancelled || (e.empty() && j.response.code < 0)) { // скасоване, доки чекало в черзі
                nilka::fs::remove(j.request.file);
            } else if (e.empty()) {
                nilka::fs::remove(target(j));
                if (!nilka::fs::rename(j.request.file, target(j)))
                    e = "can't write " + target(j);
            }
            if (!j.cancelled && !e.empty()) {
                nilka::fs::remove(j.request.file);
                downloadFailed(j.request.url, e);
                error = e;
            }
            jobs.erase(jobs.begin() + long(i));
        }
        return left;
    }
    // Новий список замінює старий: чого в ньому немає — скасувати
    void want(const std::vector<Wanted>& v) {
        poll();
        for (auto& j : jobs)
            j->cancelled = std::none_of(v.begin(), v.end(), [&](const Wanted& w) { return w.url == j->request.url; });
        for (const Wanted& w : v) {
            if (std::any_of(jobs.begin(), jobs.end(), [&](const auto& j) { return j->request.url == w.url; }))
                continue; // уже завантажене, та ще не забране, — теж: забере poll
            nilka::http::Request r;
            r.url = w.url;
            r.file = w.path + ".part";
            jobs.push_back(nilka::http::submit(std::move(r)));
        }
    }
    ~Downloads() {
        for (auto& j : jobs)
            j->cancelled = true;
    }
};

int dl_gc(lua_State* L) {
    static_cast<Downloads*>(lua_touserdata(L, 1))->~Downloads();
    return 0;
}

Downloads* downloads(lua_State* L, bool create) {
    if (lua_rawgetp(L, LUA_REGISTRYINDEX, &DOWNLOADS) == LUA_TNIL && create) {
        lua_pop(L, 1);
        new (lua_newuserdatauv(L, sizeof(Downloads), 0)) Downloads();
        lua_createtable(L, 0, 1);
        lua_pushcfunction(L, dl_gc);
        lua_setfield(L, -2, "__gc");
        lua_setmetatable(L, -2);
        lua_pushvalue(L, -1);
        lua_rawsetp(L, LUA_REGISTRYINDEX, &DOWNLOADS);
    }
    auto* d = static_cast<Downloads*>(lua_touserdata(L, -1));
    lua_pop(L, 1);
    return d;
}

std::string withName(const char* pattern, const char* name) {
    std::string s = pattern;
    const size_t p = s.find("%s");
    if (p != std::string::npos)
        s.replace(p, 2, name);
    return s;
}

// "" — пішло (без PSRAM — чекає, доки скрипт завершиться); інакше чому ні. Таблиця — на 1, імена — рядки
#ifdef _MSC_VER
__declspec(noinline)
#else
__attribute__((noinline))
#endif
void startDownload(lua_State* L, const char* url, const char* path, bool image, const char* title, char* why, size_t cap) {
    std::vector<Wanted> v;
    std::string last;
    const int n = lua_istable(L, -1) ? int(lua_rawlen(L, -1)) : 0;
    for (int i = 0; i < (n ? n : 1); i++) {
        const char* name = "";
        if (n) {
            lua_rawgeti(L, -1, i + 1);
            name = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : "";
        }
        Wanted w{withName(url, name), resolve(L, withName(path, name).c_str()), image};
        if (n)
            lua_pop(L, 1);
        if (fileExists(w.path))
            continue;
        const std::string e = failedLately(w.url);
        if (e.empty())
            v.push_back(std::move(w));
        else
            last = e;
    }
#if NILKA_LITE && NILKA_HAS_DISPLAY
    if (!v.empty()) {
        std::vector<LuaRunnerApp::Fetch> items;
        items.reserve(v.size());
        for (Wanted& w : v)
            items.push_back({std::move(w.url), std::move(w.path), w.image});
        LuaRunnerApp::download(std::move(items), title, context(L)->script);
        return;
    }
#else
    (void)title;
    if (Downloads* d = downloads(L, false)) {
        d->want(v);
        if (d->poll())
            return;
    }
#endif
    snprintf(why, cap, "%s", v.empty() ? last.empty() ? "nothing to download" : last.c_str() : "");
}

int refuse(lua_State* L, const char* why) {
    lua_pushnil(L);
    lua_pushstring(L, why);
    return 2;
}

// http.download{url =, image = | file =, names =, title =} -> true | nil, err
int h_download(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    lua_settop(L, 1);
    const char* url = optField(L, "url");
    const char* image = optField(L, "image");
    const char* path = image ? image : optField(L, "file");
    const char* title = optField(L, "title");
    luaL_argcheck(L, url && path, 1, "url and image (or file) are required");
    if (!permit(L, "net"))
        return refuse(L, NO_NET);
    if (nilka::wifi::state() != nilka::wifi::State::Connected)
        return refuse(L, "no WiFi");
#if NILKA_LITE && NILKA_HAS_DISPLAY
    // TLS просить 35-45 КБ, поруч із кадром їх немає: скрипт завершується, система завантажує й відкриває його знову
    if (!context(L)->gui || !context(L)->service.empty())
        return refuse(L, "not an app");
    if (releaseCanvas(L, false) < 1000) // користувач саме щось робить — не з-під рук
        return refuse(L, "busy");
#else
    downloads(L, true)->poll(); // готове — на місце, інакше просили б його вдруге
#endif
    lua_getfield(L, 1, "names");
    char why[96] = "";
    startDownload(L, url, path, image != nullptr, title ? title : "", why, sizeof(why));
    if (why[0])
        return refuse(L, why);
#if NILKA_LITE && NILKA_HAS_DISPLAY
    lua_settop(L, 0);
    releaseCanvas(L, true);
    lua_getglobal(L, "os");
    lua_getfield(L, -1, "exit");
    lua_call(L, 0, 0);
#endif
    lua_pushboolean(L, 1);
    return 1;
}

// http.downloading() -> скільки ще файлів [, остання помилка]
int h_downloading(lua_State* L) {
    Downloads* d = downloads(L, false);
    lua_pushinteger(L, d ? lua_Integer(d->poll()) : 0);
    if (!d || d->error.empty())
        return 1;
    lua_pushstring(L, d->error.c_str());
    d->error.clear();
    return 2;
}

} // namespace

void downloadFailed(const std::string& url, const std::string& error) {
    std::lock_guard<nilka::os::RecursiveMutex> g(failedMutex);
    if (failed.size() >= 32)
        failed.erase(failed.begin());
    failed.push_back({url, error, nilka::os::millis()});
}

bool fileExists(const std::string& path) {
    nilka::fs::Entry e;
    return nilka::fs::stat(path, e);
}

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
        {"download", h_download},
        {"downloading", h_downloading},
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
