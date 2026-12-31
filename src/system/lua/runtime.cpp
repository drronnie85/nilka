#include "runtime.h"

#include "manifest.h"
#include "pool.h"
#include "system/keepawake.h"
#include "lang.h"
#include "system/perm.h"
#include "system/procs.h"
#include "system/users.h"
#include "system/pkg/pkg.h"
#include "system/i18n.h"

#include <mutex>
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <string.h>

#include <algorithm>
#include <initializer_list>
#include <vector>

#include <nilka.h>

#include <lua.hpp>

#if NILKA_LITE && !defined(NILKA_SIM)
#include <esp_memory_utils.h>
#endif

// Чи лежить p у flash прошивки. З PSRAM — завжди ні: там ці адреси спільні
extern "C" int nilka_in_flash(const void* p) {
#if NILKA_LITE && !defined(NILKA_SIM)
    return esp_ptr_in_drom(p);
#else
    (void)p;
    return 0;
#endif
}

namespace luart {

namespace {

char EXIT_KEY; // os.exit() кидає lightuserdata(&EXIT_KEY) — це не помилка

// Хук переривання — одноразовий: таск "lua watch" раз на WATCH_MS взводить його на наступну інструкцію
// (lua_sethook можна викликати асинхронно — так робить і lua.c із сигналу). Постійний хук з лічильником
// інструкцій змушував Lua 5.4 обробляти хук на кожній інструкції — скрипти були вдвічі повільніші.
constexpr uint32_t WATCH_MS = 100;

nilka::os::RecursiveMutex& statesMtx() {
    static nilka::os::RecursiveMutex m;
    return m;
}
std::vector<lua_State*>& states() {
    static std::vector<lua_State*> v;
    return v;
}

void hook(lua_State* L, lua_Debug*);

void watchTask(void*) {
    for (;;) {
        nilka::os::sleepMs(WATCH_MS);
        statesMtx().lock();
        for (lua_State* L : states())
            if (!context(L)->hookOff)
                lua_sethook(L, hook, LUA_MASKCOUNT, 1);
        statesMtx().unlock();
    }
}

void watch(lua_State* L) {
    std::lock_guard<nilka::os::RecursiveMutex> g(statesMtx());
    static bool started = false;
    if (!started) {
        started = true;
        // Лише виставляє прапорці — стек у PSRAM; пріоритет вищий за скрипти, щоб встигав і під важким циклом
        {
            nilka::os::NoAppTag clean; // спільна служба — не від імені застосунку, що перший її торкнувся
            nilka::os::startTask("lua watch", watchTask, nullptr, 2048, 5, -1, true);
        }
    }
    states().push_back(L);
}

void unwatch(lua_State* L) {
    statesMtx().lock();
    auto& v = states();
    for (size_t i = 0; i < v.size(); i++)
        if (v[i] == L) {
            v.erase(v.begin() + long(i));
            break;
        }
    statesMtx().unlock();
}

} // namespace

// Без PSRAM: Lua, якій бракує пам'яті, прибирає сама й пробує ще раз, а C++ (меню, списки) — std::bad_alloc і перезапуск.
// Тому прибрати до того, як пам'ять скінчиться; не частіше ніж раз на 300 мс — інакше скрипт лише прибирав би
void tidy(lua_State* L) {
#if NILKA_LITE
    Context* c = context(L);
    const uint32_t now = nilka::os::millis();
    if (nilka::sys::freeHeap() >= 40 * 1024 || now - c->lastTidy < 300)
        return;
    lua_gc(L, LUA_GCCOLLECT);
    c->lastTidy = nilka::os::millis();
#else
    (void)L;
#endif
}

namespace {

void hook(lua_State* L, lua_Debug*) {
    lua_sethook(L, nullptr, 0, 0); // одноразовий
    Context* c = context(L);
    if (c->hookOff)
        return;
    // Віддати процесор (на ESP інакше голодує idle-таск і спрацьовує watchdog)
    const uint32_t now = nilka::os::millis();
    if (now - c->lastYield > 100) {
        nilka::os::sleepMs(1);
        c->lastYield = now;
    }
    if (c->killed || (c->aborted && c->aborted())) {
        if (!c->killed && c->abortThrown && int32_t(now - c->abortThrown) < 1000) // |1 — може бути на 1 мс попереду
            return;
        if (!c->abortThrown)
            c->abortThrown = now | 1;
        luaL_error(L, "interrupted");
    }
    tidy(L);
}

int l_print(lua_State* L) {
    shell::Output* out = context(L)->out;
    const int n = lua_gettop(L);
    for (int i = 1; i <= n; i++) {
        size_t len;
        const char* s = luaL_tolstring(L, i, &len);
        if (out) {
            if (i > 1)
                out->write("\t", 1);
            out->write(s, len);
        }
        lua_pop(L, 1);
    }
    if (out)
        out->write("\n", 1);
    return 0;
}

// io.write -> той самий вивід, що й print (stdout на ESP нікуди не веде)
int l_write(lua_State* L) {
    shell::Output* out = context(L)->out;
    const int n = lua_gettop(L);
    for (int i = 1; i <= n; i++) {
        size_t len;
        const char* s = luaL_checklstring(L, i, &len);
        if (out)
            out->write(s, len);
    }
    return 0;
}

} // namespace

std::string randomName(const char* prefix, const char* ext) {
    static const char ABC[] = "abcdefghijklmnopqrstuvwxyz0123456789";
    uint8_t r[8];
    nilka::crypto::random(r, sizeof(r));
    std::string s = prefix;
    for (uint8_t b : r)
        s += ABC[b % 36];
    return s + ext;
}

namespace {

// os.tmpname() — унікальне ім'я в /tmp (очищується при старті); файл не створюється
int l_tmpname(lua_State* L) {
    char b[64];
    snprintf(b, sizeof(b), "%s/%s", nilka::fs::TMP, randomName("lua_", "").c_str());
    lua_pushstring(L, b);
    return 1;
}

// _(text, ...) — переклад (upvalue 1 — таблиця lang/<мова>.lua скрипта); з аргументами — string.format
int l_tr(lua_State* L) {
    luaL_checkstring(L, 1);
    const int n = lua_gettop(L);
    lua_pushvalue(L, 1);
    if (lua_rawget(L, lua_upvalueindex(1)) != LUA_TSTRING) {
        lua_pop(L, 1);
        // Системні застосунки (/rom) — ще й словник ОС (i18n.cpp): спільні слова не дублюються в lang/
        if (context(L)->script.compare(0, 5, "/rom/") == 0)
            lua_pushstring(L, ui::tr(lua_tostring(L, 1)));
        else
            lua_pushvalue(L, 1);
    }
    if (n == 1)
        return 1;
    lua_getglobal(L, "string");
    lua_getfield(L, -1, "format");
    lua_remove(L, -2);
    lua_insert(L, -2); // format, переклад
    for (int i = 2; i <= n; i++)
        lua_pushvalue(L, i);
    lua_call(L, n, 1);
    return 1;
}

// Встановити глобальну _ з таблицею перекладів (на вершині стеку; забирається)
void setTr(lua_State* L) {
    lua_pushcclosure(L, l_tr, 1);
    lua_setglobal(L, "_");
}

// (див. runtime.h)
} // namespace

std::vector<std::string> splitArgs(const std::string& s) {
    std::vector<std::string> out;
    std::string cur;
    bool have = false;
    char q = 0;
    for (char c : s) {
        if (q) {
            if (c == q)
                q = 0;
            else
                cur += c;
        } else if (c == '"' || c == '\'') {
            q = c;
            have = true;
        } else if (c == ' ' || c == '\t') {
            if (have || !cur.empty())
                out.push_back(cur);
            cur.clear();
            have = false;
        } else {
            cur += c;
        }
    }
    if (have || !cur.empty())
        out.push_back(cur);
    return out;
}

void splitCommand(const std::string& line, std::string& path, std::vector<std::string>& args) {
    args.clear();
    nilka::fs::Entry e;
    if (nilka::fs::stat(line, e) && !e.dir) {
        path = line;
        return;
    }
    std::vector<std::string> w = splitArgs(line);
    path = w.empty() ? std::string() : w[0];
    if (!w.empty())
        args.assign(w.begin() + 1, w.end());
}

std::string joinArgs(const std::vector<std::string>& args) {
    std::string s;
    for (const std::string& a : args) {
        if (!s.empty())
            s += ' ';
        if (a.empty() || a.find_first_of(" \t\"'") != std::string::npos) {
            const char q = a.find('"') == std::string::npos ? '"' : '\'';
            s += q + a + q;
        } else {
            s += a;
        }
    }
    return s;
}

namespace {

// os.getenv(name) — зі змінних оболонки, що запустила скрипт (PWD — поточна папка)
int l_getenv(lua_State* L) {
    const char* name = luaL_checkstring(L, 1);
    Context* c = context(L);
    if (!strcmp(name, "PWD")) {
        lua_pushstring(L, c->cwd.c_str());
        return 1;
    }
    auto it = c->env.find(name);
    if (it == c->env.end())
        lua_pushnil(L);
    else
        lua_pushlstring(L, it->second.data(), it->second.size());
    return 1;
}

int l_exit(lua_State* L) {
    int code = 0;
    if (lua_isboolean(L, 1))
        code = lua_toboolean(L, 1) ? 0 : 1;
    else
        code = int(luaL_optinteger(L, 1, 0));
    context(L)->exitCode = code;
    lua_pushlightuserdata(L, &EXIT_KEY);
    return lua_error(L);
}

// os.exec(cmd) — закінчити скрипт і виконати cmd замість нього (як exec в Unix): пам'ять Lua тоді вже вільна. $? — її код.
// Лише команди ОС (без мітки застосунку): після скрипта його обмеження вже не діють
int l_execNext(lua_State* L) {
    Context* c = context(L);
    size_t n;
    const char* cmd = luaL_checklstring(L, 1, &n);
    if (!c->canExec || nilka::os::appTag())
        return luaL_error(L, "os.exec: system shell commands only");
    c->next.assign(cmd, n);
    lua_settop(L, 0);
    return l_exit(L);
}

// Обгортка функції з шляхами: upvalue 1 — оригінал, upvalue 2 — бітова маска аргументів-шляхів.
// Шлях -> абсолютний шлях пристрою -> native() (у симуляторі — папка на диску).
// Окрема функція: у кадрі з lua_call (нижче) не лишається C++-об'єктів. MSVC розкручує longjmp помилки Lua
// через кадри з таблицями розкрутки — з std::string у тому самому кадрі симулятор псував купу (os.exit у dofile).
#ifdef _MSC_VER
__declspec(noinline)
#else
__attribute__((noinline))
#endif
void replacePath(lua_State* L, int i) {
    {
        const std::string p = nilka::fs::native(resolveOnly(L, lua_tostring(L, i)));
        lua_pushlstring(L, p.data(), p.size()); // не кидає (крім браку пам'яті)
    }
    lua_replace(L, i);
}

// Права (users: не-root не пише в системні папки, не читає /etc/shadow). Окрема функція — див. replacePath
#ifdef _MSC_VER
__declspec(noinline)
#else
__attribute__((noinline))
#endif
bool accessDenied(lua_State* L, int i, bool write) {
    const std::string p = resolve(L, lua_tostring(L, i)); // питає files
    return !nilka::fs::writable(p, write ? nullptr : "r");
}

// Як перевіряти шляхи (upvalue 3)
enum PathAccess { READ = 0, IO_OPEN = 1, WRITE = 2, READ_RAISE = 3 };

int l_pathWrapper(lua_State* L) {
    const lua_Integer mask = lua_tointeger(L, lua_upvalueindex(2));
    const int access = int(lua_tointeger(L, lua_upvalueindex(3)));
    bool write = access == WRITE;
    if (access == IO_OPEN && lua_type(L, 2) == LUA_TSTRING) {
        const char* m = lua_tostring(L, 2);
        write = strchr(m, 'w') || strchr(m, 'a') || strchr(m, '+');
    }
    const int n = lua_gettop(L);
    for (int i = 1; i <= n && i <= 8; i++) {
        if (!(mask & (1 << (i - 1))) || lua_type(L, i) != LUA_TSTRING)
            continue;
        if (accessDenied(L, i, write)) {
            if (access == READ_RAISE)
                return luaL_error(L, "%s: Permission denied", lua_tostring(L, i));
            lua_pushnil(L);
            lua_pushfstring(L, "%s: Permission denied", lua_tostring(L, i));
            lua_pushinteger(L, 13); // EACCES
            return 3;
        }
        replacePath(L, i);
    }
    lua_pushvalue(L, lua_upvalueindex(1));
    lua_insert(L, 1);
    lua_call(L, n, LUA_MULTRET);
    return lua_gettop(L);
}

// Віртуальні файли (/proc/*, /dev/null) — не на диску: io.open/io.lines відкривають їх через fs::virtualOpen.
// 1 — віртуальний (f — FILE* або nullptr), 0 — звичайний шлях. Окрема функція: C++-об'єкти не в кадрі з lua_call.
#ifdef _MSC_VER
__declspec(noinline)
#else
__attribute__((noinline))
#endif
int openVirtual(lua_State* L, const char* path, const char* mode, FILE** f) {
    const std::string dev = resolve(L, path);
    return nilka::fs::virtualOpen(dev, mode, *f) ? 1 : 0;
}

int closeVirtualStream(lua_State* L) {
    luaL_Stream* p = static_cast<luaL_Stream*>(luaL_checkudata(L, 1, LUA_FILEHANDLE));
    const bool ok = nilka::fs::close(p->f);
    if (!ok)
        errno = EIO;
    return luaL_fileresult(L, ok, nullptr);
}

// Помістити FILE* у стандартний файловий об'єкт Lua (як io.open)
void pushStream(lua_State* L, FILE* f) {
    luaL_Stream* p = static_cast<luaL_Stream*>(lua_newuserdatauv(L, sizeof(luaL_Stream), 0));
    p->closef = nullptr; // поки не готовий — __gc нічого не закриє
    luaL_setmetatable(L, LUA_FILEHANDLE);
    p->f = f;
    p->closef = closeVirtualStream;
}

// io.open: upvalue 1 — обгортка шляхів (звичайні файли)
int l_ioOpen(lua_State* L) {
    const char* path = luaL_checkstring(L, 1);
    const char* mode = luaL_optstring(L, 2, "r");
    FILE* f = nullptr;
    if (!openVirtual(L, path, mode, &f)) {
        lua_pushvalue(L, lua_upvalueindex(1));
        lua_insert(L, 1);
        lua_call(L, lua_gettop(L) - 1, LUA_MULTRET);
        if (auto* p = static_cast<luaL_Stream*>(luaL_testudata(L, 1, LUA_FILEHANDLE)))
            if (p->f)
                setvbuf(p->f, nullptr, _IOFBF, 8192); // як fs::open: дрібні записи на картку дуже повільні
        return lua_gettop(L);
    }
    if (!f) {
        lua_pushnil(L);
        lua_pushfstring(L, "%s: cannot open", path);
        return 2;
    }
    pushStream(L, f);
    return 1;
}

// io.lines(path, ...): для віртуального — f:lines(...) (файл закриє __gc)
int l_ioLines(lua_State* L) {
    FILE* f = nullptr;
    if (lua_type(L, 1) != LUA_TSTRING || !openVirtual(L, lua_tostring(L, 1), "r", &f)) {
        lua_pushvalue(L, lua_upvalueindex(1));
        lua_insert(L, 1);
        lua_call(L, lua_gettop(L) - 1, LUA_MULTRET);
        return lua_gettop(L);
    }
    if (!f)
        return luaL_error(L, "%s: cannot open", lua_tostring(L, 1));
    pushStream(L, f);
    lua_replace(L, 1); // замість шляху — файл
    lua_getfield(L, 1, "lines");
    lua_insert(L, 1);
    lua_call(L, lua_gettop(L) - 1, LUA_MULTRET);
    return lua_gettop(L);
}

void wrapVirtual(lua_State* L, const char* name, lua_CFunction fn) {
    lua_getglobal(L, "io");
    lua_getfield(L, -1, name);
    lua_pushcclosure(L, fn, 1);
    lua_setfield(L, -2, name);
    lua_pop(L, 1);
}

void wrap(lua_State* L, const char* table, const char* name, int mask, int access) {
    if (table) {
        lua_getglobal(L, table);
        lua_getfield(L, -1, name);
    } else {
        lua_getglobal(L, name);
    }
    lua_pushinteger(L, mask);
    lua_pushinteger(L, access);
    lua_pushcclosure(L, l_pathWrapper, 3);
    if (table) {
        lua_setfield(L, -2, name);
        lua_pop(L, 1);
    } else {
        lua_setglobal(L, name);
    }
}

// Системні дії — лише root (users): обгортка над функцією таблиці, оригінал — upvalue
int l_rootOnly(lua_State* L) {
    if (!users::isRoot())
        return luaL_error(L, "%s: permission denied (need root)", lua_tostring(L, lua_upvalueindex(2)));
    lua_pushvalue(L, lua_upvalueindex(1));
    lua_insert(L, 1);
    lua_call(L, lua_gettop(L) - 1, LUA_MULTRET);
    return lua_gettop(L);
}

// Системні дії модулів
struct RootRule {
    const char* table;
    const char* names[12];
};
const RootRule ROOT_RULES[] = {
    {"sys", {"reboot"}},
    {"time", {"sync", "set_zone"}},
    {"fs", {"set_home"}},
    {"ui", {"inject", "screen_text", "set_buffer_lines", "console"}},
    {"wifi", {"set_enabled", "connect", "disconnect", "forget", "set_hostname", "set_txpower", "set_setup", "set_fallback", "set_setup_password"}},
    {"prefs", {"set", "remove", "clear"}},
    {"service", {"start", "stop", "restart", "enable", "disable", "add", "remove", "set_restart", "reload"}},
    {"ext", {"set_enabled", "pair", "pair_stop", "forget"}},
    {"btaudio", {"set_enabled", "connect", "connect_last", "disconnect", "forget"}},
    {"btkeyboard", {"set_enabled", "scan", "connect", "forget"}},
    {"ble", {"set_enabled"}}, // advertise — дія GUI-застосунку з попередженням, не системна операція
    {"usbkeyboard", {"start", "stop"}}, // забирає USB (консоль, прошивку) до перезапуску; stop — перезапуск
    {"mic", {"set_enabled", "set_gain"}},
    {"pkg", {"install", "remove"}},
    {"users", {"add", "remove", "add_to_group", "remove_from_group", "set_enabled", "set_auto_login"}},
};

int msgHandler(lua_State* L) {
    if (lua_touserdata(L, 1) == &EXIT_KEY)
        return 1;
    const char* msg = lua_tostring(L, 1);
    if (!msg)
        msg = lua_pushfstring(L, "(error object is a %s value)", luaL_typename(L, 1));
    Context* c = context(L);
    // ^C у терміналі, шпалери змінили чи накрили — не помилка скрипта
    if ((c->readByte || c->wallpaper) && c->aborted && c->aborted()) {
        c->interrupted = true;
        return 1;
    }
    luaL_traceback(L, L, msg, 1);
    return 1;
}

// Помилка на вершині стека -> її текст (лишається там же); чи забракло пам'яті — у Context::noMemory
const char* explain(lua_State* L, int status) {
    const char* why = lua_tostring(L, -1);
    context(L)->noMemory = status == LUA_ERRMEM || (why && (strstr(why, "not enough memory") || strstr(why, "out of memory")));
    if (why && strncmp(why, "?:-1: ", 6) == 0) { // код без зневаджувальних даних (loadScript)
        const std::string& path = context(L)->script;
        lua_pushfstring(L, "%s: %s", path.c_str() + path.rfind('/') + 1, why + 6);
        lua_replace(L, -2);
        why = lua_tostring(L, -1);
    }
    return why;
}

// pcall з traceback; помилку друкує
bool call(lua_State* L, int nargs, int nresults) {
    const int base = lua_gettop(L) - nargs;
    lua_pushcfunction(L, msgHandler);
    lua_insert(L, base);
    const int st = lua_pcall(L, nargs, nresults, base);
    lua_remove(L, base);
    if (st == LUA_OK)
        return true;
    const bool exited = lua_touserdata(L, -1) == &EXIT_KEY;
    if (exited)
        context(L)->exited = true;
    else if (!context(L)->killed && !context(L)->interrupted) { // закрили полотно (Back) — це не помилка, мовчимо
        const char* why = explain(L, st);
        if (shell::Output* out = context(L)->out)
            out->printf("%s\n", why ? why : "error");
    }
    lua_pop(L, 1);
    return exited;
}

bool report(lua_State* L, int status) {
    if (status == LUA_OK)
        return true;
    const char* why = explain(L, status);
    if (shell::Output* out = context(L)->out)
        out->printf("%s\n", why);
    lua_pop(L, 1);
    return false;
}

// require шукає: папка скрипта (runFile), /rom/lua (вбудовані: getopt...), /usr/lib (пакети), ~/lib, поточна папка.
// Вбудовані — перед пакетними: інакше lib/getopt.lua з пакета виконали б скрипти /rom — від root і без обмежень.
// Системні — до тих, куди пише звичайний користувач: інакше його getopt.lua у /tmp виконав би root (sudo pkg ...)
void setPackagePath(lua_State* L, const std::string& scriptDir = "") {
    const std::string cwd = context(L)->cwd;
    std::string path;
    const std::string dirs[] = {scriptDir, "/rom/lua", ::pkg::libDir(), users::homeOf(users::current()) + "/lib", cwd};
    for (size_t i = 0; i < 5; i++) {
        const std::string& dir = dirs[i];
        if (dir.empty() || (i > 0 && dir == scriptDir))
            continue;
        const std::string d = nilka::fs::native(dir);
        path += d + "/?.lua;" + d + "/?/init.lua;";
    }
    lua_getglobal(L, "package");
    lua_pushlstring(L, path.data(), path.size());
    lua_setfield(L, -2, "path");
    lua_pushliteral(L, "");
    lua_setfield(L, -2, "cpath");
    lua_pop(L, 1);
}

// Код скрипта виконується з його міткою; той самий таск може вести кілька скриптів (хост віджетів)
class Tagged {
public:
    explicit Tagged(const Context* c) : prev(nilka::os::appTag()) {
        if (c && c->tag)
            nilka::os::setAppTag(c->tag);
    }
    ~Tagged() {
        nilka::os::setAppTag(prev);
    }
    Tagged(const Tagged&) = delete;
    Tagged& operator=(const Tagged&) = delete;

private:
    int prev;
};

// Мітка для скрипта, якщо таск ще без обмежень (дочірнє успадковує мітку того, хто запустив)
void identify(lua_State* L, const std::string& path, const std::vector<std::string>& args) {
    Context* c = context(L);
    if (c->tag || c->trusted || nilka::os::appTag())
        return;
    perm::Start s;
    s.script = path;
    s.screen = c->gui && c->screen && !c->wallpaper && !c->widget;
    s.pid = c->pid;
    if (c->userArgs)
        for (const std::string& a : args)
            if (!a.empty() && a[0] != '-')
                s.userFiles.push_back(resolveOnly(L, a.c_str()));
    c->tag = perm::begin(s);
}

char PRELUDE_KEY; // реєстр: таблиця вже завантажених службових функцій (PARTS)

struct DumpBuf {
    char* p = nullptr;
    size_t n = 0, cap = 0;
};

int dumpWriter(lua_State*, const void* p, size_t n, void* out) {
    DumpBuf* b = static_cast<DumpBuf*>(out);
    if (b->n + n > b->cap) {
        const size_t cap = b->n + n + 1024;
        char* np = static_cast<char*>(realloc(b->p, cap));
        if (!np)
            return 1;
        b->p = np;
        b->cap = cap;
    }
    memcpy(b->p + b->n, p, n);
    b->n += n;
    return 0;
}

// Замінити функцію на вершині такою ж без зневаджувальних даних (рядки, імена): код — на 20-30 % менший. Бракує пам'яті на копію —
// лишається як є. Байткод тут власний, щойно скомпільований: заборони чужого це не обходить
int stripTop(lua_State* L, const char* name) {
    DumpBuf b;
    int st = LUA_OK;
    if (lua_dump(L, dumpWriter, &b, 1) == 0 && b.n) {
        lua_pop(L, 1);
        if (NILKA_LITE) // повна копія й сміття розбору — геть, перш ніж читати стислу: інакше в пам'яті всі три
            lua_gc(L, LUA_GCCOLLECT);
        st = luaL_loadbufferx(L, b.p, b.n, name, "b");
    }
    free(b.p);
    return st;
}

// Скрипт з файлу (native — справжній шлях) — на стек. Полегшена: /rom — готовий байткод просто з flash
int loadScript(lua_State* L, const char* native) {
#if NILKA_LITE && !defined(NILKA_SIM)
    if (const nilka::fs::RomFile* f = nilka::fs::romFile(native)) {
        if (f->code)
            return luaL_loadbufferx(L, reinterpret_cast<const char*>(f->code), f->codeSize, "=rom", "b");
        const int st = luaL_loadfilex(L, native, "t");
        return st == LUA_OK ? stripTop(L, "=rom") : st;
    }
    if (strstr(native, "/usr/")) { // встановлений пакет: ~третина коду — номери рядків та імена для зневадження; свої скрипти їх мають
        const int st = luaL_loadfilex(L, native, "t");
        const char* base = strrchr(native, '/');
        return st == LUA_OK ? stripTop(L, base ? base + 1 : native) : st;
    }
#endif
    return luaL_loadfilex(L, native, "t");
}

// Тека для state: ~/appdata застосунку закрита, крім своєї теки, тож батьківські створює ядро (без питань про files)
int l_makeDir(lua_State* L) {
    const char* dir = luaL_checkstring(L, 1);
    {
        const std::string d = dir;
        nilka::fs::Entry e;
        if (nilka::fs::stat(d, e) && e.dir)
            return 0;
        for (size_t i = 1; i <= d.size(); i++)
            if ((i == d.size() || d[i] == '/') && !perm::mkdirOwn(d.substr(0, i)))
                nilka::fs::mkdir(d.substr(0, i));
    }
    return 0;
}

// Службові частини на Lua. Кожна вантажиться з першим зверненням до її функції (pushPart): разом вони коштували кожному стану
// 9 КБ, а програмі без state, кадрів і рядка не потрібна жодна. Код частин може виконуватись уже після скрипта — глобальні тут
// беруться, як і раніше, у мить виклику, а make_dir (дозвіл на теку стану) скрипту не передається.
// state: save_state / read_state / methods (метатаблиця); аргументи — make_dir, _G, шлях файлу стану
const char STATE_LUA[] = R"lua(
local make_dir, G, statePath = ...

-- Серіалізація state: рядки, числа, булеві, вкладені таблиці (без циклів); решта пропускається
local function ser(v, out, depth, seen)
  local t = type(v)
  if t == "number" then
    if v ~= v or v == math.huge or v == -math.huge then return false end
    out[#out + 1] = math.type(v) == "integer" and string.format("%d", v) or string.format("%.17g", v)
  elseif t == "string" then
    out[#out + 1] = string.format("%q", v)
  elseif t == "boolean" then
    out[#out + 1] = tostring(v)
  elseif t == "table" then
    if seen[v] or depth > 32 then return false end
    seen[v] = true
    out[#out + 1] = "{"
    for k, x in pairs(v) do
      local kt = type(k)
      if kt == "string" or kt == "number" or kt == "boolean" then
        local mark = #out
        out[#out + 1] = "["
        local ok = ser(k, out, depth + 1, seen)
        if ok then
          out[#out + 1] = "]="
          ok = ser(x, out, depth + 1, seen)
        end
        if ok then
          out[#out + 1] = ",\n"
        else
          for i = #out, mark + 1, -1 do out[i] = nil end
        end
      end
    end
    out[#out + 1] = "}"
    seen[v] = nil
  else
    return false
  end
  return true
end

-- Папка файлу стану створюється лише при записі (порожніх папок в appdata не лишати)
local function mkdirs_for(path)
  local dir = path:match("^(.*)/[^/]*$")
  if dir then make_dir(dir) end
end

-- state.save([path]) — у файл стану скрипта (або path)
local function save_state(path)
  local state = rawget(G, "state") -- скрипт міг поставити на _G strict
  if type(path) == "table" then path = nil end -- state:save()
  path = path or statePath
  if not path or type(state) ~= "table" then return false end
  -- порожній стан і файлу ще немає — нічого не писати
  if next(state) == nil and not io.open(path, "r") then return true end
  local out = {"return "}
  ser(state, out, 0, {})
  mkdirs_for(path)
  local f, err = io.open(path, "w")
  if not f then return false, err end
  f:write(table.concat(out), "\n")
  f:close()
  return true
end

local read_state

local function methods()
  return {__index = {
    save = save_state,
    -- state.load([path]) — замінити state вмістом файлу; false, якщо файлу немає / він зіпсований
    load = function(path)
      if type(path) == "table" then path = nil end
      local t = read_state(path or statePath)
      if not t then return false end
      state = setmetatable(t, getmetatable(state))
      return true
    end,
    reset = function()
      state = setmetatable({}, getmetatable(state))
      if statePath then os.remove(statePath) end
    end,
  }}
end

read_state = function(path)
  if not path then return nil end
  local f = loadfile(path, "t", {})
  if not f then return nil end
  local ok, r = pcall(f)
  if ok and type(r) == "table" then return r end
  return nil
end

return {save_state = save_state, read_state = read_state, methods = methods}
)lua";

const char LOOP_LUA[] = R"lua(
-- Цикл кадрів nilka.update/draw (сервіс — до зупинки)
local function frames()
  local last = sys.millis()
  while not service.stopping() do
    local now = sys.millis()
    local dt = (now - last) / 1000
    last = now
    if nilka.update then nilka.update(dt) end
    if nilka.draw then
      nilka.draw()
      display.render()
    end
    local frame = service.interval and math.floor(service.interval * 1000) or 1000 // math.max(1, nilka.fps or 30)
    local spent = sys.millis() - now
    sys.sleep(spent < frame and frame - spent or 0)
  end
end

local function loop()
  if not service.stopping() then
    if nilka.init then nilka.init() end
    if nilka.update or nilka.draw then frames() end
  end
  -- Сервіс зупиняють (service NAME stop): прибрати за собою
  if service.stopping() and service.on_stop then service.on_stop() end
end

return {loop = loop}
)lua";

const char WIDGET_LUA[] = R"lua(
-- Віджет-рядок (desklet без draw): скрипт повернув {icon, name, value, open, admin, visible, slider, change, interval,
-- tick, done}; рядки й значення — рядком або функцією. Стан — у nilka._row (читає хост); -> мс до наступного
local function val(x)
  if type(x) == "function" then return x() end
  return x
end

local function row_frame(n, first, dt)
  local r = n.row
  -- tick — за розкладом interval; позачерговий кадр (змінили повзунок, стіл знову видно) — без нього
  if not first and r.tick and dt * 1000 >= (tonumber(r.interval) or 0) - 20 then r.tick() end
  local s = {name = val(r.name), icon = val(r.icon), visible = true, open = type(r.open) == "function",
             admin = r.admin and true or false}
  if s.open and not s.admin and direct then s.launch = direct[r.open] end -- rom/lua/setting.lua: app()
  if r.visible ~= nil then s.visible = val(r.visible) and true or false end
  if s.visible then
    if r.slider then
      s.slider = val(r.slider)
    else
      local v = val(r.value)
      if v ~= nil then s.value = tostring(v) end
    end
  end
  n._row = s
  local iv = tonumber(r.interval)
  return iv and iv > 0 and iv or 3600000 -- без interval — лише на вимогу (стіл знову видно, змінили повзунок)
end

local function row_change(v, n)
  local r = (n or nilka).row
  if r and r.change then r.change(v) end
end

local function row_done(_, n)
  local r = (n or nilka).row
  if r and r.done then r.done() end
end

-- Рядок, запущений як програма (тап на столі, ui.launch, lua з оболонки): open(); admin — від root
local function row_open()
  local r = nilka.row
  if type(r.open) ~= "function" then return end
  if r.admin and ui and ui.require_admin then ui.require_admin(r.open) else r.open() end
end

-- Кадр віджета статусбару (цикл веде хост): -> мс до наступного кадру. n — його таблиця nilka (спільний стан: своя в кожного)
local function widget_frame(first, dt, n)
  n = n or nilka
  if n.row then return row_frame(n, first, dt) end
  if first and n.init then n.init() end
  if n.update then n.update(dt) end
  if n.draw then
    n.draw()
    display.render()
  end
  return math.floor(1000 / math.max(0.01, tonumber(n.fps) or 1))
end

local function widget_tap(_, n)
  local f = rawget(n, "tap")
  n._tapped = f ~= nil
  if f then f() end
end

return {widget_frame = widget_frame, row_change = row_change, row_done = row_done, row_open = row_open, widget_tap = widget_tap}
)lua";

struct Part {
    const char* code;
    size_t size;
    const char* name;
    const char* fns[6];
};
const Part PARTS[] = {
    {STATE_LUA, sizeof(STATE_LUA) - 1, "=state", {"save_state", "read_state", "methods", nullptr}},
    {LOOP_LUA, sizeof(LOOP_LUA) - 1, "=loop", {"loop", nullptr}},
    {WIDGET_LUA, sizeof(WIDGET_LUA) - 1, "=widget", {"widget_frame", "row_change", "row_done", "row_open", "widget_tap", nullptr}},
};

// Службова функція — на стек. Не вийшло (пам'ять) — там рядок помилки: виклик його дасть звичайну помилку Lua
void pushPart(lua_State* L, const char* fn) {
    lua_rawgetp(L, LUA_REGISTRYINDEX, &PRELUDE_KEY);
    const int t = lua_gettop(L);
    if (lua_getfield(L, t, fn) != LUA_TNIL) {
        lua_remove(L, t);
        return;
    }
    lua_pop(L, 1);
    for (const Part& p : PARTS)
        for (const char* const* n = p.fns; *n; n++) {
            if (strcmp(*n, fn) != 0)
                continue;
            if (loadBuiltin(L, p.code, p.size, p.name) == LUA_OK) {
                lua_pushcfunction(L, l_makeDir);
                lua_pushglobaltable(L);
                lua_pushstring(L, context(L)->statePath.c_str());
                if (lua_pcall(L, 3, 1, 0) == LUA_OK)
                    for (const char* const* k = p.fns; *k; k++) {
                        lua_getfield(L, -1, *k);
                        lua_setfield(L, t, *k);
                    }
            }
            if (lua_istable(L, -1)) {
                lua_getfield(L, -1, fn);
                lua_remove(L, -2);
            }
            lua_remove(L, t);
            return;
        }
    lua_pushnil(L);
    lua_remove(L, t);
}

// nilka.need_gui() — необов'язкова рання перевірка: без права на екран — повідомлення й вихід з кодом 1 ще до побічних
// дій. Без неї ядро однаково не відкриє полотно / ui.Menu (помилка), а діалоги ui.* підуть текстом у термінал.
int l_needGui(lua_State* L) {
    lua_settop(L, 0);
    if (lua_getglobal(L, "nilka") == LUA_TTABLE && lua_getfield(L, -1, "screen") != LUA_TNIL && lua_toboolean(L, -1))
        return 0;
    Context* c = context(L);
    if (shell::Output* out = c->err ? c->err : c->out)
        out->printf("%s: graphical app, start it from the screen\n",
                    c->script.empty() ? "script" : c->script.c_str() + c->script.rfind('/') + 1);
    lua_settop(L, 0);
    lua_pushinteger(L, 1);
    return l_exit(L);
}

// Таблиця nilka (цикл init/update/draw) і service: як у Keira — service.name (ім'я скрипта), service.interval (с між update;
// замість nilka.fps), service.list(); сервіси nilka (svc): service.stopping(), on_stop, set_status(), керування — modules.cpp
void openPrelude(lua_State* L) {
    lua_createtable(L, 0, 8);
    lua_pushinteger(L, 30);
    lua_setfield(L, -2, "fps");
    for (const char* k : {"fullscreen", "gui", "screen"}) {
        lua_pushboolean(L, false);
        lua_setfield(L, -2, k);
    }
    lua_pushliteral(L, "en");
    lua_setfield(L, -2, "lang");
    lua_pushcfunction(L, l_needGui);
    lua_setfield(L, -2, "need_gui");
    lua_setglobal(L, "nilka");
    lua_createtable(L, 0, 4);
    lua_pushliteral(L, "");
    lua_setfield(L, -2, "name");
    lua_setglobal(L, "service");
    lua_newtable(L);
    lua_rawsetp(L, LUA_REGISTRYINDEX, &PRELUDE_KEY);
}

// _G.__newindex (upvalue 1 — попередній): state = state or {...} — нова таблиця теж отримує save/load/reset
int l_newGlobal(lua_State* L) {
    lua_settop(L, 3);
    if (lua_type(L, 2) == LUA_TSTRING && strcmp(lua_tostring(L, 2), "state") == 0 && lua_istable(L, 3)) {
        if (lua_getmetatable(L, 3)) {
            lua_pop(L, 1);
        } else {
            pushPart(L, "methods");
            lua_call(L, 0, 1);
            lua_setmetatable(L, 3);
        }
    }
    if (lua_isnil(L, lua_upvalueindex(1))) {
        lua_rawset(L, 1);
        return 0;
    }
    lua_pushvalue(L, lua_upvalueindex(1));
    lua_insert(L, 1);
    lua_call(L, 3, 0);
    return 0;
}

// Перед скриптом (арг. 1 — чи є файл стану). Як у Keira: немає — state = nil (скрипт пише state = state or {...})
int l_loadState(lua_State* L) {
    lua_pushnil(L);
    if (lua_toboolean(L, 1)) {
        pushPart(L, "read_state");
        lua_pushstring(L, context(L)->statePath.c_str());
        lua_call(L, 1, 1);
        if (lua_istable(L, -1)) {
            pushPart(L, "methods");
            lua_call(L, 0, 1);
            lua_setmetatable(L, -2);
        }
    }
    lua_setglobal(L, "state");
    lua_pushglobaltable(L);
    if (!lua_getmetatable(L, -1))
        lua_newtable(L);
    lua_getfield(L, -1, "__newindex");
    lua_pushcclosure(L, l_newGlobal, 1);
    lua_setfield(L, -2, "__newindex");
    lua_setmetatable(L, -2);
    return 0;
}

// Після скрипта: він міг поставити на _G чи nilka будь-яку метатаблицю — поза pcall лише raw
int rawGlobal(lua_State* L, const char* name) {
    lua_pushglobaltable(L);
    lua_pushstring(L, name);
    const int type = lua_rawget(L, -2);
    lua_remove(L, -2);
    return type;
}

bool hasState(lua_State* L) {
    const bool r = rawGlobal(L, "state") == LUA_TTABLE;
    lua_pop(L, 1);
    return r;
}

// Чи є що робити циклу кадрів (nilka.init / update / draw) або зупинці сервісу
bool needsLoop(lua_State* L) {
    if (!context(L)->service.empty() || context(L)->stopRequested)
        return true;
    const int top = lua_gettop(L);
    bool r = rawGlobal(L, "nilka") != LUA_TTABLE || lua_getmetatable(L, -1);
    for (const char* k : {"init", "update", "draw"}) {
        if (r)
            break;
        lua_pushstring(L, k);
        r = lua_rawget(L, top + 1) != LUA_TNIL;
        lua_pop(L, 1);
    }
    lua_settop(L, top);
    return r;
}

// Викликати службову функцію (PARTS; через call: помилки друкуються)
bool callPrelude(lua_State* L, const char* name) {
    pushPart(L, name);
    return call(L, 0, 0);
}

} // namespace

int loadBuiltin(lua_State* L, const char* code, size_t n, const char* name) {
    const int st = luaL_loadbufferx(L, code, n, name, "t");
    return st == LUA_OK ? stripTop(L, name) : st;
}

void protectModule(lua_State* L, const char* table) {
    for (const RootRule& r : ROOT_RULES) {
        if (strcmp(r.table, table) != 0)
            continue;
        if (lua_getglobal(L, table) == LUA_TTABLE)
            for (const char* n : r.names) {
                if (!n)
                    break;
                if (lua_getfield(L, -1, n) != LUA_TFUNCTION) {
                    lua_pop(L, 1);
                    continue;
                }
                lua_pushfstring(L, "%s.%s", table, n);
                lua_pushcclosure(L, l_rootOnly, 2);
                lua_setfield(L, -2, n);
            }
        lua_pop(L, 1);
    }
}

Context* context(lua_State* L) {
    return *static_cast<Context**>(lua_getextraspace(L));
}

bool rowCall(lua_State* L, const char* fn, const int* arg) {
    const Tagged tagged(context(L));
    pushPart(L, fn);
    if (arg)
        lua_pushinteger(L, *arg);
    return call(L, arg ? 1 : 0, 0);
}

namespace {
std::string strField(lua_State* L, int t, const char* k) {
    lua_getfield(L, t, k);
    size_t n = 0;
    const char* s = lua_type(L, -1) == LUA_TSTRING || lua_type(L, -1) == LUA_TNUMBER ? lua_tolstring(L, -1, &n) : nullptr;
    std::string r = s ? std::string(s, n) : std::string();
    lua_pop(L, 1);
    return r;
}
bool boolField(lua_State* L, int t, const char* k) {
    lua_getfield(L, t, k);
    const bool b = lua_toboolean(L, -1);
    lua_pop(L, 1);
    return b;
}
int intField(lua_State* L, int t, const char* k, int def) {
    lua_getfield(L, t, k);
    const int v = lua_isnumber(L, -1) ? int(lua_tonumber(L, -1)) : def;
    lua_pop(L, 1);
    return v;
}
} // namespace

bool isRow(lua_State* L) {
    bool r = false;
    if (lua_getglobal(L, "nilka") == LUA_TTABLE) {
        r = lua_getfield(L, -1, "row") == LUA_TTABLE;
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
    return r;
}

namespace {
// nilka._row таблиці nilka на вершині стеку
bool readRow(lua_State* L, RowState& out) {
    bool ok = false;
    if (lua_getfield(L, -1, "_row") == LUA_TTABLE) {
        const int t = lua_gettop(L);
        out = RowState();
        out.icon = strField(L, t, "icon");
        out.name = strField(L, t, "name");
        out.value = strField(L, t, "value");
        out.visible = boolField(L, t, "visible");
        out.open = boolField(L, t, "open");
        out.admin = boolField(L, t, "admin");
        out.launch = strField(L, t, "launch");
        if (lua_getfield(L, t, "slider") == LUA_TTABLE) {
            const int s = lua_gettop(L);
            out.slider = true;
            out.min = intField(L, s, "min", 0);
            out.max = intField(L, s, "max", 100);
            out.step = intField(L, s, "step", 1);
            out.val = intField(L, s, "value", out.min);
            out.unit = strField(L, s, "unit");
        }
        lua_pop(L, 1);
        ok = true;
    }
    lua_pop(L, 1);
    return ok;
}

uint32_t periodOf(lua_Integer ms) {
    return uint32_t(ms < 50 ? 50 : ms > 3600000 ? 3600000 : ms);
}

// Комірка віджета у спільному стані: таблиця {nilka, полотно} у реєстрі
enum { SLOT_NILKA = 1, SLOT_CANVAS = 2 };

void pushSlot(lua_State* L, int slot, int field) {
    lua_rawgeti(L, LUA_REGISTRYINDEX, slot);
    lua_rawgeti(L, -1, field);
    lua_remove(L, -2);
}

// Полотно display у реєстрі одне — на час виклику там полотно цього віджета
class SlotCanvas {
public:
    SlotCanvas(lua_State* L, int slot) : L(L), slot(slot) {
        pushSlot(L, slot, SLOT_CANVAS);
        setCanvas(L);
    }
    ~SlotCanvas() {
        lua_rawgeti(L, LUA_REGISTRYINDEX, slot);
        takeCanvas(L);
        lua_rawseti(L, -2, SLOT_CANVAS); // елемент уже є — без виділення пам'яті
        lua_pop(L, 1);
    }
    SlotCanvas(const SlotCanvas&) = delete;
    SlotCanvas& operator=(const SlotCanvas&) = delete;

private:
    lua_State* L;
    int slot;
};

bool endCall(lua_State* L, bool ok) {
    Context* c = context(L);
    ok = ok && !c->exited && !c->killed;
    c->exited = false; // os.exit() віджета — лише його кінець, стан спільний
    return ok;
}
} // namespace

bool rowState(lua_State* L, RowState& out) {
    const Tagged tagged(context(L));
    const bool ok = lua_getglobal(L, "nilka") == LUA_TTABLE && readRow(L, out);
    lua_pop(L, 1);
    return ok;
}

bool sharedOpen(lua_State* L, const std::string& path, int& slot) {
    Context* c = context(L);
    c->script = path;
    c->cwd = nilka::fs::parent(path);
    const int top = lua_gettop(L);
    // Оточення віджета: свої nilka, config, _ і його глобальні; решта (модулі, require) — спільне з _G
    lua_newtable(L);
    const int env = lua_gettop(L);
    lua_createtable(L, 0, 1);
    lua_pushglobaltable(L);
    lua_setfield(L, -2, "__index");
    lua_setmetatable(L, env);
    lua_createtable(L, 0, 6);
    const int n = lua_gettop(L);
    lua_createtable(L, 0, 1);
    lua_getglobal(L, "nilka");
    lua_setfield(L, -2, "__index");
    lua_setmetatable(L, n);
    lua_pushinteger(L, 1);
    lua_setfield(L, n, "fps");
    lua_pushstring(L, langCode());
    lua_setfield(L, n, "lang");
    lua_pushvalue(L, n);
    lua_setfield(L, env, "nilka");
    {
        const std::map<std::string, std::string> tr = translations(path);
        if (!tr.empty()) { // інакше досить спільної _ (словник ОС)
            lua_createtable(L, 0, int(tr.size()));
            for (const auto& kv : tr) {
                lua_pushlstring(L, kv.second.data(), kv.second.size());
                lua_setfield(L, -2, kv.first.c_str());
            }
            lua_pushcclosure(L, l_tr, 1);
            lua_setfield(L, env, "_");
        }
    }
    lua_newtable(L);
    fillConfig(L, path);
    lua_setfield(L, env, "config");

    lua_createtable(L, 2, 0);
    lua_pushvalue(L, n);
    lua_rawseti(L, -2, SLOT_NILKA);
    lua_pushboolean(L, 0);
    lua_rawseti(L, -2, SLOT_CANVAS);
    slot = luaL_ref(L, LUA_REGISTRYINDEX);

    const std::string native = nilka::fs::native(path);
    bool ok = report(L, loadScript(L, native.c_str()));
    if (ok) {
        lua_pushvalue(L, env);
        lua_setupvalue(L, -2, 1); // _ENV
        const SlotCanvas canvas(L, slot);
        const int base = lua_gettop(L) - 1;
        ok = call(L, 0, 1);
        if (ok && lua_gettop(L) > base && lua_istable(L, -1)) // повернув таблицю — рядок
            lua_setfield(L, n, "row");
        lua_settop(L, base);
    }
    lua_settop(L, top);
    return endCall(L, ok);
}

void sharedClose(lua_State* L, int& slot) {
    if (slot <= 0) { // sharedOpen обірвався (std::bad_alloc) раніше за luaL_ref: комірки ще немає
        slot = -1;
        return;
    }
    pushSlot(L, slot, SLOT_CANVAS);
    closeCanvas(L); // одразу, не чекаючи збирача: кадр ховає цей віджет
    luaL_unref(L, LUA_REGISTRYINDEX, slot);
    slot = -1;
}

bool sharedIsRow(lua_State* L, int slot) {
    pushSlot(L, slot, SLOT_NILKA);
    const bool r = lua_getfield(L, -1, "row") == LUA_TTABLE;
    lua_pop(L, 2);
    return r;
}

bool sharedCall(lua_State* L, int slot, const std::string& path, const char* fn, const int* arg) {
    context(L)->script = path;
    const SlotCanvas canvas(L, slot);
    pushPart(L, fn);
    if (arg)
        lua_pushinteger(L, *arg);
    else
        lua_pushnil(L);
    pushSlot(L, slot, SLOT_NILKA);
    return endCall(L, call(L, 2, 0));
}

bool sharedTap(lua_State* L, int slot, const std::string& path, bool& has) {
    const bool ok = sharedCall(L, slot, path, "widget_tap");
    pushSlot(L, slot, SLOT_NILKA);
    has = boolField(L, lua_gettop(L), "_tapped");
    lua_pop(L, 1);
    return ok;
}

bool sharedFrame(lua_State* L, int slot, const std::string& path, bool first, uint32_t dtMs, uint32_t& periodMs, RowState& row) {
    context(L)->script = path;
    const SlotCanvas canvas(L, slot);
    pushPart(L, "widget_frame");
    lua_pushboolean(L, first);
    lua_pushnumber(L, dtMs / lua_Number(1000));
    pushSlot(L, slot, SLOT_NILKA);
    const int base = lua_gettop(L) - 4;
    bool ok = call(L, 3, 1);
    if (ok && lua_gettop(L) > base) {
        periodMs = periodOf(lua_tointeger(L, -1));
        pushSlot(L, slot, SLOT_NILKA);
        readRow(L, row);
    }
    lua_settop(L, base);
    return endCall(L, ok);
}

bool frame(lua_State* L, bool first, uint32_t dtMs, uint32_t& periodMs) {
    const Tagged tagged(context(L));
    pushPart(L, "widget_frame");
    lua_pushboolean(L, first);
    lua_pushnumber(L, dtMs / 1000.0);
    if (!call(L, 2, 1))
        return false;
    const lua_Integer ms = lua_tointeger(L, -1);
    periodMs = periodOf(ms);
    lua_pop(L, 1);
    return !context(L)->exited && !context(L)->killed;
}


// Модулі require читає напряму (шлях уже справжній): приховані теки (~/.ssh) і не .lua застосунку закриті — інакше
// вміст секрету видно в тексті синтаксичної помилки. Своя папка й /rom (/flash/.rom) — ні
bool privateModule(lua_State* L, const std::string& p) {
    if (!perm::restricted())
        return false;
    if (p.size() < 4 || p.compare(p.size() - 4, 4, ".lua") != 0)
        return true;
    size_t from = 0;
    for (const std::string& ok : {nilka::fs::native(nilka::fs::parent(context(L)->script)) + "/", std::string("/flash/.rom/")})
        if (p.compare(0, ok.size(), ok) == 0)
            from = std::max(from, ok.size() - 1);
    return p.find("/.", from) != std::string::npos;
}

int l_private(lua_State* L) {
    const char* p = luaL_checkstring(L, 1);
    const bool hidden = privateModule(L, p);
    lua_pushboolean(L, hidden);
    return 1;
}

// Закрити обходи перевірки прав (harden — останнім, коли io.open/loadfile уже обгорнуті):
// io.input/io.output з іменем файлу відкривали fopen напряму — тепер через обгорнутий io.open;
// load/loadfile/dofile/require — лише текст (байткод Lua 5.4 не перевіряється: зламаний байткод псує пам'ять);
// require шукає по package.path тим самим, але вантажить loadScript (шляхи там — справжні).

// io.input / io.output: upvalue 1 — io.open, 2 — оригінал, 3 — режим
int l_ioDefault(lua_State* L) {
    lua_settop(L, 1);
    if (lua_isstring(L, 1)) {
        lua_pushvalue(L, lua_upvalueindex(1));
        lua_pushvalue(L, 1);
        lua_pushvalue(L, lua_upvalueindex(3));
        lua_call(L, 2, 2);
        if (!lua_toboolean(L, -2))
            return lua_error(L); // як assert: саме повідомлення io.open
        lua_pop(L, 1);
        lua_replace(L, 1);
    }
    lua_pushvalue(L, lua_upvalueindex(2));
    lua_insert(L, 1);
    lua_call(L, 1, LUA_MULTRET);
    return lua_gettop(L);
}

// load(код, ім'я, _, env) / loadfile(файл, _, env): upvalue 1 — оригінал, 2 — місце режиму; env передається, лише коли він заданий
int l_loadText(lua_State* L) {
    const int mode = int(lua_tointeger(L, lua_upvalueindex(2))), n = lua_gettop(L);
    lua_settop(L, n > mode ? mode + 1 : mode);
    lua_pushliteral(L, "t");
    lua_replace(L, mode);
    lua_pushvalue(L, lua_upvalueindex(1));
    lua_insert(L, 1);
    lua_call(L, lua_gettop(L) - 1, LUA_MULTRET);
    return lua_gettop(L);
}

int dofileDone(lua_State* L, int, lua_KContext) {
    return lua_gettop(L) - 1;
}

int l_dofile(lua_State* L) {
    lua_settop(L, 1);
    lua_getglobal(L, "loadfile");
    lua_pushvalue(L, 1);
    lua_call(L, 1, 2);
    if (!lua_toboolean(L, -2))
        return lua_error(L);
    lua_pop(L, 1);
    lua_callk(L, 0, LUA_MULTRET, 0, dofileDone); // з продовженням, як у Lua: файл може робити coroutine.yield
    return dofileDone(L, LUA_OK, 0);
}

// package.searchers[2]
int l_searcher(lua_State* L) {
    lua_settop(L, 1);
    lua_getglobal(L, "package");
    lua_getfield(L, 2, "searchpath");
    lua_pushvalue(L, 1);
    lua_getfield(L, 2, "path");
    lua_call(L, 2, 2); // 3 — шлях, 4 — де шукали
    if (!lua_toboolean(L, 3)) {
        lua_settop(L, 4);
        return 1;
    }
    lua_pushcfunction(L, l_private);
    lua_pushvalue(L, 3);
    lua_call(L, 1, 1);
    if (lua_toboolean(L, -1)) {
        lua_pushfstring(L, "permission denied: %s", lua_tostring(L, 3));
        return 1;
    }
    lua_settop(L, 3);
    if (loadScript(L, lua_tostring(L, 3)) != LUA_OK)
        return luaL_error(L, "error loading module '%s' from file '%s':\n\t%s", lua_tostring(L, 1), lua_tostring(L, 3), lua_tostring(L, 4));
    lua_settop(L, 4);
    lua_pushvalue(L, 3);
    return 2;
}

void harden(lua_State* L) {
    lua_getglobal(L, "io");
    const int io = lua_gettop(L);
    for (const char* n : {"input", "output"}) {
        lua_getfield(L, io, "open");
        lua_getfield(L, io, n);
        lua_pushstring(L, n[0] == 'i' ? "r" : "w");
        lua_pushcclosure(L, l_ioDefault, 3);
        lua_setfield(L, io, n);
    }
    lua_getglobal(L, "load");
    lua_pushinteger(L, 3);
    lua_pushcclosure(L, l_loadText, 2);
    lua_setglobal(L, "load");
    lua_getglobal(L, "loadfile");
    lua_pushinteger(L, 2);
    lua_pushcclosure(L, l_loadText, 2);
    lua_setglobal(L, "loadfile");
    lua_register(L, "dofile", l_dofile);
    lua_getglobal(L, "package");
    lua_getfield(L, -1, "searchers");
    lua_pushcfunction(L, l_searcher);
    lua_rawseti(L, -2, 2);
    for (int i : {4, 3}) { // C-модулі не вантажимо
        lua_pushnil(L);
        lua_rawseti(L, -2, i);
    }
    lua_pop(L, 1);
    lua_pushnil(L);
    lua_setfield(L, -2, "loadlib");
    lua_settop(L, io - 1);
}

void needScreen(lua_State* L, const char* fn) {
    const Context* ctx = context(L);
    if (!ctx || !ctx->screen)
        luaL_error(L, "%s: graphical app — start it from the screen", fn);
}

// Бібліотеки, модулі й прелюдія — у pcall (open): бракує пам'яті — помилка, а не abort
int setup(lua_State* L) {
    Context* ctx = context(L);
    luaL_openlibs(L);
    // debug знімав будь-яку обгортку (getupvalue/setupvalue): rootOnly, перевірку шляхів io.open...
    lua_pushnil(L);
    lua_setglobal(L, "debug");
    luaL_getsubtable(L, LUA_REGISTRYINDEX, LUA_LOADED_TABLE);
    lua_pushnil(L);
    lua_setfield(L, -2, "debug");
    lua_pop(L, 1);

    lua_register(L, "print", l_print);
    lua_getglobal(L, "os");
    lua_pushcfunction(L, l_exit);
    lua_setfield(L, -2, "exit");
    lua_pushcfunction(L, l_execNext);
    lua_setfield(L, -2, "exec");
    lua_pushcfunction(L, l_tmpname);
    lua_setfield(L, -2, "tmpname");
    lua_pushcfunction(L, l_getenv);
    lua_setfield(L, -2, "getenv");
    lua_newtable(L); // _ без перекладів, поки не запущено файл
    setTr(L);
    lua_pop(L, 1);
    lua_getglobal(L, "io");
    lua_pushcfunction(L, l_write);
    lua_setfield(L, -2, "write");
    lua_pop(L, 1);

    wrap(L, "io", "open", 1, IO_OPEN);
    wrap(L, "io", "lines", 1, READ_RAISE);
    wrapVirtual(L, "open", l_ioOpen);
    wrapVirtual(L, "lines", l_ioLines);
    wrap(L, nullptr, "dofile", 1, READ_RAISE);
    wrap(L, nullptr, "loadfile", 1, READ);
    wrap(L, "os", "remove", 1, WRITE);
    wrap(L, "os", "rename", 3, WRITE);
    setPackagePath(L);

    openTermIo(L);
    openProcIo(L);
    openPrelude(L);
    if (ctx->gui)
        ctx->screen = true;
    if (lua_getglobal(L, "nilka") == LUA_TTABLE) {
        lua_pushboolean(L, ctx->gui);
        lua_setfield(L, -2, "gui");
        lua_pushboolean(L, ctx->screen);
        lua_setfield(L, -2, "screen");
    }
    lua_pop(L, 1);
    openService(L); // modules.cpp: service.list/stopping/set_status/start/stop/...
    openKeira(L); // після прелюдії: lilka = nilka
    openPerm(L);
    harden(L);
    openLazy(L); // ui, fs, net, display...
    // Покоління замість поступового: той чекав, доки пам'ять стану подвоїться. Knob, 12000 дрібних таблиць при 44 КБ живих: пік
    // 93 -> 56 КБ, 1620 -> 1488 мс. Перехід — повне прибирання: ще -9 КБ сміття від самого створення стану
    lua_gc(L, LUA_GCGEN, 0, 0);
    return 0;
}

lua_State* open(Context* ctx) {
    Pool* pool = new Pool;
    if (NILKA_LITE && !ctx->service.empty())
        pool->keep = 24 * 1024;
    lua_State* L = lua_newstate(Pool::alloc, pool);
    if (!L) {
        delete pool;
        return nullptr;
    }
    *static_cast<Context**>(lua_getextraspace(L)) = ctx;
    // Помилка поза lua_pcall (аргументи, імена — до запуску скрипта) — без цього abort(). Пам'ять скінчилась — звичайний
    // виняток: його ловить той, хто запускав (os::survive), а стан Lua ще можна закрити
    lua_atpanic(L, [](lua_State* l) -> int {
        const char* m = lua_tostring(l, -1);
        if (m && strstr(m, "not enough memory"))
            throw std::bad_alloc();
        return 0;
    });
    ctx->lastYield = nilka::os::millis();
    if (ctx->env.empty())
        ctx->env = shell::Shell::defaultEnv();
    lua_pushcfunction(L, setup);
    if (lua_pcall(L, 0, 0, 0) != LUA_OK) {
        nilka::os::log("[lua] %s\n", lua_tostring(L, -1));
        lua_close(L);
        delete pool;
        return nullptr;
    }
    ctx->pid = procs::add("lua", ctx->wallpaper ? "lua (wallpaper)" : "lua", [ctx] {
        ctx->killed = true;
    });
    watch(L);
    return L;
}

void close(lua_State* L) {
    if (L) {
        unwatch(L); // до lua_close: таск "lua watch" більше не чіпає цей стан
        Context* ctx = context(L);
        {
            const Tagged t(ctx);
            if (ctx)
                ctx->closing = true;
            void* pool = nullptr;
            lua_getallocf(L, &pool);
            lua_close(L); // __gc — теж код скрипта
            delete static_cast<Pool*>(pool);
        }
        if (ctx && ctx->tag) {
            perm::end(ctx->tag);
            ctx->tag = 0;
        }
        if (ctx && ctx->pid) {
            procs::remove(ctx->pid);
            ctx->pid = 0;
        }
        if (ctx && ctx->keepAwake)
            ctx->keepAwake->on = false;
        if (ctx)
            stopSound(ctx);
        nilka::http::closeIdle(); // звільнити TLS збереженого з'єднання
    }
}

std::string resolve(lua_State* L, const char* path) {
    std::string p = resolveOnly(L, path);
    permitPath(L, p);
    return p;
}

std::string resolveOnly(lua_State* L, const char* path) {
    std::string p = shell::resolvePath(context(L)->cwd, path ? path : "");
    auto under = [&p](const char* root) {
        const size_t n = strlen(root);
        return p.compare(0, n, root) == 0 && (p.size() == n || p[n] == '/');
    };
    if (p == "/")
        return p;
    // Корені пристрою (/home, /sd, /flash, /etc, /tmp, bind-цілі в корені) — як є; решта — від кореня SD (Keira)
    for (const std::string& r : nilka::fs::roots())
        if (under(r.c_str()))
            return p;
    return "/sd" + p;
}

bool aborted(lua_State* L) {
    Context* c = context(L);
    return c->killed || (c->aborted && c->aborted());
}

void sleep(lua_State* L, uint32_t ms) {
    const uint32_t start = nilka::os::millis();
    bool stop = false;
    Context* c = context(L);
    while (!(stop = aborted(L))) {
        const uint32_t done = nilka::os::millis() - start;
        if (done >= ms || (c->stopRequested && c->stopRequested())) // сервіс зупиняють — прокинутись
            break;
        nilka::os::sleepMs(ms - done > 20 ? 20 : ms - done);
    }
    c->lastYield = nilka::os::millis();
    if (stop && !c->abortThrown)
        c->abortThrown = c->lastYield | 1;
    if (stop)
        luaL_error(L, "interrupted");
}

void setConfig(lua_State* L, const std::string& script) {
    if (lua_getglobal(L, "config") != LUA_TTABLE) {
        lua_pop(L, 1);
        lua_newtable(L);
        lua_pushvalue(L, -1);
        lua_setglobal(L, "config");
    }
    fillConfig(L, script);
    lua_pop(L, 1);
}

void fillConfig(lua_State* L, const std::string& script) {
    Manifest m;
    readManifest(script, m);
    const ConfigValues v = loadConfig(m);
    for (const ConfigField& f : m.config) {
        const std::string& val = v.at(f.key);
        if (f.type == "bool") {
            lua_pushboolean(L, val == "true");
        } else if (f.type == "number") {
            if (lua_stringtonumber(L, val.c_str()) == 0)
                lua_pushinteger(L, 0);
        } else if (f.type == "color") {
            lua_pushinteger(L, lua_Integer(strtoul(val.c_str() + 1, nullptr, 16)));
        } else {
            lua_pushlstring(L, val.data(), val.size());
        }
        lua_setfield(L, -2, f.key.c_str());
    }
}

void pushOwned(lua_State* L, std::string& s) {
    lua_pushcfunction(L, [](lua_State* L) {
        const auto& s = *static_cast<const std::string*>(lua_touserdata(L, 1));
        lua_pushlstring(L, s.data(), s.size());
        return 1;
    });
    lua_pushlightuserdata(L, &s);
    const int r = lua_pcall(L, 1, 1, 0);
    std::string().swap(s);
    if (r != LUA_OK)
        lua_error(L);
}

bool runFile(lua_State* L, const std::string& path, const std::vector<std::string>& args) {
    if (context(L)->pid) {
        std::string cmd = path;
        for (const std::string& a : args)
            cmd += " " + a;
        procs::rename(context(L)->pid, cmd);
    }
    identify(L, path, args);
    const Tagged tagged(context(L));
    // arg = {[0] = path, ...}
    lua_createtable(L, int(args.size()), 1);
    lua_pushlstring(L, path.data(), path.size());
    lua_rawseti(L, -2, 0);
    for (size_t i = 0; i < args.size(); i++) {
        lua_pushlstring(L, args[i].data(), args[i].size());
        lua_rawseti(L, -2, lua_Integer(i + 1));
    }
    lua_setglobal(L, "arg");

    // service.name — ім'я сервісу (svc) або файлу без розширення
    {
        std::string name = context(L)->service.empty() ? nilka::fs::basename(path) : context(L)->service;
        const size_t dot = name.rfind('.');
        if (context(L)->service.empty() && dot != std::string::npos && dot > 0)
            name.resize(dot);
        if (lua_getglobal(L, "service") == LUA_TTABLE) {
            lua_pushlstring(L, name.data(), name.size());
            lua_setfield(L, -2, "name");
        }
        lua_pop(L, 1);
    }
    setPackagePath(L, nilka::fs::parent(path)); // модулі поруч зі скриптом — хоч би звідки запускали
    {
        // Переклади: lang/<мова>.lua поруч зі скриптом -> _(); nilka.lang — "en" / "uk"
        std::map<std::string, std::string>* tr = new std::map<std::string, std::string>(translations(path));
        lua_createtable(L, 0, int(tr->size()));
        for (const auto& kv : *tr) {
            lua_pushlstring(L, kv.second.data(), kv.second.size());
            lua_setfield(L, -2, kv.first.c_str());
        }
        delete tr;
        setTr(L);
        if (lua_getglobal(L, "nilka") == LUA_TTABLE) {
            lua_pushstring(L, langCode());
            lua_setfield(L, -2, "lang");
        }
        lua_pop(L, 1);
    }
    // config — значення з @config маніфесту (ui.config() — змінити)
    context(L)->script = path;
    setConfig(L, path);

    // Стан: appdata/<шлях скрипта без розширення>/state — переживає перезапис flash
    context(L)->statePath = dataPath(path, ".state");
    {
        nilka::fs::Entry e;
        lua_pushcfunction(L, l_loadState);
        lua_pushboolean(L, nilka::fs::stat(context(L)->statePath, e) && !e.dir);
        call(L, 1, 0);
    }

    const std::string native = nilka::fs::native(path);
    const int top = lua_gettop(L);
    bool ok = report(L, loadScript(L, native.c_str()));
    bool row = false;
    // Без цього стек Lua має лише 20 вільних комірок: `md5sum *` на 150 файлів писав за його межі
    if (ok && !lua_checkstack(L, int(args.size()) + LUA_MINSTACK)) {
        lua_settop(L, top);
        lua_pushliteral(L, "too many arguments");
        ok = report(L, LUA_ERRRUN);
    }
    if (ok) {
        for (auto& a : args)
            lua_pushlstring(L, a.data(), a.size());
        ok = call(L, int(args.size()), 1);
        // os.exit() — теж ok, але без результату на стеку: дивитись лише те, що вище top
        if (ok && lua_gettop(L) > top && lua_istable(L, -1)) { // повернув таблицю — віджет-рядок (nilka.row)
            if (lua_getglobal(L, "nilka") == LUA_TTABLE) {
                lua_pushvalue(L, -2);
                lua_setfield(L, -2, "row");
                row = true;
            }
            lua_pop(L, 1);
        }
        if (lua_gettop(L) > top)
            lua_settop(L, top);
    }
    Context* c = context(L);
    if (c->widget)
        return ok && !c->exited && !c->killed; // віджет: кадри — frame() з хоста статусбару, state не зберігається
    if (ok && row && !c->exited && !c->killed)
        ok = callPrelude(L, "row_open");
    if (ok && !c->exited && !c->killed)
        ok = !needsLoop(L) || callPrelude(L, "loop"); // nilka.init / update / draw, якщо скрипт їх визначив

    // Зберегти state навіть після помилки чи переривання — без хука, щоб його не перервало
    c->hookOff = true;
    lua_sethook(L, nullptr, 0, 0);
    if (hasState(L))
        callPrelude(L, "save_state");
    c->hookOff = false;
    return ok || c->killed; // закриття полотна (Back) — звичайний вихід
}

bool runString(lua_State* L, const std::string& code, const char* chunkName) {
    const Tagged tagged(context(L));
    if (!report(L, luaL_loadbufferx(L, code.data(), code.size(), chunkName, "t")))
        return false;
    return call(L, 0, 0);
}

void replLine(lua_State* L, const std::string& line) {
    const std::string ret = "return " + line;
    if (luaL_loadbufferx(L, ret.data(), ret.size(), "=stdin", "t") != LUA_OK) {
        lua_pop(L, 1);
        if (!report(L, luaL_loadbufferx(L, line.data(), line.size(), "=stdin", "t")))
            return;
    }
    const int base = lua_gettop(L) - 1;
    if (!call(L, 0, LUA_MULTRET))
        return;
    const int n = lua_gettop(L) - base;
    if (n > 0) {
        // print(результати...)
        lua_pushcfunction(L, l_print);
        lua_insert(L, base + 1);
        call(L, n, 0);
    }
    lua_settop(L, base);
}

} // namespace luart
