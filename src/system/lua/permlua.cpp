// Дозволи застосунків у Lua (стан і сховище — system/perm):
//   nilka.permission(name) -> "granted" | "denied" | "ask"     стан, без питання
//   nilka.request(name) -> bool                                спитати, якщо ще не відповіли
//   perm.* — перегляд і зміна (команда perm, Параметри -> Застосунки -> Дозволи). Змінити може лише сам користувач:
//     скрипту з міткою застосунку perm.set / perm.forget відмовляють.
// Функції, що вимагають дозволу (net.*, mic.*, ext.*...), загорнуті тут: перше звернення питає; відмова —
// nil, "permission denied: net" без помилки. Обгортка — C-замикання, оригінал зі скрипта не дістати.
#include <string.h>

#include <lua.hpp>
#include <nilka.h>

#include <atomic>
#include <initializer_list>
#include <memory>
#include <string>

#include "runtime.h"
#include "system/i18n.h"
#include "system/notify.h"
#include "system/perm.h"
#include "system/procs.h"
#include "system/ui.h"
#include "system/users.h"
#if NILKA_HAS_DISPLAY
#include "system/appmanager.h"
#include "system/dialogs/ask.h"
#endif

namespace luart {

namespace {

#ifdef _MSC_VER
#define NOINLINE __declspec(noinline)
#else
#define NOINLINE __attribute__((noinline))
#endif

#if NILKA_HAS_DISPLAY
struct Reply {
    std::atomic<bool> closed{false}, done{false};
    bool yes = false, checked = false;
    ui::App* app = nullptr;
};
#endif

// Рядок з термінала; false — ^C / розрив
bool readLine(Context* c, shell::Output* out, const std::string& prompt, std::string& line) {
    out->print(prompt);
    for (;;) {
        const int k = c->readByte(200);
        if (k == -2 || k == 3 || (c->aborted && c->aborted()) || c->killed) {
            out->print("\n");
            return false;
        }
        if (k < 0)
            continue;
        if (k == '\r' || k == '\n')
            break;
        if (k == 8 || k == 127) {
            if (line.empty())
                continue;
            while (line.size() > 1 && (uint8_t(line.back()) & 0xC0) == 0x80) // UTF-8 — цілий символ
                line.pop_back();
            line.pop_back();
            out->print("\b \b");
        } else if (k >= 32) {
            line += char(k);
            const char ch = char(k);
            out->write(&ch, 1);
        }
    }
    out->print("\n");
    return true;
}

bool readAnswer(Context* c, shell::Output* out, const std::string& prompt, bool& yes) {
    std::string line;
    if (!readLine(c, out, prompt + " [y/N] ", line))
        return false;
    yes = line == "y" || line == "Y" || line == "yes" || line == "т" || line == "так" || line == "Т" || line == "Так";
    return true;
}

std::string wants(int tag, const std::string& what, const std::string& reason) {
    std::string s = perm::title(tag) + " " + ui::tr("wants access") + ": " + what;
    if (!reason.empty())
        s += "\n" + reason;
    return s;
}

} // namespace

// Питання на екрані від системи: check — підпис перемикача ("" — без нього). false — перервали
bool askOnScreen(lua_State* L, const std::string& title, const std::string& text, const std::string& check, bool& yes, bool& checked) {
    yes = checked = false;
#if NILKA_HAS_DISPLAY
    auto r = std::make_shared<Reply>();
    ui::App* app = ui::makeSystemAsk(title, text, check, [r](bool y, bool c) {
        r->yes = y;
        r->checked = c;
    });
    r->app = app;
    app->setKeepAwake(context(L)->keepAwake);
    {
        ui::Lock lock;
        app->setOnClose([r] {
            r->closed = true;
            ui::post([r] { r->done = true; }); // відповідь — попереднім ui::post
        });
        ui::AppManager::open(app);
    }
    while (!r->done) {
        if (aborted(L)) {
            ui::Lock lock;
            ui::post([r] {
                if (!r->closed)
                    r->app->close();
            });
            return false;
        }
        nilka::os::sleepMs(20);
    }
    yes = r->yes;
    checked = r->checked;
    context(L)->lastYield = nilka::os::millis();
    return true;
#else
    (void)L;
    (void)title;
    (void)text;
    (void)check;
    return false;
#endif
}

NOINLINE bool permit(lua_State* L, const char* name) {
    if (!perm::restricted())
        return true;
    const int tag = nilka::os::appTag();
    const perm::Answer st = perm::state(tag, name);
    if (st != perm::Answer::Ask) {
        if (st == perm::Answer::Deny && !perm::declared(tag, name) && perm::firstNotice(tag, name))
            nilka::os::log("[perm] %s: '%s' is not declared (-- @permission %s)\n", perm::id(tag).c_str(), name, name);
        return st == perm::Answer::Allow;
    }
    Context* c = context(L);
    perm::Kind k;
    if (!perm::kind(name, &k)) // дозвіл невстановленого пакета
        return false;
    const std::string what = k.title, reason = perm::reason(tag, name);
    bool yes = false, remember = false;
    if (perm::canAskOnScreen(tag)) {
        if (askOnScreen(L, perm::title(tag), std::string(ui::tr("wants access")) + ": " + what + (reason.empty() ? "" : "\n" + reason) +
                            (perm::id(tag)[0] == '/' ? "\n" + perm::id(tag) : ""), ui::tr("Remember"), yes, remember))
            perm::answer(tag, name, yes, remember);
        return yes;
    }
    if (c->readByte && !c->pipeIn && c->service.empty()) {
        shell::Output* out = c->err ? c->err : c->out;
        if (!out)
            return false;
        out->print("\n" + wants(tag, what, reason) + "\n");
        if (!readAnswer(c, out, ui::tr("Allow?"), yes) || !readAnswer(c, out, ui::tr("Remember?"), remember))
            return false;
        perm::answer(tag, name, yes, remember);
        return yes;
    }
    // Сервіс, віджет, cron, конвеєр: спитати нікого — раз за запуск повідомити, де дозволити
    if (perm::firstNotice(tag, name)) {
        nilka::os::log("[perm] %s: no permission '%s' (perm allow %s %s)\n", perm::title(tag).c_str(), name,
                       perm::displayId(perm::id(tag)).c_str(), name);
        ui::notify(perm::title(tag) + ": " + ui::tr("no permission") + " — " + what + "\n" + ui::tr("Settings / Apps / Permissions"), 6000);
    }
    return false;
}

// Для текстового ui.pick_file (tui.cpp). Рядок читає ядро, а не скрипт: інакше застосунок «вибрав» би файл сам,
// підмінивши term.readline чи string.gsub
NOINLINE bool typedPath(lua_State* L, const std::string& prompt, const std::string& dir, std::string& path) {
    Context* c = context(L);
    shell::Output* out = c->err ? c->err : c->out;
    if (!c->readByte || !out)
        return false;
    std::string line;
    if (!readLine(c, out, prompt, line))
        return false;
    while (!line.empty() && line.back() == ' ')
        line.pop_back();
    if (line.empty())
        return false;
    path = resolveOnly(L, (line[0] == '/' || dir.empty() ? line : nilka::fs::join(dir, line)).c_str());
    if (!c->pipeIn) {
        nilka::fs::Entry e;
        const int tag = nilka::os::appTag();
        const nilka::os::NoAppTag sys;
        perm::grant(tag, path, nilka::fs::stat(path, e) && e.dir);
    }
    return true;
}

int readPath(lua_State* L) {
    const char* prompt = luaL_checkstring(L, 1);
    const char* dir = luaL_optstring(L, 2, "");
    bool ok;
    {
        std::string p;
        ok = typedPath(L, prompt, dir, p);
        lua_pushlstring(L, p.data(), p.size());
    }
    if (!ok)
        lua_pushnil(L);
    return 1;
}

NOINLINE bool permitPath(lua_State* L, const std::string& path) {
    return !perm::wantsFiles(path) || permit(L, "files");
}

namespace {

enum OnDeny { NIL = 0, TABLE = 1, FALSE_ = 2, EXEC = 3 }; // що повернути без дозволу

// upvalue: 1 — оригінал, 2 — дозвіл, 3 — OnDeny
int l_permitted(lua_State* L) {
    const char* name = lua_tostring(L, lua_upvalueindex(2));
    if (!lentUart(L, lua_tocfunction(L, lua_upvalueindex(1))) && !permit(L, name)) {
        if (aborted(L))
            return luaL_error(L, "interrupted");
        switch (lua_tointeger(L, lua_upvalueindex(3))) {
        case TABLE: lua_newtable(L); break;
        case FALSE_: lua_pushboolean(L, 0); break;
        default: lua_pushnil(L); break;
        }
        lua_pushfstring(L, "permission denied: %s", name);
        if (lua_tointeger(L, lua_upvalueindex(3)) != EXEC)
            return 2;
        lua_pushinteger(L, 126);
        return 3;
    }
    lua_pushvalue(L, lua_upvalueindex(1));
    lua_insert(L, 1);
    lua_call(L, lua_gettop(L) - 1, LUA_MULTRET);
    return lua_gettop(L);
}

struct Guard {
    const char* name; // дозвіл
    const char* table;
    OnDeny deny;
    const char* fns[24];
};
// http.execute / request — у comm.cpp (відмова — таблиця з error, як інші помилки запиту)
const Guard GUARDS[] = {
    {"net", "net", NIL, {"connect", "listen", "accept", "send", "receive", "resolve", "ping", "trace"}},
    {"net", "mqtt", NIL, {"connect", "subscribe", "unsubscribe", "publish", "receive"}},
    {"wifi", "wifi", NIL, {"scan", "scan_start"}},
    {"wifi", "wifi", FALSE_, {"scan_result"}}, // nil там — «ще шукає»
    {"mic", "mic", NIL, {"open", "record"}},
    {"ble", "ble", NIL, {"observe", "clear", "advertise"}},
    {"ble", "ble", TABLE, {"adverts"}},
    {"ble", "blekeyboard", NIL, {"start", "stop", "forget", "type", "key", "send", "media"}},
    {"pins", "usbkeyboard", NIL, {"type", "key", "send", "media"}},
    {"pins", "serial", NIL, {"begin", "available", "read", "peek", "write", "print", "println"}},
    {"pins", "ext", NIL, {"mode", "write", "read", "pwm", "adc", "watch", "stream", "event", "i2c_begin", "i2c_scan", "i2c",
                          "spi_begin", "spi", "spi_run", "pulse_send", "pulse_capture", "uart_begin", "uart_write",
                          "uart_available", "uart_read", "shutdown"}},
    {"shell", "os", EXEC, {"execute"}},
    {"shell", "io", NIL, {"popen"}},
};

const char* checkName(lua_State* L, int i) {
    const char* n = luaL_checkstring(L, i);
    if (!perm::wellFormed(n)) // невідомий — дозвіл пакета, якого немає: відмова, не помилка
        luaL_error(L, "bad permission name '%s'", n);
    return n;
}

int n_permission(lua_State* L) {
    const char* n = checkName(L, 1);
    const perm::Answer a = !perm::kind(n) ? perm::Answer::Deny : perm::restricted() ? perm::state(nilka::os::appTag(), n) : perm::Answer::Allow;
    lua_pushstring(L, a == perm::Answer::Allow ? "granted" : a == perm::Answer::Deny ? "denied" : "ask");
    return 1;
}

int n_request(lua_State* L) {
    const char* n = checkName(L, 1);
    const bool ok = perm::kind(n) && permit(L, n);
    if (!ok && aborted(L))
        return luaL_error(L, "interrupted");
    lua_pushboolean(L, ok);
    return 1;
}

// ---------------------------------------------------------------- perm.*

void setStr(lua_State* L, const char* k, const std::string& v) {
    lua_pushlstring(L, v.data(), v.size());
    lua_setfield(L, -2, k);
}

NOINLINE void pushApp(lua_State* L, const perm::App& a) {
    lua_createtable(L, 0, 6);
    setStr(L, "id", a.id);
    setStr(L, "name", perm::displayId(a.id));
    setStr(L, "title", a.title);
    setStr(L, "script", a.script);
    lua_pushboolean(L, !a.pids.empty());
    lua_setfield(L, -2, "running");
    lua_createtable(L, int(a.items.size()), 0);
    for (size_t i = 0; i < a.items.size(); i++) {
        lua_createtable(L, 0, 4);
        setStr(L, "name", a.items[i].name);
        setStr(L, "reason", a.items[i].reason);
        setStr(L, "answer", perm::answerName(a.items[i].answer));
        lua_pushboolean(L, a.items[i].declared);
        lua_setfield(L, -2, "declared");
        lua_rawseti(L, -2, lua_Integer(i + 1));
    }
    lua_setfield(L, -2, "items");
}

NOINLINE bool mayView(const char* user) {
    return users::isRoot() || users::currentName() == user;
}

const char* userArg(lua_State* L, int i) {
    if (lua_isnoneornil(L, i)) {
        lua_pushstring(L, users::currentName().c_str());
        lua_replace(L, i);
    }
    const char* u = luaL_checkstring(L, i);
    if (perm::restricted() || !mayView(u))
        luaL_error(L, "perm: permission denied");
    return u;
}

// perm.list([user]) -> {{id, name, title, script, running, items = {{name, reason, answer, declared}, ...}}, ...}
int p_list(lua_State* L) {
    lua_settop(L, 1);
    const char* u = userArg(L, 1);
    {
        const std::vector<perm::App> v = perm::list(u);
        lua_createtable(L, int(v.size()), 0);
        for (size_t i = 0; i < v.size(); i++) {
            pushApp(L, v[i]);
            lua_rawseti(L, -2, lua_Integer(i + 1));
        }
    }
    return 1;
}

// perm.get(id | назва пакета | шлях [, user]) -> те саме для одного | nil
int p_get(lua_State* L) {
    lua_settop(L, 2);
    const char* what = luaL_checkstring(L, 1);
    const char* u = userArg(L, 2);
    {
        perm::App a;
        if (perm::find(u, what, a))
            pushApp(L, a);
        else
            lua_pushnil(L);
    }
    return 1;
}

int result(lua_State* L, bool ok, const char* err) {
    lua_pushboolean(L, ok);
    if (ok)
        return 1;
    lua_pushstring(L, err);
    return 2;
}

// perm.set(id, name, "allow" | "deny" | "ask" [, user]) -> bool, помилка
int p_set(lua_State* L) {
    lua_settop(L, 4);
    const char* id = luaL_checkstring(L, 1);
    const char* name = luaL_checkstring(L, 2);
    static const char* const A[] = {"ask", "allow", "deny", nullptr};
    const int a = luaL_checkoption(L, 3, nullptr, A);
    const char* u = userArg(L, 4);
    char err[96];
    bool ok;
    {
        std::string e;
        ok = perm::set(u, id, name, perm::Answer(a), &e);
        snprintf(err, sizeof(err), "%s", e.c_str());
    }
    return result(L, ok, err);
}

// perm.forget(id [, user]) — прибрати всі відповіді
int p_forget(lua_State* L) {
    lua_settop(L, 2);
    const char* id = luaL_checkstring(L, 1);
    const char* u = userArg(L, 2);
    char err[96];
    bool ok;
    {
        std::string e;
        ok = perm::forget(u, id, &e);
        snprintf(err, sizeof(err), "%s", e.c_str());
    }
    return result(L, ok, err);
}

// perm.trust(dir, on [, user]) -> bool, помилка: папка для розробки
int p_trust(lua_State* L) {
    lua_settop(L, 3);
    const char* dir = luaL_checkstring(L, 1);
    const bool on = lua_toboolean(L, 2);
    const char* u = userArg(L, 3);
    char err[96];
    bool ok;
    {
        std::string e;
        ok = perm::trustDir(u, dir, on, &e);
        snprintf(err, sizeof(err), "%s", e.c_str());
    }
    return result(L, ok, err);
}

// perm.trusted([user]) -> {dir, ...}
int p_trusted(lua_State* L) {
    lua_settop(L, 1);
    const char* u = userArg(L, 1);
    {
        const std::vector<std::string> v = perm::trustedDirs(u);
        lua_createtable(L, int(v.size()), 0);
        for (size_t i = 0; i < v.size(); i++) {
            lua_pushstring(L, v[i].c_str());
            lua_rawseti(L, -2, lua_Integer(i + 1));
        }
    }
    return 1;
}

// perm.stop(id) — закрити застосунок, що працює (забраний дозвіл діє й без цього — з наступного виклику)
int p_stop(lua_State* L) {
    lua_settop(L, 2);
    const char* id = luaL_checkstring(L, 1);
    const char* u = userArg(L, 2);
    {
        perm::App a;
        if (perm::find(u, id, a))
            for (int pid : a.pids)
                if (procs::mayKill(pid))
                    procs::kill(pid);
    }
    return 0;
}

// perm.kinds() -> {{name, title, icon}, ...}
int p_kinds(lua_State* L) {
    const std::vector<perm::Kind> v = perm::kinds();
    lua_createtable(L, int(v.size()), 0);
    for (size_t i = 0; i < v.size(); i++) {
        lua_createtable(L, 0, 4);
        setStr(L, "name", v[i].name);
        setStr(L, "title", v[i].title);
        setStr(L, "icon", v[i].icon);
        setStr(L, "package", v[i].package);
        lua_rawseti(L, -2, lua_Integer(i + 1));
    }
    return 1;
}

} // namespace

void guardModule(lua_State* L, const char* table) {
    for (const Guard& g : GUARDS) {
        if (strcmp(g.table, table) != 0)
            continue;
        if (lua_getglobal(L, table) == LUA_TTABLE)
            for (const char* f : g.fns) {
                if (!f)
                    break;
                if (lua_getfield(L, -1, f) != LUA_TFUNCTION) {
                    lua_pop(L, 1);
                    continue;
                }
                lua_pushstring(L, g.name);
                lua_pushinteger(L, g.deny);
                lua_pushcclosure(L, l_permitted, 3);
                lua_setfield(L, -2, f);
            }
        lua_pop(L, 1);
    }
}

static void openPermModule(lua_State* L) {
    static const luaL_Reg fns[] = {
        {"list", p_list}, {"get", p_get}, {"set", p_set}, {"forget", p_forget}, {"stop", p_stop}, {"kinds", p_kinds},
        {"trust", p_trust}, {"trusted", p_trusted}, {nullptr, nullptr},
    };
    luaL_newlib(L, fns);
    lua_setglobal(L, "perm");
}

void openPerm(lua_State* L) {
    if (lua_getglobal(L, "nilka") == LUA_TTABLE) {
        lua_pushcfunction(L, n_permission);
        lua_setfield(L, -2, "permission");
        lua_pushcfunction(L, n_request);
        lua_setfield(L, -2, "request");
    }
    lua_pop(L, 1);
    guardModule(L, "os"); // решта — коли модуль створюється (lazy.cpp)
    guardModule(L, "io");
}

extern const Module PERM_MODULES[];
const Module PERM_MODULES[] = {
    {"perm", openPermModule},
    {nullptr, nullptr},
};

} // namespace luart
