// Модулі nilka для Lua:
//   sys:  millis(), sleep(ms), version(), board(), info() -> {chip, cores, mhz, flash, psram, heap_free, heap_total, psram_free, mac},
//         reboot(), has(cap), capabilities() — що є на пристрої
//   fs:   list(dir) -> {{name, dir, size}, ...}, exists(p), is_dir(p), size(p), mkdir(p), remove(p), rename(a, b),
//         path(p) -> абсолютний шлях, cwd()
//   wifi: state() -> "off"|"disconnected"|"connecting"|"connected", ip(), ssid(), rssi(), status() -> таблиця
//   battery: level(), usb(), computer(), mv(), status(), available;  time: now(), synced(), sync(), zone(), set_zone(), zones()
//   ui:   alert(title, text), ask(title, text [, default_yes = true]) -> true | false | nil (Back), menu(title, {items} [, fn]) -> index | nil (з fn — не закривається, fn(i) на вибір), input(title [, default [, masked]]) -> text | nil
//         (блокують скрипт до відповіді користувача; Back — nil); notify(text [, ms]) — не блокує
//   statusbar: add(text [, "left"|"center"|"right"]) -> w; w:set(text); w:remove() (і сам — коли скрипт завершився)
// Помилки Lua — longjmp: C++-об'єкти живуть лише в блоках, що не кидають.
#include <mutex>
#include <ctype.h>
#include <string.h>

#include <algorithm>
#include <atomic>
#include <memory>

#include <lua.hpp>
#include <nilka.h>

#include "runtime.h"
#include "manifest.h"
#include "system/i18n.h"
#if NILKA_HAS_DISPLAY
#include "system/dialogs/ask.h"
#include "system/dialogs/colorpicker.h"
#include "system/dialogs/filepicker.h"
#include "system/appmanager.h"
#include "system/dialogs/textinput.h"
#include "system/dialogs/auth.h"
#include "system/dialogs/numberinput.h"
#include "apps/terminal/terminalapp.h"
#include "apps/textviewer/textviewer.h"
#include "system/menuapp.h"
#include "system/pkg/zip.h"
#include "system/statusbar.h"
#endif
#include "system/notify.h"
#include "system/perm.h"
#include "system/screenshot.h"
#include "system/ui.h"
#include "system/version.h"
#include "system/svc.h"
#include "system/caps.h"
#include "system/users.h"
#include "system/screen.h"
#include "services/network/network.h"
#include <lvgl.h>

namespace luart {

namespace {

namespace fs = nilka::fs;
namespace wifi = nilka::wifi;

void setField(lua_State* L, const char* k, lua_Integer v) {
    lua_pushinteger(L, v);
    lua_setfield(L, -2, k);
}

void setField(lua_State* L, const char* k, const char* v) {
    lua_pushstring(L, v);
    lua_setfield(L, -2, k);
}

// ---------------------------------------------------------------- sys

int sys_millis(lua_State* L) {
    lua_pushinteger(L, nilka::os::millis());
    return 1;
}

// sys.log(...) — у системний лог (Serial / консоль симулятора), одразу, без консолі застосунку; аргументи як у print
int sys_log(lua_State* L) {
    const int n = lua_gettop(L);
    luaL_Buffer b;
    luaL_buffinit(L, &b);
    luaL_addstring(&b, "[lua] ");
    for (int i = 1; i <= n; i++) {
        if (i > 1)
            luaL_addchar(&b, '\t');
        luaL_tolstring(L, i, nullptr);
        luaL_addvalue(&b);
    }
    luaL_addchar(&b, '\n');
    luaL_pushresult(&b);
    nilka::os::log("%s", lua_tostring(L, -1));
    return 0;
}

int sys_sleep(lua_State* L) {
    const lua_Integer ms = luaL_checkinteger(L, 1);
    sleep(L, ms > 0 ? uint32_t(ms) : 0);
    return 0;
}

int sys_version(lua_State* L) {
    lua_pushfstring(L, "%s %s", NILKA_OS_NAME, nilkaVersion());
    return 1;
}

int sys_board(lua_State* L) {
    lua_pushstring(L, NILKA_BOARD_NAME);
    return 1;
}

int sys_info(lua_State* L) {
    lua_createtable(L, 0, 8);
    {
        const nilka::sys::Info i = nilka::sys::info();
        setField(L, "board", i.board);
        setField(L, "chip", i.chip.c_str());
        setField(L, "cores", i.cores);
        setField(L, "mhz", i.cpuMhz);
        setField(L, "flash", lua_Integer(i.flash));
        setField(L, "psram", lua_Integer(i.psram));
        setField(L, "heap_free", lua_Integer(i.freeHeap));
        setField(L, "heap_total", lua_Integer(nilka::sys::totalHeap()));
        setField(L, "psram_free", lua_Integer(i.freePsram));
        setField(L, "mac", i.mac.c_str());
        setField(L, "os", NILKA_OS_NAME);
        setField(L, "version", nilkaVersion());
        setField(L, "compiler", nilkaCompiler());
        setField(L, "reset_reason", i.resetReason ? i.resetReason : "");
        {
            char lv[16];
            snprintf(lv, sizeof lv, "%d.%d.%d", LVGL_VERSION_MAJOR, LVGL_VERSION_MINOR, LVGL_VERSION_PATCH);
            setField(L, "lvgl", lv);
        }
        const ui::Screen& s = ui::screen();
        setField(L, "width", lua_Integer(s.w));
        setField(L, "height", lua_Integer(s.h));
        lua_pushboolean(L, s.round);
        lua_setfield(L, -2, "round");
        lua_pushboolean(L, nilka::fs::mounted(nilka::fs::SD));
        lua_setfield(L, -2, "sd");
    }
    return 1;
}

void pushHeap(lua_State* L, const nilka::sys::Heap& h) {
    lua_createtable(L, 0, 4);
    setField(L, "total", lua_Integer(h.total));
    setField(L, "free", lua_Integer(h.free));
    setField(L, "min", lua_Integer(h.minFree));
    setField(L, "block", lua_Integer(h.largest));
}

// sys.heap() -> {ram = {total, free, min, block}, psram = {...}}
int sys_heap(lua_State* L) {
    lua_createtable(L, 0, 2);
    pushHeap(L, nilka::sys::heapInternal());
    lua_setfield(L, -2, "ram");
    pushHeap(L, nilka::sys::heapPsram());
    lua_setfield(L, -2, "psram");
    return 1;
}

// sys.tasks() -> {{id, name, core (-1 — будь-яке), priority, stack, stack_free, psram, runtime}...}, total_runtime
// (лічильники — для CPU%: різниця runtime / різниця total; порожньо — немає даних, напр. симулятор)
int sys_tasks(lua_State* L) {
    auto* v = new (lua_newuserdatauv(L, sizeof(std::vector<nilka::sys::Task>), 0)) std::vector<nilka::sys::Task>();
    uint32_t total = 0;
    *v = nilka::sys::tasks(&total);
    lua_createtable(L, int(v->size()), 0);
    for (size_t k = 0; k < v->size(); k++) {
        const nilka::sys::Task& t = (*v)[k];
        lua_createtable(L, 0, 7);
        setField(L, "name", t.name.c_str());
        setField(L, "core", t.core);
        setField(L, "priority", t.priority);
        setField(L, "stack", lua_Integer(t.stack));
        setField(L, "stack_free", lua_Integer(t.stackFree));
        lua_pushboolean(L, t.psramStack);
        lua_setfield(L, -2, "psram");
        setField(L, "runtime", lua_Integer(t.runTime));
        setField(L, "id", lua_Integer(t.id));
        lua_rawseti(L, -2, lua_Integer(k + 1));
    }
    v->~vector();
    lua_remove(L, -2);
    lua_pushinteger(L, lua_Integer(total));
    return 2;
}

// sys.inputs() -> "touch, encoder" ...;  sys.audio() -> "i2s, buzzer, vibro" | "-"
int sys_inputs(lua_State* L) {
    const ui::Screen& s = ui::screen();
    luaL_Buffer b;
    luaL_buffinit(L, &b);
    bool first = true;
    auto add = [&](const char* n) {
        if (!first)
            luaL_addstring(&b, ", ");
        luaL_addstring(&b, n);
        first = false;
    };
    if (s.has(nilka::CapTouch))
        add("touch");
    if (s.has(nilka::CapEncoder))
        add("encoder");
    if (s.has(nilka::CapKeys))
        add("keys");
    luaL_pushresult(&b);
    return 1;
}

int sys_audio(lua_State* L) {
    char b[48];
    snprintf(b, sizeof b, "%s%s%s%s", nilka::audio::available() ? "i2s" : "-", nilka::mic::available() ? ", mic" : "",
             nilka::buzzer::hardware() ? ", buzzer" : "",
             nilka::vibro::available() ? ", vibro" : "");
    lua_pushstring(L, b);
    return 1;
}

// sys.syslog() -> текст системного журналу поточного запуску (як dmesg)
int sys_syslog(lua_State* L) {
    {
        const std::string s = nilka::syslog::read();
        lua_pushlstring(L, s.data(), s.size());
    }
    return 1;
}

// sys.screenshot([path]) -> шлях | nil, помилка
int sys_screenshot(lua_State* L) {
    std::string path = lua_isnoneornil(L, 1) ? std::string() : resolve(L, luaL_checkstring(L, 1));
    std::string err;
    const std::string p = ui::screenshot(path, &err);
    if (p.empty()) {
        lua_pushnil(L);
        lua_pushstring(L, err.c_str());
        return 2;
    }
    lua_pushstring(L, p.c_str());
    return 1;
}

// sys.env() -> таблиця змінних середовища (копія; читати одну — os.getenv)
int sys_env(lua_State* L) {
    Context* c = context(L);
    lua_createtable(L, 0, int(c->env.size()) + 1);
    for (const auto& kv : c->env) {
        lua_pushlstring(L, kv.second.data(), kv.second.size());
        lua_setfield(L, -2, kv.first.c_str());
    }
    lua_pushstring(L, c->cwd.c_str());
    lua_setfield(L, -2, "PWD");
    return 1;
}

int sys_reboot(lua_State*) {
    nilka::sys::reboot();
    return 0;
}

// ---------------------------------------------------------------- fs

// Шлях з аргументу -> рядок у стеку Lua (щоб не тримати std::string під час можливих помилок)
const char* argPath(lua_State* L, int i) {
    const char* p = luaL_checkstring(L, i);
    {
        const std::string r = resolve(L, p);
        lua_pushlstring(L, r.data(), r.size());
    }
    lua_replace(L, i);
    return lua_tostring(L, i);
}

// Те саме без питання про дозвіл files: сам шлях, а не вміст
const char* onlyPath(lua_State* L, int i) {
    const char* p = luaL_checkstring(L, i);
    {
        const std::string r = resolveOnly(L, p);
        lua_pushlstring(L, r.data(), r.size());
    }
    lua_replace(L, i);
    return lua_tostring(L, i);
}

void pushEntries(lua_State* L, const std::vector<fs::Entry>& v) {
    lua_createtable(L, int(v.size()), 0);
    for (size_t i = 0; i < v.size(); i++) {
        lua_createtable(L, 0, 3);
        setField(L, "name", v[i].name.c_str());
        lua_pushboolean(L, v[i].dir);
        lua_setfield(L, -2, "dir");
        setField(L, "size", lua_Integer(v[i].size));
        lua_rawseti(L, -2, lua_Integer(i + 1));
    }
}

int fs_list(lua_State* L) {
    const char* dir = argPath(L, 1);
    bool ok;
    {
        std::vector<fs::Entry> v;
        ok = fs::list(dir, v);
        pushEntries(L, v);
    }
    if (!ok) {
        lua_pop(L, 1);
        lua_pushnil(L);
        lua_pushfstring(L, perm::mayAccess(dir, false) ? "can't open %s" : "%s: Permission denied", dir);
        return 2;
    }
    return 1;
}

// Архіви .zip: каталог читається потоком, у пам'яті — лише потрібне (база пультів — 2000 файлів)
int zipFail(lua_State* L, const std::string& err) {
    lua_pushnil(L);
    lua_pushstring(L, err.c_str());
    return 2;
}

// fs.zip_list(zip [, folder]) -> {{name, dir, size}...} | nil, err
int fs_zip_list(lua_State* L) {
    const char* path = argPath(L, 1);
    const char* dir = luaL_optstring(L, 2, "");
    std::string err;
    {
        const std::string in = *dir ? std::string(dir) + "/" : "";
        std::vector<fs::Entry> v;
        zip::Reader z;
        const bool ok = z.open(path, &err, [&](const zip::Entry& e) {
            if (e.name.size() <= in.size() || e.name.compare(0, in.size(), in) != 0)
                return false;
            const size_t slash = e.name.find('/', in.size());
            fs::Entry x;
            x.dir = slash != std::string::npos;
            x.name = e.name.substr(in.size(), x.dir ? slash - in.size() : std::string::npos);
            x.size = x.dir ? 0 : e.size;
            // теку згадує кожен її файл; зазвичай вони поруч — шукаємо з кінця
            if (!x.dir || std::none_of(v.rbegin(), v.rend(), [&](const fs::Entry& o) { return o.dir && o.name == x.name; }))
                v.push_back(std::move(x));
            return false;
        });
        if (ok) {
            pushEntries(L, v);
            return 1;
        }
    }
    return zipFail(L, err);
}

// fs.unzip(zip, name, folder) -> скільки файлів | nil, err. name — файл чи тека в архіві, "" — усе; шлях з архіву зберігається
int fs_unzip(lua_State* L) {
    const char* path = argPath(L, 1);
    const char* name = luaL_checkstring(L, 2);
    const char* dst = argPath(L, 3);
    std::string err;
    lua_Integer n = 0;
    {
        const std::string want = name;
        zip::Reader z;
        bool ok = z.open(path, &err, [&](const zip::Entry& e) {
            return want.empty() || e.name == want || e.name.compare(0, want.size() + 1, want + "/") == 0;
        });
        fs::WriteBatch batch;
        for (const zip::Entry& e : z.entries()) {
            if (!ok)
                break;
            if (!zip::safeName(e.name))
                continue;
            ok = z.extract(e, std::string(dst) + "/" + e.name, &err);
            n += ok && !e.dir();
        }
        if (!batch.finish() && ok) {
            ok = false;
            err = "write error";
        }
        if (ok && !n)
            err = want + ": not in the archive";
        if (!ok)
            n = 0;
    }
    if (!n)
        return zipFail(L, err);
    lua_pushinteger(L, n);
    return 1;
}

int fs_exists(lua_State* L) {
    fs::Entry e;
    lua_pushboolean(L, fs::stat(argPath(L, 1), e));
    return 1;
}

int fs_isdir(lua_State* L) {
    fs::Entry e;
    lua_pushboolean(L, fs::stat(argPath(L, 1), e) && e.dir);
    return 1;
}

int fs_size(lua_State* L) {
    fs::Entry e;
    if (fs::stat(argPath(L, 1), e))
        lua_pushinteger(L, lua_Integer(e.size));
    else
        lua_pushnil(L);
    return 1;
}

// fs.info(path) -> {total, used, free} тому, на якому лежить path | nil (не змонтовано)
int fs_info(lua_State* L) {
    fs::Info inf;
    if (!fs::info(argPath(L, 1), inf)) {
        lua_pushnil(L);
        return 1;
    }
    lua_createtable(L, 0, 3);
    lua_pushnumber(L, lua_Number(inf.total)); // числа з рухомою комою: цілі Lua тут 32-бітні, а картки > 2 ГБ
    lua_setfield(L, -2, "total");
    lua_pushnumber(L, lua_Number(inf.used));
    lua_setfield(L, -2, "used");
    lua_pushnumber(L, lua_Number(inf.total > inf.used ? inf.total - inf.used : 0));
    lua_setfield(L, -2, "free");
    return 1;
}

// fs.home() -> куди вказує /home ("/sd/home"); fs.set_home(path) -> bool (лише /sd чи /flash; root)
int fs_home(lua_State* L) {
    {
        const std::string h = fs::home();
        lua_pushstring(L, h.c_str());
    }
    return 1;
}

int fs_set_home(lua_State* L) {
    lua_pushboolean(L, fs::setHome(argPath(L, 1)));
    return 1;
}

int fs_mkdir(lua_State* L) {
    const char* p = onlyPath(L, 1);
    if (perm::mkdirOwn(p)) { // тека на шляху до своєї ~/appdata/...
        lua_pushboolean(L, 1);
        return 1;
    }
    lua_pushboolean(L, fs::mkdir(argPath(L, 1)));
    return 1;
}

int fs_remove(lua_State* L) {
    lua_pushboolean(L, fs::remove(argPath(L, 1)));
    return 1;
}

// fs.remove_all(path) — файл або папка з усім вмістом
int fs_remove_all(lua_State* L) {
    lua_pushboolean(L, fs::removeAll(argPath(L, 1)));
    return 1;
}

int fs_rename(lua_State* L) {
    const char* a = argPath(L, 1);
    const char* b = argPath(L, 2);
    lua_pushboolean(L, fs::rename(a, b));
    return 1;
}

int fs_path(lua_State* L) {
    onlyPath(L, 1);
    lua_settop(L, 1);
    return 1;
}

int fs_cwd(lua_State* L) {
    lua_pushstring(L, context(L)->cwd.c_str());
    return 1;
}

// Скрипт, для якого папка даних: аргумент (шлях іншого скрипта) або поточний
const char* scriptArg(lua_State* L, int i) {
    if (!lua_isnoneornil(L, i))
        return onlyPath(L, i);
    const std::string& s = context(L)->script;
    if (s.empty())
        luaL_error(L, "no script (run from a file)");
    return s.c_str();
}

// fs.data_dir([script]) -> ~/appdata/<шлях скрипта>/data — папка для даних застосунку (створюється)
int fs_data_dir(lua_State* L) {
    const char* s = scriptArg(L, 1);
    char b[256];
    snprintf(b, sizeof(b), "%s", luart::dataDir(s).c_str());
    lua_pushstring(L, b);
    return 1;
}

// fs.cache_dir([script]) -> ~/appdata/<шлях скрипта>/cache — те, що можна завантажити знову; у резервну копію не йде
int fs_cache_dir(lua_State* L) {
    const char* s = scriptArg(L, 1);
    char b[256];
    snprintf(b, sizeof(b), "%s", luart::cacheDir(s).c_str());
    lua_pushstring(L, b);
    return 1;
}

// fs.app_dir([script]) -> ~/appdata/<шлях скрипта> (state, config, data/)
int fs_app_dir(lua_State* L) {
    const char* s = scriptArg(L, 1);
    char b[256];
    snprintf(b, sizeof(b), "%s", luart::appDir(s, false).c_str());
    lua_pushstring(L, b);
    return 1;
}

// fs.temp_path() -> "/tmp" (очищується при старті)
int fs_temp_path(lua_State* L) {
    lua_pushstring(L, fs::TMP);
    return 1;
}

// fs.random_name([ext]) -> "k3x9a0qz.ext" (лише ім'я, нічого не створює)
int fs_random_name(lua_State* L) {
    const char* ext = luaL_optstring(L, 1, "");
    char e[32];
    snprintf(e, sizeof(e), "%s%s", ext[0] && ext[0] != '.' ? "." : "", ext);
    char b[64];
    snprintf(b, sizeof(b), "%s", luart::randomName("", e).c_str());
    lua_pushstring(L, b);
    return 1;
}

// fs.temp_file([ext]) -> шлях нового порожнього файлу в /tmp
int fs_temp_file(lua_State* L) {
    const char* ext = luaL_optstring(L, 1, ".tmp");
    char e[32];
    snprintf(e, sizeof(e), "%s%s", ext[0] && ext[0] != '.' ? "." : "", ext);
    char b[96];
    bool ok = false;
    for (int i = 0; i < 4 && !ok; i++) {
        snprintf(b, sizeof(b), "%s/%s", fs::TMP, luart::randomName("tmp", e).c_str());
        fs::Entry st;
        if (fs::stat(b, st))
            continue;
        if (FILE* f = fs::open(b, "wb")) {
            fclose(f);
            ok = true;
        }
    }
    if (!ok) {
        lua_pushnil(L);
        lua_pushstring(L, "can't create a temp file");
        return 2;
    }
    lua_pushstring(L, b);
    return 1;
}

// fs.temp_dir() -> шлях нової порожньої папки в /tmp
int fs_temp_dir(lua_State* L) {
    char b[96];
    bool ok = false;
    for (int i = 0; i < 4 && !ok; i++) {
        snprintf(b, sizeof(b), "%s/%s", fs::TMP, luart::randomName("tmp", "").c_str());
        fs::Entry st;
        ok = !fs::stat(b, st) && fs::mkdir(b);
    }
    if (!ok) {
        lua_pushnil(L);
        lua_pushstring(L, "can't create a temp folder");
        return 2;
    }
    lua_pushstring(L, b);
    return 1;
}

// ---------------------------------------------------------------- service

// service.stopping() -> true, коли сервіс просять зупинитись (service NAME stop); не сервіс — false
int svc_stopping(lua_State* L) {
    Context* c = context(L);
    lua_pushboolean(L, c->stopRequested && c->stopRequested());
    return 1;
}

// service.set_status(text) — рядок стану в `service` / Параметри -> Розробнику -> Сервіси
int svc_set_status(lua_State* L) {
    const char* s = luaL_optstring(L, 1, "");
    Context* c = context(L);
    if (c->setStatus)
        c->setStatus(s);
    return 0;
}

// service.list() -> {"name", ...} — працюючі Lua-сервіси (як у Keira)
int svc_list(lua_State* L) {
    lua_newtable(L);
    std::vector<std::string>* v = new std::vector<std::string>(svc::runningLua());
    for (size_t i = 0; i < v->size(); i++) {
        lua_pushlstring(L, (*v)[i].data(), (*v)[i].size());
        lua_rawseti(L, -2, lua_Integer(i + 1));
    }
    delete v; // lua_pushlstring може кинути лише при нестачі пам'яті — тоді витік, не падіння
    return 1;
}

// Стан сервісу, що віддає дані під дозволом (@provides gps): застосунку — лише з цим дозволом; свого пакета — вільно
bool mayKnow(lua_State* L, const svc::Info& i, bool ask, std::string& denied) {
    if (!perm::restricted() || i.provides.empty() || perm::idOf(i.script) == perm::id(nilka::os::appTag()))
        return true;
    for (const std::string& p : i.provides)
        if (ask ? !permit(L, p.c_str()) : perm::state(nilka::os::appTag(), p) != perm::Answer::Allow) {
            denied = p;
            return false;
        }
    return true;
}

void pushInfo(lua_State* L, const svc::Info& i, bool ask) {
    std::string denied;
    const bool known = mayKnow(L, i, ask, denied);
    lua_createtable(L, 0, 10);
    if (!known)
        setField(L, "denied", denied.c_str());
    setField(L, "name", i.name.c_str());
    setField(L, "desc", i.desc.c_str());
    setField(L, "status", known ? i.status.c_str() : svc::stateName(i.state));
    setField(L, "state", i.builtin ? (i.enabled ? "running" : "stopped") : svc::stateName(i.state));
    lua_pushboolean(L, i.builtin);
    lua_setfield(L, -2, "builtin");
    lua_pushboolean(L, i.enabled);
    lua_setfield(L, -2, "enabled");
    lua_pushboolean(L, i.running());
    lua_setfield(L, -2, "running");
    if (!i.builtin) {
        setField(L, "script", i.script.c_str());
        setField(L, "restart", i.restart.c_str());
        setField(L, "user", i.user.c_str());
        lua_pushboolean(L, i.screen);
        lua_setfield(L, -2, "screen");
        lua_pushboolean(L, i.mic);
        lua_setfield(L, -2, "mic");
        setField(L, "restarts", lua_Integer(i.restarts));
        setField(L, "uptime", lua_Integer(i.running() ? (nilka::os::millis() - i.since) / 1000 : 0));
        setField(L, "args", i.args.c_str());
        setField(L, "pid", lua_Integer(i.pid));
        // секунд від останньої зміни стану (0 — не змінювався)
        setField(L, "since", lua_Integer(i.since ? (nilka::os::millis() - i.since) / 1000 : 0));
    }
    lua_pushboolean(L, i.canStop);
    lua_setfield(L, -2, "can_stop");
}

// service.all() -> {{name, desc, status, state, builtin, enabled, running, script, restart, restarts, uptime}, ...}
int svc_all(lua_State* L) {
    tidy(L);
    std::vector<svc::Info>* v = new std::vector<svc::Info>(svc::list());
    lua_createtable(L, int(v->size()), 0);
    for (size_t i = 0; i < v->size(); i++) {
        pushInfo(L, (*v)[i], false);
        lua_rawseti(L, -2, lua_Integer(i + 1));
    }
    delete v;
    return 1;
}

// service.info(name) -> таблиця як у all() або nil
int svc_info(lua_State* L) {
    const char* name = luaL_checkstring(L, 1);
    svc::Info* i = new svc::Info();
    const bool ok = svc::get(name, *i);
    if (ok)
        pushInfo(L, *i, true);
    delete i;
    if (!ok)
        lua_pushnil(L);
    return 1;
}

// Керування: true або nil, помилка
int svcResult(lua_State* L, bool ok, const char* err) {
    if (ok) {
        lua_pushboolean(L, 1);
        return 1;
    }
    lua_pushnil(L);
    lua_pushstring(L, err);
    return 2;
}

template <bool (*F)(const std::string&, std::string*)>
int svcAction(lua_State* L) {
    const char* name = luaL_checkstring(L, 1);
    bool ok;
    char b[160] = "";
    {
        std::string err;
        ok = F(name, &err);
        snprintf(b, sizeof(b), "%s", err.c_str());
    }
    return svcResult(L, ok, b);
}

// service.enable/disable(name [, now]) — як systemctl: Lua-сервіс — лише автозапуск, now — ще й запустити/зупинити;
// вбудований (wifi, telnet...) — увімк./вимк. одразу (окремого автозапуску в них немає)
int svcBoot(lua_State* L, bool on) {
    const char* name = luaL_checkstring(L, 1);
    const bool now = lua_toboolean(L, 2);
    bool ok;
    char b[160] = "";
    {
        std::string err;
        svc::Info* i = new svc::Info();
        const bool builtin = svc::get(name, *i) && i->builtin;
        delete i;
        if (builtin)
            ok = svc::setEnabled(name, on, &err);
        else {
            ok = svc::setBoot(name, on, &err);
            if (ok && now)
                ok = on ? svc::start(name, &err) : svc::stop(name, &err);
        }
        snprintf(b, sizeof(b), "%s", err.c_str());
    }
    return svcResult(L, ok, b);
}
int svc_enable(lua_State* L) {
    return svcBoot(L, true);
}
int svc_disable(lua_State* L) {
    return svcBoot(L, false);
}
bool svcStart(const std::string& n, std::string* e) {
    return svc::start(n, e);
}
bool svcStop(const std::string& n, std::string* e) {
    return svc::stop(n, e);
}
bool svcRestart(const std::string& n, std::string* e) {
    return svc::restart(n, e);
}
bool svcRemove(const std::string& n, std::string* e) {
    return svc::remove(n, e);
}

// service.set_restart(name, "no"|"on-failure"|"always") -> true | nil, помилка
int svc_set_restart(lua_State* L) {
    const char* name = luaL_checkstring(L, 1);
    const char* policy = luaL_checkstring(L, 2);
    bool ok;
    char b[160] = "";
    {
        std::string err;
        ok = svc::setRestart(name, policy, &err);
        snprintf(b, sizeof(b), "%s", err.c_str());
    }
    return svcResult(L, ok, b);
}

// service.reload() — перечитати /etc/services.d
int svc_reload(lua_State*) {
    svc::reload();
    return 0;
}

// service.wait_stopped(name [, ms = 6000]) -> true, якщо зупинився вчасно
int svc_wait_stopped(lua_State* L) {
    const char* name = luaL_checkstring(L, 1);
    const uint32_t ms = uint32_t(luaL_optinteger(L, 2, 6000));
    bool ok;
    {
        const std::string n = name;
        ok = svc::waitStopped(n, ms);
    }
    lua_pushboolean(L, ok);
    return 1;
}

// service.add(script [, name]) -> name або nil, помилка (увімкнений і запущений)
// service.add(script [, name [, {args=, enabled=, restart=, desc=, start=, user=, screen=, mic=}]])
int svc_add(lua_State* L) {
    const char* script = argPath(L, 1);
    const char* name = luaL_optstring(L, 2, "");
    const char* restart = "no";
    const char* desc = "";
    const char* user = "root";
    const char* args = "";
    bool enabled = true, start = true, screen = false, mic = false;
    if (lua_istable(L, 3)) {
        lua_getfield(L, 3, "screen");
        screen = lua_toboolean(L, -1);
        lua_pop(L, 1);
        lua_getfield(L, 3, "mic");
        mic = lua_toboolean(L, -1);
        lua_pop(L, 1);
        lua_getfield(L, 3, "restart");
        if (lua_isstring(L, -1))
            restart = lua_tostring(L, -1);
        lua_getfield(L, 3, "desc");
        if (lua_isstring(L, -1))
            desc = lua_tostring(L, -1);
        lua_getfield(L, 3, "user");
        if (lua_isstring(L, -1))
            user = lua_tostring(L, -1);
        lua_getfield(L, 3, "enabled");
        if (lua_isboolean(L, -1))
            enabled = lua_toboolean(L, -1);
        lua_getfield(L, 3, "start");
        if (lua_isboolean(L, -1))
            start = lua_toboolean(L, -1);
        lua_getfield(L, 3, "args");
        if (lua_type(L, -1) == LUA_TSTRING) {
            args = lua_tostring(L, -1);
        } else if (lua_istable(L, -1)) { // список -> рядок у лапках (розбере splitArgs)
            const int t = lua_gettop(L);
            luaL_Buffer buf;
            luaL_buffinit(L, &buf);
            const lua_Integer n = lua_Integer(lua_rawlen(L, t));
            for (lua_Integer i = 1; i <= n; i++) {
                lua_rawgeti(L, t, i);
                size_t len;
                const char* s = lua_tolstring(L, -1, &len);
                lua_pop(L, 1);
                if (!s)
                    continue;
                luaL_addchar(&buf, '"');
                luaL_addlstring(&buf, s, len);
                luaL_addstring(&buf, "\" ");
            }
            luaL_pushresult(&buf);
            args = lua_tostring(L, -1);
        }
    }
    char res[64] = "", b[160] = "";
    {
        std::string err;
        svc::AddOptions o;
        o.args = splitArgs(args);
        o.restart = restart;
        o.desc = desc;
        o.user = user;
        o.screen = screen;
        o.mic = mic;
        o.enabled = enabled;
        o.start = start;
        const std::string n = svc::add(script, name, &err, o);
        snprintf(res, sizeof(res), "%s", n.c_str());
        snprintf(b, sizeof(b), "%s", err.c_str());
    }
    if (!res[0]) {
        lua_pushnil(L);
        lua_pushstring(L, b);
        return 2;
    }
    lua_pushstring(L, res);
    return 1;
}

// ---------------------------------------------------------------- wifi

int wifi_state(lua_State* L) {
    static const char* names[] = {"off", "disconnected", "connecting", "connected"};
    lua_pushstring(L, names[int(wifi::state())]);
    return 1;
}

int wifi_ip(lua_State* L) {
    {
        const std::string ip = wifi::ip();
        lua_pushstring(L, ip.c_str());
    }
    return 1;
}

// wifi.status() -> {state, enabled, ssid, rssi, ip, netmask, gateway, dns, bssid, channel}; поля мережі — лише підключено
int wifi_status(lua_State* L) {
    static const char* names[] = {"off", "disconnected", "connecting", "connected"};
    lua_createtable(L, 0, 10);
    setField(L, "state", names[int(wifi::state())]);
    lua_pushboolean(L, network::enabled());
    lua_setfield(L, -2, "enabled");
    {
        wifi::IpInfo i;
        if (wifi::state() == wifi::State::Connected && wifi::ipInfo(i)) {
            const std::string ssid = wifi::ssid();
            setField(L, "ssid", ssid.c_str());
            setField(L, "rssi", lua_Integer(wifi::rssi()));
            setField(L, "ip", i.ip.c_str());
            setField(L, "netmask", i.netmask.c_str());
            setField(L, "gateway", i.gateway.c_str());
            setField(L, "dns", i.dns.c_str());
            setField(L, "bssid", i.bssid.c_str());
            setField(L, "channel", lua_Integer(i.channel));
        }
    }
    return 1;
}

// sys.has("screen" | "uart|ext" ...) -> bool (system/caps.h);  sys.capabilities() -> {"screen", "wifi", ...}
int sys_has(lua_State* L) {
    bool ok;
    {
        const std::string req = luaL_checkstring(L, 1);
        ok = sys::satisfies(req);
    }
    lua_pushboolean(L, ok);
    return 1;
}

// sys.manifest([path]) -> {name, title, desc, author, version, icon, type ("app" | "desklet" | "applet"), config (кількість полів), requires = {...}, runnable,
// fields = {{key, type, label, default, help, unit, min, max, step, maxlen, options, option_labels, from, need}, ...}} | nil (файл
// не відкрився). Без path — цей скрипт. Перекладено мовою інтерфейсу (lang/ поруч зі скриптом)
int sys_manifest(lua_State* L) {
    const char* path = scriptArg(L, 1);
    bool ok;
    {
        luart::Manifest m;
        ok = luart::readManifest(path, m);
        if (ok) {
            lua_createtable(L, 0, 9);
            setField(L, "name", m.name.c_str());
            setField(L, "title", m.title().c_str());
            setField(L, "desc", m.desc.c_str());
            setField(L, "author", m.author.c_str());
            setField(L, "version", m.version.c_str());
            setField(L, "icon", m.icon.c_str());
            setField(L, "type", m.isApp() ? "app" : m.type.c_str());
            setField(L, "config", lua_Integer(m.config.size()));
            lua_createtable(L, int(m.needs.size()), 0);
            for (size_t i = 0; i < m.needs.size(); i++) {
                lua_pushstring(L, m.needs[i].c_str());
                lua_rawseti(L, -2, lua_Integer(i + 1));
            }
            lua_setfield(L, -2, "requires");
            lua_pushboolean(L, m.runnable());
            lua_setfield(L, -2, "runnable");
            lua_createtable(L, int(m.config.size()), 0); // поля @config
            for (size_t i = 0; i < m.config.size(); i++) {
                const luart::ConfigField& f = m.config[i];
                lua_createtable(L, 0, 12);
                setField(L, "key", f.key.c_str());
                setField(L, "type", f.type.c_str());
                setField(L, "label", f.label.c_str());
                setField(L, "default", f.def.c_str());
                setField(L, "help", f.help.c_str());
                setField(L, "unit", f.unit.c_str());
                if (!f.need.empty())
                    setField(L, "need", f.need.c_str());
                if (!f.from.empty())
                    setField(L, "from", f.from.c_str());
                if (f.hasMin) {
                    lua_pushnumber(L, f.min);
                    lua_setfield(L, -2, "min");
                }
                if (f.hasMax) {
                    lua_pushnumber(L, f.max);
                    lua_setfield(L, -2, "max");
                }
                lua_pushnumber(L, f.step);
                lua_setfield(L, -2, "step");
                setField(L, "maxlen", lua_Integer(f.maxlen));
                lua_createtable(L, int(f.options.size()), 0);
                lua_createtable(L, int(f.options.size()), 0);
                for (size_t k = 0; k < f.options.size(); k++) {
                    lua_pushstring(L, f.options[k].c_str());
                    lua_rawseti(L, -3, lua_Integer(k + 1));
                    lua_pushstring(L, k < f.optionLabels.size() ? f.optionLabels[k].c_str() : f.options[k].c_str());
                    lua_rawseti(L, -2, lua_Integer(k + 1));
                }
                lua_setfield(L, -3, "option_labels");
                lua_setfield(L, -2, "options");
                lua_rawseti(L, -2, lua_Integer(i + 1));
            }
            lua_setfield(L, -2, "fields");
        }
    }
    if (!ok)
        lua_pushnil(L);
    return 1;
}

// sys.app_config([script]) -> {key = "значення", ...} — збережені налаштування @config (рядками, як у файлі)
// time.now() -> {hour, min, sec, day, month, year, wday} | nil — місцевий час; nil — ще невідомий (немає SNTP)
int time_now(lua_State* L) {
    struct tm t;
    if (!nilka::timesync::local(t))
        return 0;
    lua_createtable(L, 0, 7);
    const struct {
        const char* k;
        int v;
    } f[] = {{"hour", t.tm_hour}, {"min", t.tm_min}, {"sec", t.tm_sec}, {"day", t.tm_mday},
             {"month", t.tm_mon + 1}, {"year", t.tm_year + 1900}, {"wday", t.tm_wday == 0 ? 7 : t.tm_wday}};
    for (const auto& x : f) {
        lua_pushinteger(L, x.v);
        lua_setfield(L, -2, x.k);
    }
    return 1;
}

// battery.level() -> 0..100 | -1 (немає);  usb() -> живлення ззовні;
// computer() -> на USB комп'ютер (COM-порт) або режим USB-накопичувача;  mv() -> напруга;
// status() -> {level, usb, computer, mv}
int bat_level(lua_State* L) {
    lua_pushinteger(L, nilka::battery::level());
    return 1;
}

int bat_usb(lua_State* L) {
    lua_pushboolean(L, nilka::battery::external());
    return 1;
}

int bat_computer(lua_State* L) {
    lua_pushboolean(L, nilka::battery::computer());
    return 1;
}

int bat_mv(lua_State* L) {
    lua_pushinteger(L, nilka::battery::millivolts());
    return 1;
}

int bat_status(lua_State* L) {
    lua_createtable(L, 0, 3);
    lua_pushinteger(L, nilka::battery::level());
    lua_setfield(L, -2, "level");
    lua_pushboolean(L, nilka::battery::external());
    lua_setfield(L, -2, "usb");
    lua_pushboolean(L, nilka::battery::computer());
    lua_setfield(L, -2, "computer");
    lua_pushinteger(L, nilka::battery::millivolts());
    lua_setfield(L, -2, "mv");
    return 1;
}

// time.synced() -> bool — час уже відомий (SNTP)
int time_synced(lua_State* L) {
    lua_pushboolean(L, nilka::timesync::valid());
    return 1;
}

int sys_app_config(lua_State* L) {
    const char* path = scriptArg(L, 1);
    if (!luart::mayReadConfig(path)) { // спільні налаштування сервісу
        lua_pushnil(L);
        lua_pushstring(L, "permission denied");
        return 2;
    }
    {
        luart::Manifest m;
        luart::readManifest(path, m);
        const luart::ConfigValues v = luart::loadConfig(m);
        if (luart::lentConfig(m)) {
            auto& lent = luart::context(L)->lentPins;
            lent.clear();
            for (const luart::ConfigField& f : m.config)
                if (f.type == "pin" && !v.at(f.key).empty())
                    lent.push_back(v.at(f.key));
        }
        lua_createtable(L, 0, int(v.size()));
        for (const auto& kv : v) {
            lua_pushlstring(L, kv.second.data(), kv.second.size());
            lua_setfield(L, -2, kv.first.c_str());
        }
    }
    return 1;
}

// sys.set_app_config(script | nil, key, value) -> значення (приведене до типу поля) | nil, помилка
int sys_set_app_config(lua_State* L) {
    const char* path = scriptArg(L, 1);
    const char* key = luaL_checkstring(L, 2);
    const char* value = luaL_checkstring(L, 3);
    char res[512] = "", err[64] = "";
    {
        luart::Manifest m;
        luart::readManifest(path, m);
        if (!luart::mayChangeConfig(path)) {
            snprintf(err, sizeof(err), "permission denied");
        } else if (const luart::ConfigField* f = m.field(key)) {
            luart::ConfigValues v = luart::loadConfig(m);
            v[key] = luart::normalize(*f, value);
            if (luart::saveConfig(m, v))
                snprintf(res, sizeof(res), "%s", v[key].c_str());
            else
                snprintf(err, sizeof(err), "can't write");
        } else {
            snprintf(err, sizeof(err), "no such setting: %s", key);
        }
    }
    if (err[0]) {
        lua_pushnil(L);
        lua_pushstring(L, err);
        return 2;
    }
    lua_pushstring(L, res);
    return 1;
}

// ui.tr(text) — переклад словником ОС (i18n.cpp)
int ui_tr(lua_State* L) {
    lua_pushstring(L, ui::tr(luaL_checkstring(L, 1)));
    return 1;
}

// sys.reload_config([script]) — перечитати глобальну config, якщо це налаштування цього скрипта
int sys_reload_config(lua_State* L) {
    const std::string own = context(L)->script;
    if (own.empty())
        return 0;
    const std::string script = lua_isnoneornil(L, 1) ? own : std::string(argPath(L, 1));
    if (script == own)
        setConfig(L, script);
    return 0;
}

#if NILKA_HAS_DISPLAY
// ui.console(command) — виконати команду від root у модальній консолі на весь екран (скидання, копія, відновлення); root
int ui_console(lua_State* L) {
    const char* cmd = luaL_checkstring(L, 1);
    {
        const std::string command = cmd;
        ui::Lock lock; // кличуть з Lua-таску
        ui::post([command] { ui::AppManager::open(new TerminalApp(command, "root")); });
    }
    return 0;
}
#endif

int sys_capabilities(lua_State* L) {
    {
        const std::vector<std::string> caps = sys::capabilities();
        lua_createtable(L, int(caps.size()), 0);
        for (size_t i = 0; i < caps.size(); i++) {
            lua_pushstring(L, caps[i].c_str());
            lua_rawseti(L, -2, lua_Integer(i + 1));
        }
    }
    return 1;
}

// time.sync([server = "pool.ntp.org" [, timeout_s = 5]]) -> зсув у секундах | nil, помилка (root)
int time_sync(lua_State* L) {
    double offset = 0;
    bool ok;
    {
        const std::string server = luaL_optstring(L, 1, "pool.ntp.org");
        const lua_Number t = luaL_optnumber(L, 2, 5);
        ok = nilka::timesync::syncNow(server, uint32_t(t * 1000), &offset);
    }
    if (!ok) {
        lua_pushnil(L);
        lua_pushstring(L, "no response");
        return 2;
    }
    lua_pushnumber(L, offset);
    return 1;
}

// time.zone() -> TZ, назва | nil (свій TZ)
int time_zone(lua_State* L) {
    {
        const std::string tz = nilka::timesync::timezone();
        lua_pushstring(L, tz.c_str());
        const char* n = nilka::timesync::zoneName(tz);
        if (n)
            lua_pushstring(L, n);
        else
            lua_pushnil(L);
    }
    return 2;
}

// time.set_zone(назва | IANA | POSIX TZ) -> TZ | nil, помилка (root). Назва/IANA — з time.zones() (без регістру)
int time_set_zone(lua_State* L) {
    const char* arg = luaL_checkstring(L, 1);
    char tz[96] = "";
    {
        const std::string r = nilka::timesync::resolveZone(arg);
        snprintf(tz, sizeof(tz), "%s", r.c_str());
        if (tz[0])
            nilka::timesync::setTimezone(tz);
    }
    if (!tz[0]) {
        lua_pushnil(L);
        lua_pushfstring(L, "unknown time zone: %s", arg);
        return 2;
    }
    lua_pushstring(L, tz);
    return 1;
}

// time.zones() -> {{name = "Kyiv", tz = "EET-2EEST,...", id = "Europe/Kyiv"}, ...}
int time_zones(lua_State* L) {
    size_t n;
    const nilka::timesync::Zone* z = nilka::timesync::zones(n);
    lua_createtable(L, int(n), 0);
    for (size_t i = 0; i < n; i++) {
        lua_createtable(L, 0, 2);
        lua_pushstring(L, z[i].name);
        lua_setfield(L, -2, "name");
        lua_pushstring(L, z[i].tz);
        lua_setfield(L, -2, "tz");
        lua_pushstring(L, z[i].id);
        lua_setfield(L, -2, "id");
        lua_rawseti(L, -2, lua_Integer(i + 1));
    }
    return 1;
}

int wifi_ssid(lua_State* L) {
    {
        const std::string s = wifi::ssid();
        lua_pushstring(L, s.c_str());
    }
    return 1;
}

int wifi_rssi(lua_State* L) {
    lua_pushinteger(L, wifi::rssi());
    return 1;
}

// wifi.enabled() / wifi.set_enabled(bool) — радіо через сервіс network (запам'ятовується)
int wifi_enabled(lua_State* L) {
    lua_pushboolean(L, network::enabled());
    return 1;
}

int wifi_set_enabled(lua_State* L) {
    const bool on = lua_toboolean(L, 1);
    network::setEnabled(on);
    if (on && !wifi::enabled()) {
        lua_pushnil(L);
        lua_pushstring(L, wifi::toString(wifi::lastError()));
        return 2;
    }
    lua_pushboolean(L, 1);
    return 1;
}

// wifi.scan() -> {{ssid, rssi, channel, security, secure, saved}...} | nil, err (блокує до ~10 с)
int wifi_scan(lua_State* L) {
    if (!wifi::startScan()) {
        lua_pushnil(L);
        lua_pushliteral(L, "wifi is off");
        return 2;
    }
    auto* v = new (lua_newuserdatauv(L, sizeof(std::vector<wifi::Network>), 0)) std::vector<wifi::Network>();
    int n = -1;
    for (int t = 0; t < 100 && (n = wifi::scanResult(*v)) == -1; t++) {
        if (aborted(L))
            break;
        nilka::os::sleepMs(100);
    }
    if (n < 0) {
        v->~vector();
        lua_pushnil(L);
        lua_pushliteral(L, "scan failed");
        return 2;
    }
    lua_createtable(L, int(v->size()), 0);
    for (size_t k = 0; k < v->size(); k++) {
        const wifi::Network& w = (*v)[k];
        lua_createtable(L, 0, 6);
        setField(L, "ssid", w.ssid.c_str());
        setField(L, "rssi", w.rssi);
        setField(L, "channel", w.channel);
        setField(L, "security", w.security ? w.security : "");
        lua_pushboolean(L, w.secure);
        lua_setfield(L, -2, "secure");
        lua_pushboolean(L, network::isSaved(w.ssid));
        lua_setfield(L, -2, "saved");
        lua_rawseti(L, -2, lua_Integer(k + 1));
    }
    v->~vector();
    lua_remove(L, -2);
    return 1;
}

// wifi.connect(ssid [, password [, wait = true]]) -> true | nil, причина. Без пароля (nil) — збережений (або відкрита
// мережа). Чекає до 20 с; wait = false — лише почати
int wifi_connect(lua_State* L) {
    {
        const std::string ssid = luaL_checkstring(L, 1);
        if (lua_isstring(L, 2))
            network::connect(ssid, lua_tostring(L, 2));
        else if (!network::connectSaved(ssid))
            network::connect(ssid, "");
    }
    if (lua_isboolean(L, 3) && !lua_toboolean(L, 3)) { // не чекати: стан — wifi.state(), причина — wifi.last_error()
        lua_pushboolean(L, 1);
        return 1;
    }
    for (int t = 0; t < 200 && wifi::state() != wifi::State::Connected; t++) {
        if (aborted(L))
            break;
        if (t > 5 && wifi::state() != wifi::State::Connecting)
            break;
        nilka::os::sleepMs(100);
    }
    if (wifi::state() == wifi::State::Connected) {
        lua_pushboolean(L, 1);
        return 1;
    }
    lua_pushnil(L);
    lua_pushstring(L, wifi::toString(wifi::lastError()));
    return 2;
}

// wifi.scan_start() -> true | nil, err — сканування у фоні; wifi.scan_result() -> список (як scan) | nil (ще триває) |
// false (помилка / не запускалось)
int wifi_scan_start(lua_State* L) {
    if (!wifi::startScan()) {
        lua_pushnil(L);
        lua_pushliteral(L, "wifi is off");
        return 2;
    }
    lua_pushboolean(L, 1);
    return 1;
}

void pushNetworks(lua_State* L, const std::vector<wifi::Network>& v) {
    lua_createtable(L, int(v.size()), 0);
    for (size_t k = 0; k < v.size(); k++) {
        const wifi::Network& w = v[k];
        lua_createtable(L, 0, 6);
        setField(L, "ssid", w.ssid.c_str());
        setField(L, "rssi", w.rssi);
        setField(L, "channel", w.channel);
        setField(L, "security", w.security ? w.security : "");
        lua_pushboolean(L, w.secure);
        lua_setfield(L, -2, "secure");
        lua_pushboolean(L, network::isSaved(w.ssid));
        lua_setfield(L, -2, "saved");
        lua_rawseti(L, -2, lua_Integer(k + 1));
    }
}

int wifi_scan_result(lua_State* L) {
    auto* v = new (lua_newuserdatauv(L, sizeof(std::vector<wifi::Network>), 0)) std::vector<wifi::Network>();
    const int n = wifi::scanResult(*v);
    if (n == -1)
        lua_pushnil(L);
    else if (n < 0)
        lua_pushboolean(L, 0);
    else
        pushNetworks(L, *v);
    v->~vector();
    lua_remove(L, -2);
    return 1;
}

// wifi.saved(ssid) -> bool — пароль збережено
int wifi_saved(lua_State* L) {
    bool ok;
    {
        const std::string s = luaL_checkstring(L, 1);
        ok = network::isSaved(s);
    }
    lua_pushboolean(L, ok);
    return 1;
}

// wifi.last_error() -> причина останнього невдалого підключення ("Wrong password", ...)
int wifi_last_error(lua_State* L) {
    lua_pushstring(L, wifi::toString(wifi::lastError()));
    return 1;
}

int wifi_default_hostname(lua_State* L) {
    {
        const std::string h = wifi::defaultHostname();
        lua_pushstring(L, h.c_str());
    }
    return 1;
}

// wifi.hold() -> h — поки h живе (h:release() / збирач сміття / кінець скрипта), автопідключення не заважає скануванню
const char* const HOLD_META = "nilka.wifihold";
int hold_release(lua_State* L) {
    bool* held = static_cast<bool*>(luaL_checkudata(L, 1, HOLD_META));
    if (*held) {
        *held = false;
        network::holdAutoConnect(false);
    }
    return 0;
}
int wifi_hold(lua_State* L) {
    bool* held = static_cast<bool*>(lua_newuserdatauv(L, sizeof(bool), 0));
    *held = true;
    network::holdAutoConnect(true);
    if (luaL_newmetatable(L, HOLD_META)) {
        lua_pushcfunction(L, hold_release);
        lua_setfield(L, -2, "__gc");
        lua_newtable(L);
        lua_pushcfunction(L, hold_release);
        lua_setfield(L, -2, "release");
        lua_setfield(L, -2, "__index");
    }
    lua_setmetatable(L, -2);
    return 1;
}

int wifi_disconnect(lua_State* L) {
    network::disconnect();
    return 0;
}

int wifi_forget(lua_State* L) {
    {
        const std::string s = luaL_checkstring(L, 1);
        network::forget(s);
    }
    return 0;
}

// wifi.setup() -> {active, ssid, password (лише root), ip, fallback};  wifi.set_setup(bool) — точка налаштування вручну;
// wifi.set_fallback(bool) — піднімати самостійно без мережі;  wifi.set_setup_password(p) -> true | nil, err ("" — типовий)
int wifi_setup(lua_State* L) {
    lua_createtable(L, 0, 5);
    {
        lua_pushboolean(L, wifi::apActive());
        lua_setfield(L, -2, "active");
        setField(L, "ssid", wifi::hostname().c_str());
        if (users::isRoot())
            setField(L, "password", network::apPassword().c_str());
        setField(L, "ip", wifi::apIp().c_str());
        lua_pushboolean(L, network::fallback());
        lua_setfield(L, -2, "fallback");
    }
    return 1;
}

int wifi_set_setup(lua_State* L) {
    if (lua_toboolean(L, 1))
        network::startSetup();
    else
        network::stopSetup();
    return 0;
}

int wifi_set_fallback(lua_State* L) {
    network::setFallback(lua_toboolean(L, 1));
    return 0;
}

int wifi_set_setup_password(lua_State* L) {
    if (!network::setApPassword(luaL_checkstring(L, 1))) {
        lua_pushnil(L);
        lua_pushliteral(L, "password must be 8..63 characters");
        return 2;
    }
    lua_pushboolean(L, 1);
    return 1;
}

// wifi.hostname() / wifi.set_hostname(name) ("" — за замовчуванням, nilka-xxyyzz)
int wifi_hostname(lua_State* L) {
    {
        const std::string h = wifi::hostname();
        lua_pushstring(L, h.c_str());
    }
    return 1;
}

// -> true | nil, помилка (ім'я: літери, цифри, '-', до 32 символів)
int wifi_set_hostname(lua_State* L) {
    bool ok;
    {
        const std::string h = luaL_checkstring(L, 1);
        ok = network::setHostname(h);
    }
    if (ok) {
        lua_pushboolean(L, 1);
        return 1;
    }
    lua_pushnil(L);
    lua_pushstring(L, "invalid hostname (letters, digits and '-', up to 32)");
    return 2;
}

// wifi.txpower() -> дБм | nil (типова ядра); wifi.set_txpower(дБм | nil) — 2..19.5, крок 0.25; nil/0 — типова
int wifi_txpower(lua_State* L) {
    const int q = network::txPower();
    if (q > 0)
        lua_pushnumber(L, q / 4.0);
    else
        lua_pushnil(L);
    return 1;
}

int wifi_set_txpower(lua_State* L) {
    const lua_Number dbm = luaL_optnumber(L, 1, 0);
    if (dbm != 0 && (dbm < 2 || dbm > 19.5))
        return luaL_error(L, "txpower: 2..19.5 dBm (0 or nil — default)");
    network::setTxPower(int(dbm * 4 + 0.5));
    return 0;
}

int wifi_mac(lua_State* L) {
    {
        const nilka::sys::Info i = nilka::sys::info();
        lua_pushstring(L, i.mac.c_str());
    }
    return 1;
}

// ---------------------------------------------------------------- ui (блокуючі діалоги)
#if NILKA_HAS_DISPLAY

// Стан діалогу, спільний для Lua-таску і LVGL-таску
struct Wait {
    std::atomic<bool> closed{false}; // застосунок закрито (onClose, синхронно в LVGL-таску)
    std::atomic<bool> done{false}; // результат готовий (для input — після onDone, див. нижче)
    int index = 0;
    std::atomic<int> pending{0}; // ui.menu з fn: вибраний пункт, ще не оброблений скриптом
    bool ok = false;
    std::string text;
    ui::App* app = nullptr;
};

void closeDialog(const std::shared_ptr<Wait>& w) {
    ui::Lock lock;
    ui::post([w] {
        if (!w->closed)
            w->app->close();
    });
}

void openDialog(const std::shared_ptr<Wait>& w, ui::App* app, bool deferDone) {
    {
        ui::Lock lock;
        w->app = app;
        app->setOnClose([w, deferDone] {
            w->closed = true;
            if (deferDone) // TextInput кладе onDone у ui::post перед закриттям — done ставимо після нього
                ui::post([w] {
                    w->done = true;
                });
            else
                w->done = true;
        });
        ui::AppManager::open(app);
    }
}

// Відкрити застосунок діалогу (під Lock) і чекати. false — скрипт перервали (діалог закриваємо).
bool runDialog(lua_State* L, const std::shared_ptr<Wait>& w, ui::App* app, bool deferDone) {
    app->setKeepAwake(context(L)->keepAwake);
    openDialog(w, app, deferDone);
    while (!w->done) {
        if (aborted(L)) {
            closeDialog(w);
            return false;
        }
        nilka::os::sleepMs(20);
    }
    context(L)->lastYield = nilka::os::millis();
    return true;
}

// ui.notify(text [, ms]) — коротке повідомлення поверх усього, не блокує
int ui_notify(lua_State* L) {
    needScreen(L, "ui.notify");
    const char* t = luaL_checkstring(L, 1);
    const lua_Integer ms = luaL_optinteger(L, 2, 2500);
    static const char* const KINDS[] = {"info", "error", "silent", nullptr}; // звук: notify / error / без звуку
    const int kind = luaL_checkoption(L, 3, "info", KINDS);
    ui::notify(t, uint32_t(ms < 300 ? 300 : ms), ui::NotifyKind(kind));
    return 0;
}

int ui_alert(lua_State* L) {
    needScreen(L, "ui.alert");
    const char* title = luaL_checkstring(L, 1);
    const char* text = luaL_optstring(L, 2, "");
    bool ok;
    {
        auto w = std::make_shared<Wait>();
        auto* app = new ui::MenuApp(title);
        // Кожен рядок тексту — окремий пункт
        const char* p = text;
        while (*p) {
            const char* e = strchr(p, '\n');
            const std::string line = e ? std::string(p, e) : std::string(p);
            if (!line.empty())
                app->add(nullptr, line);
            p = e ? e + 1 : p + line.size();
        }
        ui::MenuApp* a = app;
        app->add(LV_SYMBOL_OK, "OK", [a] {
            a->close();
        });
        ok = runDialog(L, w, app, false);
    }
    if (!ok)
        return luaL_error(L, "interrupted");
    return 0;
}

// ui.ask(title, text [, default_yes]) -> true / false; Back — nil
int ui_ask(lua_State* L) {
    needScreen(L, "ui.ask");
    const char* title = luaL_checkstring(L, 1);
    const char* text = luaL_optstring(L, 2, "");
    const bool defYes = lua_isnoneornil(L, 3) ? true : lua_toboolean(L, 3);
    bool ok;
    int answer;
    {
        auto w = std::make_shared<Wait>();
        // Колбек ask іде через ui::post раніше, ніж done (deferDone) — відповідь уже записана
        ui::App* app = ui::makeAsk(title, text, [w](bool yes) {
            w->index = yes ? 1 : 2;
        }, defYes);
        ok = runDialog(L, w, app, true);
        answer = w->index;
    }
    if (!ok)
        return luaL_error(L, "interrupted");
    if (answer == 0)
        lua_pushnil(L);
    else
        lua_pushboolean(L, answer == 1);
    return 1;
}

// ui.pick_color(title [, rgb]) -> 0xRRGGBB | nil (Back)
int ui_pick_color(lua_State* L) {
    needScreen(L, "ui.pick_color");
    const char* title = luaL_checkstring(L, 1);
    const uint32_t init = uint32_t(luaL_optinteger(L, 2, 0x808080)) & 0xFFFFFF;
    bool ok, picked;
    uint32_t color = 0;
    {
        auto w = std::make_shared<Wait>();
        ui::App* app = ui::makeColorPicker(title, init, [w](uint32_t c) {
            w->index = int(c);
            w->ok = true;
        });
        ok = runDialog(L, w, app, true);
        picked = w->ok;
        color = uint32_t(w->index);
    }
    if (!ok)
        return luaL_error(L, "interrupted");
    if (picked)
        lua_pushinteger(L, lua_Integer(color));
    else
        lua_pushnil(L);
    return 1;
}

// ui.pick_file(title [, dir] [, exts]) / ui.pick_folder(title [, dir]) -> шлях | nil (скасовано).
// exts — таблиця розширень ({"png", "jpg"}) або рядок "png,jpg"
int pickCommon(lua_State* L, bool folder) {
    needScreen(L, folder ? "ui.pick_folder" : "ui.pick_file");
    const char* title = luaL_checkstring(L, 1);
    const std::string dir = lua_isnoneornil(L, 2) ? std::string() : resolveOnly(L, luaL_checkstring(L, 2));
    std::vector<std::string> exts;
    if (!folder && lua_istable(L, 3)) {
        const lua_Integer n = luaL_len(L, 3);
        for (lua_Integer i = 1; i <= n; i++) {
            lua_geti(L, 3, i);
            if (const char* e = lua_tostring(L, -1))
                exts.push_back(*e == '.' ? e + 1 : e);
            lua_pop(L, 1);
        }
    } else if (!folder && lua_isstring(L, 3)) {
        std::string all = lua_tostring(L, 3);
        size_t from = 0;
        while (from <= all.size()) {
            size_t e = all.find(',', from);
            if (e == std::string::npos)
                e = all.size();
            std::string x = all.substr(from, e - from);
            while (!x.empty() && (x[0] == ' ' || x[0] == '.'))
                x.erase(0, 1);
            if (!x.empty())
                exts.push_back(x);
            from = e + 1;
        }
    }
    bool ok;
    bool got;
    std::string result;
    {
        auto w = std::make_shared<Wait>();
        ui::App* app = ui::makeFilePicker(title, dir, exts, folder, [w](const std::string& p) {
            w->text = p;
            w->ok = true;
        }, context(L)->script);
        ok = runDialog(L, w, app, true);
        got = w->ok;
        result = w->text;
        if (got) // вибрав сам користувач — доступний без files (до закриття)
            perm::grant(nilka::os::appTag(), result, folder);
    }
    if (!ok)
        return luaL_error(L, "interrupted");
    if (got)
        lua_pushlstring(L, result.data(), result.size());
    else
        lua_pushnil(L);
    return 1;
}

int ui_pick_file(lua_State* L) {
    return pickCommon(L, false);
}

int ui_pick_folder(lua_State* L) {
    return pickCommon(L, true);
}

// ui.menu(title, items) -> index | nil — вибір і закриття.
// ui.menu(title, items, fn) — меню лишається відкритим (і на тому ж пункті): на кожен вибір fn(index);
// fn повернула true — закрити. Back закриває. Помилка у fn закриває меню і йде далі.
int ui_menu(lua_State* L) {
    needScreen(L, "ui.menu");
    const char* title = luaL_checkstring(L, 1);
    luaL_checktype(L, 2, LUA_TTABLE);
    const bool keep = lua_isfunction(L, 3);
    const lua_Integer n = luaL_len(L, 2);
    bool ok = true, failed = false;
    int index = 0;
    {
        auto w = std::make_shared<Wait>();
        auto* app = new ui::MenuApp(title);
        ui::MenuApp* a = app;
        for (lua_Integer i = 1; i <= n; i++) {
            lua_geti(L, 2, i);
            const char* s = lua_tostring(L, -1); // без метаметодів — не кидає
            app->add(nullptr, s ? s : "?", [a, w, i, keep] {
                if (keep) {
                    w->pending = int(i);
                } else {
                    w->index = int(i);
                    a->close();
                }
            });
            lua_pop(L, 1);
        }
        if (!keep) {
            ok = runDialog(L, w, app, false);
            index = w->index;
        } else {
            app->setKeepAwake(context(L)->keepAwake);
            openDialog(w, app, false);
            while (!w->done) {
                if (aborted(L)) {
                    closeDialog(w);
                    ok = false;
                    break;
                }
                const int i = w->pending.exchange(0);
                if (!i) {
                    nilka::os::sleepMs(20);
                    continue;
                }
                lua_pushvalue(L, 3);
                lua_pushinteger(L, i);
                if (lua_pcall(L, 1, 1, 0) != LUA_OK) { // повідомлення лишається на стеку
                    closeDialog(w);
                    failed = true;
                    break;
                }
                const bool stop = lua_toboolean(L, -1);
                lua_pop(L, 1);
                context(L)->lastYield = nilka::os::millis();
                if (stop) {
                    closeDialog(w);
                    break;
                }
            }
        }
    }
    if (failed)
        return lua_error(L);
    if (!ok)
        return luaL_error(L, "interrupted");
    if (keep)
        return 0;
    if (index > 0)
        lua_pushinteger(L, index);
    else
        lua_pushnil(L);
    return 1;
}

int ui_input(lua_State* L) {
    needScreen(L, "ui.input");
    const char* title = luaL_checkstring(L, 1);
    const char* def = luaL_optstring(L, 2, "");
    // 3-й: true / "password" — пароль, "plain" — без великої на початку (логіни, адреси), інше — звичайний текст
    ui::TextInput::Mode mode = ui::TextInput::Text;
    if (lua_type(L, 3) == LUA_TSTRING) {
        const char* m = lua_tostring(L, 3);
        if (!strcmp(m, "password"))
            mode = ui::TextInput::Password;
        else if (!strcmp(m, "plain"))
            mode = ui::TextInput::Plain;
        else if (strcmp(m, "text"))
            return luaL_argerror(L, 3, "text, plain or password");
    } else if (lua_toboolean(L, 3)) {
        mode = ui::TextInput::Password;
    }
    bool ok, entered;
    {
        auto w = std::make_shared<Wait>();
        auto* app = new ui::TextInput(title, def, mode, [w](const std::string& s) {
            w->text = s;
            w->ok = true;
        });
        ok = runDialog(L, w, app, true);
        entered = w->ok;
        if (ok && entered)
            lua_pushlstring(L, w->text.data(), w->text.size());
    }
    if (!ok)
        return luaL_error(L, "interrupted");
    if (!entered)
        lua_pushnil(L);
    return 1;
}


// ---------------------------------------------------------------- ui.Menu (примітиви; обгортка — UIMENU нижче)
// Меню як об'єкт, що живе довше за екран: пункти зберігаються тут, open() створює MenuApp, close/Back — закриває,
// open() знову — відкриває заново. Події (activate/menu/show/closed) — у черзі, скрипт забирає wait().
struct LMenu {
    struct Item {
        ui::RcStr icon, text; // спільні з MenuApp і віджетом
        std::shared_ptr<ui::SliderSpec> spec; // лише у повзунка
        bool sep = false;
        bool valued = false; // у тексті після '\t' — значення, задане окремо (umFields)
    };
    std::string title;
    std::vector<Item> items;
    std::vector<Item> shown; // що на екрані під час перебудови
    bool settings = false; // корінь налаштувань (AppManager::openSettings знаходить його в стеку)
    ui::MenuApp* app = nullptr; // під ui::Lock; nullptr — закрито
    // Перебудова відкритого меню (clear + add...): на екран — разом, коли скрипт повернеться чекати подій (menuCommit)
    bool rebuilding = false;
    int selBefore = -1;  // вибір на час clear()
    int selWanted = -2;  // select() до показу або під час перебудови; -2 — не було
    nilka::os::RecursiveMutex mtx; // events
    struct Ev {
        int kind, index, value; // індекс з 1; value — повзунок
    };
    std::vector<Ev> events;
    enum { EV_ACTIVATE = 1, EV_MENU, EV_SHOW, EV_CLOSED, EV_CHANGE, EV_MOVE, EV_MOVE_END }; // MOVE: index -> value
    void push(int kind, int i, int v = 0) {
        std::lock_guard<nilka::os::RecursiveMutex> g(mtx);
        // Повзунок шле значення на кожен клац — у черзі досить останнього (скрипт не відстає)
        if (kind == EV_CHANGE && !events.empty() && events.back().kind == EV_CHANGE && events.back().index == i)
            events.back().value = v;
        else
            events.push_back({kind, i, v});
    }
};

const char* const MENU_META = "nilka.menu";

// Іконка пункту: ім'я ("wifi", "home" — як @icon), шлях картинки ("/...") або сам символ
std::string iconArg(const char* s) {
    if (!s || !*s || *s == '/')
        return s ? s : "";
    if (const char* sym = luart::symbolByName(s))
        return sym;
    return s;
}

std::shared_ptr<LMenu>& lmenu(lua_State* L) {
    return *static_cast<std::shared_ptr<LMenu>*>(luaL_checkudata(L, 1, MENU_META));
}

// ui._menu(title) -> h
int menu_new(lua_State* L) {
    needScreen(L, "ui.Menu");
    const char* title = luaL_checkstring(L, 1);
    auto* p = static_cast<std::shared_ptr<LMenu>*>(lua_newuserdatauv(L, sizeof(std::shared_ptr<LMenu>), 0));
    new (p) std::shared_ptr<LMenu>(std::make_shared<LMenu>());
    (*p)->title = title;
    luaL_setmetatable(L, MENU_META);
    return 1;
}

void menuAddTo(const std::shared_ptr<LMenu>& m, size_t i) {
    const LMenu::Item& it = m->items[i];
    if (it.sep) {
        m->app->separator(it.text);
        return;
    }
    if (!it.spec) {
        m->app->add(it.icon, it.text); // натиснули — спільний обробник (menu_open)
        return;
    }
    std::weak_ptr<LMenu> wm = m;
    m->app->slider(it.icon.c_str(), it.text.c_str(), *it.spec, [wm, i](int v) {
        if (auto m = wm.lock()) { // індекс — з меню (пункти могли зсунутись після remove)
            const int idx = m->app ? m->app->selected() : int(i);
            if (idx >= 0 && idx < int(m->items.size()) && m->items[size_t(idx)].spec)
                m->items[size_t(idx)].spec->value = v; // переживає закриття / відкриття
            m->push(LMenu::EV_CHANGE, idx + 1, v);
        }
    });
}

// Показати перебудоване меню (після clear). Пункти ті самі за видом — міняються лише тексти й значки: вибір і прокрутка
// не збиваються, навіть якщо в цей час крутять. Інакше — заново, але за один кадр. Під ui::Lock
void menuCommit(const std::shared_ptr<LMenu>& m) {
    if (!m->rebuilding)
        return;
    m->rebuilding = false;
    if (!m->app)
        return;
    const int now = m->app->selected(); // -1 — «назад»
    const int want = m->selWanted >= -1 && now == m->selBefore ? m->selWanted : now; // крутили далі — їхній вибір
    bool same = m->shown.size() == m->items.size();
    for (size_t i = 0; same && i < m->items.size(); i++) {
        const LMenu::Item &a = m->shown[i], &b = m->items[i];
        same = a.sep == b.sep && !a.spec == !b.spec && (!a.sep || a.text == b.text) &&
               (!a.spec || (a.spec->min == b.spec->min && a.spec->max == b.spec->max && a.spec->step == b.spec->step &&
                              a.spec->unit == b.spec->unit));
    }
    if (same) {
        for (size_t i = 0; i < m->items.size(); i++) {
            const LMenu::Item& it = m->items[i];
            if (it.sep)
                continue;
            m->app->setIcon(int(i), it.icon);
            m->app->setText(int(i), it.text);
            if (it.spec)
                m->app->setSliderValue(int(i), it.spec->value);
        }
        if (want != now)
            m->app->select(want);
    } else {
        m->app->clear();
        for (size_t i = 0; i < m->items.size(); i++)
            menuAddTo(m, i);
        m->app->select(std::min(want, int(m->items.size()) - 1));
    }
    m->shown.clear();
}

// h:add(icon, text[, valued]) / h:add_sep([text]) -> індекс (з 1)
int menuAdd(lua_State* L, bool sep) {
    auto& m = lmenu(L);
    LMenu::Item it;
    it.sep = sep;
    if (!sep) {
        it.icon = ui::RcStr(iconArg(luaL_optstring(L, 2, "")));
        it.text = ui::RcStr(luaL_checkstring(L, 3));
        it.valued = lua_toboolean(L, 4);
    } else {
        it.text = ui::RcStr(luaL_optstring(L, 2, "")); // підпис групи
    }
    {
        ui::Lock lock;
        if (!m->items.empty() && m->items.back().icon == it.icon)
            it.icon = m->items.back().icon; // у списку значок зазвичай один на всіх
        ui::growBy4(m->items);
        m->items.push_back(std::move(it));
        if (m->app && !m->rebuilding)
            menuAddTo(m, m->items.size() - 1);
    }
    lua_pushinteger(L, lua_Integer(m->items.size()));
    return 1;
}

int menu_add(lua_State* L) {
    return menuAdd(L, false);
}

int menu_add_sep(lua_State* L) {
    return menuAdd(L, true);
}

// h:add_slider(icon, text, min, max, step, value, unit) -> індекс (з 1)
int menu_add_slider(lua_State* L) {
    auto& m = lmenu(L);
    LMenu::Item it;
    it.spec = std::make_shared<ui::SliderSpec>();
    it.icon = ui::RcStr(iconArg(luaL_optstring(L, 2, "")));
    it.text = ui::RcStr(luaL_checkstring(L, 3));
    it.spec->min = int(luaL_checkinteger(L, 4));
    it.spec->max = int(luaL_checkinteger(L, 5));
    it.spec->step = int(luaL_optinteger(L, 6, 1));
    it.spec->value = int(luaL_optinteger(L, 7, it.spec->min));
    it.spec->unit = luaL_optstring(L, 8, "");
    {
        ui::Lock lock;
        ui::growBy4(m->items);
        m->items.push_back(std::move(it));
        if (m->app && !m->rebuilding)
            menuAddTo(m, m->items.size() - 1);
    }
    lua_pushinteger(L, lua_Integer(m->items.size()));
    return 1;
}

// h:set_slider(i, value) — без події "change"
int menu_set_slider(lua_State* L) {
    auto& m = lmenu(L);
    const lua_Integer i = luaL_checkinteger(L, 2);
    const int v = int(luaL_checkinteger(L, 3));
    if (i < 1 || i > lua_Integer(m->items.size()) || !m->items[size_t(i - 1)].spec)
        return luaL_argerror(L, 2, "not a slider");
    ui::Lock lock;
    m->items[size_t(i - 1)].spec->value = v;
    if (m->app && !m->rebuilding)
        m->app->setSliderValue(int(i - 1), v);
    return 0;
}

// h:set(i, icon, text[, valued])
int menu_set(lua_State* L) {
    auto& m = lmenu(L);
    const lua_Integer i = luaL_checkinteger(L, 2);
    const std::string icon = iconArg(luaL_optstring(L, 3, ""));
    const char* text = luaL_checkstring(L, 4);
    if (i < 1 || i > lua_Integer(m->items.size()))
        return luaL_argerror(L, 2, "no such item");
    ui::Lock lock;
    LMenu::Item& it = m->items[size_t(i - 1)];
    it.icon = ui::RcStr(icon);
    it.text = ui::RcStr(text);
    it.valued = lua_toboolean(L, 5);
    if (m->app && !m->rebuilding) { // без змін — меню саме нічого не робить
        m->app->setIcon(int(i - 1), it.icon);
        m->app->setText(int(i - 1), it.text);
    }
    return 0;
}

int menu_set_title(lua_State* L) {
    auto& m = lmenu(L);
    const char* t = luaL_checkstring(L, 2);
    ui::Lock lock;
    m->title = t;
    if (m->app)
        m->app->setTitle(t);
    return 0;
}

int menu_remove(lua_State* L) {
    auto& m = lmenu(L);
    const lua_Integer i = luaL_checkinteger(L, 2);
    if (i < 1 || i > lua_Integer(m->items.size()))
        return 0;
    ui::Lock lock;
    m->items.erase(m->items.begin() + (i - 1));
    if (m->app && !m->rebuilding)
        m->app->remove(int(i - 1));
    return 0;
}

int menu_clear(lua_State* L) {
    auto& m = lmenu(L);
    ui::Lock lock;
    if (m->app && !m->rebuilding) {
        m->rebuilding = true;
        m->selBefore = m->app->selected();
        m->shown = std::move(m->items);
    }
    m->selWanted = -2;
    m->items.clear();
    return 0;
}

// h:select(i)
int menu_select(lua_State* L) {
    auto& m = lmenu(L);
    const lua_Integer i = luaL_checkinteger(L, 2);
    ui::Lock lock;
    if (m->rebuilding)
        m->selWanted = int(i - 1);
    else if (m->app)
        m->app->select(int(i - 1));
    else
        m->selWanted = int(i - 1); // ще не на екрані — menu_open
    return 0;
}

// h:selected() -> i | nil (закрито / «назад»)
int menu_selected(lua_State* L) {
    auto& m = lmenu(L);
    int i = -1;
    {
        ui::Lock lock;
        menuCommit(m);
        if (m->app)
            i = m->app->selected();
    }
    if (i < 0)
        return 0;
    lua_pushinteger(L, i + 1);
    return 1;
}

// h:move(i) — перенесення пункту i (Menu::startMove): події "move", from, to і "move_end"
int menu_move(lua_State* L) {
    auto& m = lmenu(L);
    const lua_Integer i = luaL_checkinteger(L, 2);
    ui::Lock lock;
    menuCommit(m);
    if (!m->app || i < 1 || i > lua_Integer(m->items.size()))
        return 0;
    std::weak_ptr<LMenu> wm = m;
    m->app->startMove(int(i - 1), [wm](int from, int to) {
        if (auto m = wm.lock()) {
            std::swap(m->items[size_t(from)], m->items[size_t(to)]);
            m->push(LMenu::EV_MOVE, from + 1, to + 1);
        }
    }, [wm] {
        if (auto m = wm.lock())
            m->push(LMenu::EV_MOVE_END, 0);
    });
    return 0;
}

// h:open() — показати (події, що лишились з минулого разу, відкидаються)
int menu_open(lua_State* L) {
    tidy(L);
    auto& m = lmenu(L);
    ui::Lock lock;
    if (m->app)
        return 0;
    m->rebuilding = false;
    m->shown.clear();
    m->mtx.lock();
    m->events.clear();
    m->mtx.unlock();
    auto* app = new ui::MenuApp(m->title);
    app->setKeepAwake(context(L)->keepAwake);
    m->app = app;
    for (size_t i = 0; i < m->items.size(); i++)
        menuAddTo(m, i);
    std::weak_ptr<LMenu> wm = m;
    app->setOnActivate([wm](int i) {
        if (auto m = wm.lock())
            m->push(LMenu::EV_ACTIVATE, i + 1);
    });
    app->setOnShow([wm] {
        if (auto m = wm.lock())
            m->push(LMenu::EV_SHOW, 0);
    });
    app->setOnMenu([wm](int i) {
        if (auto m = wm.lock())
            m->push(LMenu::EV_MENU, i + 1);
    });
    app->setOnClose([wm] { // LVGL-таск, під Lock
        if (auto m = wm.lock()) {
            m->app = nullptr;
            m->push(LMenu::EV_CLOSED, 0);
        }
    });
    ui::AppManager::open(app);
    if (m->selWanted >= 0 && m->selWanted < int(m->items.size()))
        app->select(m->selWanted);
    m->selWanted = -2;
    if (m->settings)
        ui::AppManager::markSettings(app);
    return 0;
}

// h:mark_settings() — це меню — корінь налаштувань (жест «налаштування» повертає до нього, а не відкриває ще раз)
int menu_mark_settings(lua_State* L) {
    auto& m = lmenu(L);
    ui::Lock lock;
    m->settings = true;
    if (m->app)
        ui::AppManager::markSettings(m->app);
    return 0;
}

int menu_close(lua_State* L) {
    auto& m = *static_cast<std::shared_ptr<LMenu>*>(luaL_checkudata(L, 1, MENU_META));
    if (!m)
        return 0;
    ui::Lock lock;
    if (m->app) {
        ui::App* a = m->app;
        ui::post([a, m] { // тримає m: скрипт скінчився (menu_gc) — меню однаково треба закрити
            if (m->app == a) // ще відкрите (не закрили Back-ом раніше)
                a->close();
        });
    }
    return 0;
}

int menu_is_open(lua_State* L) {
    auto& m = lmenu(L);
    ui::Lock lock;
    lua_pushboolean(L, m->app != nullptr);
    return 1;
}

// h:wait() -> "activate"|"menu", i | "change", i, value | "show" | "closed" — чекає подію; перервали скрипт — закриває й помилка
int menu_wait(lua_State* L) {
    auto& m = lmenu(L);
    std::shared_ptr<LMenu> keep = m;
    const lua_Integer timeout = luaL_optinteger(L, 2, -1); // мс; минув — "tick"
    if (m->rebuilding) {
        ui::Lock lock;
        menuCommit(m);
    }
    const uint32_t start = nilka::os::millis();
    int kind = 0, index = 0, value = 0, idle = 0;
    for (;;) {
        keep->mtx.lock();
        if (!keep->events.empty()) {
            kind = keep->events.front().kind;
            index = keep->events.front().index;
            value = keep->events.front().value;
            keep->events.erase(keep->events.begin());
        }
        keep->mtx.unlock();
        if (kind)
            break;
        // Після зміни мови / теми: скрипт відкрив усе, що хотів, і чекає — час показати
        if (ui::AppManager::holding()) {
            ui::Lock lock;
            if (keep->app && ui::AppManager::top() == keep->app)
                ui::AppManager::release();
        }
        if (timeout >= 0 && nilka::os::millis() - start >= uint32_t(timeout)) {
            context(L)->lastYield = nilka::os::millis();
            lua_pushstring(L, "tick");
            return 1;
        }
        if (aborted(L)) {
            keep.reset();
            menu_close(L);
            return luaL_error(L, "interrupted");
        }
        nilka::os::sleepMs(20);
        if (NILKA_LITE && ++idle == 10)
            tidy(L); // меню стоїть — час прибрати сміття від його побудови
    }
    context(L)->lastYield = nilka::os::millis();
    static const char* const names[] = {"", "activate", "menu", "show", "closed", "change", "move", "move_end"};
    lua_pushstring(L, names[kind]);
    if (kind == LMenu::EV_CHANGE || kind == LMenu::EV_MOVE) {
        lua_pushinteger(L, index);
        lua_pushinteger(L, value);
        return 3;
    }
    if (kind == LMenu::EV_ACTIVATE || kind == LMenu::EV_MENU) {
        lua_pushinteger(L, index);
        return 2;
    }
    return 1;
}

int menu_gc(lua_State* L) {
    auto* p = static_cast<std::shared_ptr<LMenu>*>(luaL_checkudata(L, 1, MENU_META));
    menu_close(L);
    p->~shared_ptr<LMenu>();
    return 0;
}

void openMenuMeta(lua_State* L) {
    static const luaL_Reg methods[] = {
        {"add", menu_add},
        {"add_sep", menu_add_sep},
        {"move", menu_move},
        {"add_slider", menu_add_slider},
        {"set_slider", menu_set_slider},
        {"set", menu_set},
        {"set_title", menu_set_title},
        {"remove", menu_remove},
        {"clear", menu_clear},
        {"select", menu_select},
        {"selected", menu_selected},
        {"mark_settings", menu_mark_settings},
        {"open", menu_open},
        {"close", menu_close},
        {"is_open", menu_is_open},
        {"wait", menu_wait},
        {nullptr, nullptr},
    };
    luaL_newmetatable(L, MENU_META);
    lua_newtable(L);
    luaL_setfuncs(L, methods, 0);
    lua_setfield(L, -2, "__index");
    lua_pushcfunction(L, menu_gc);
    lua_setfield(L, -2, "__gc");
    lua_pop(L, 1);
}

// ui.pick_number(title, value [, {min=, max=, step=, unit=, help=, preview=}]) -> число | nil (Back)
int ui_pick_number(lua_State* L) {
    needScreen(L, "ui.pick_number");
    const char* title = luaL_checkstring(L, 1);
    ui::NumberSpec s;
    s.value = luaL_checknumber(L, 2);
    if (lua_istable(L, 3)) {
        lua_getfield(L, 3, "min");
        if (lua_isnumber(L, -1)) {
            s.min = lua_tonumber(L, -1);
            s.hasMin = true;
        }
        lua_getfield(L, 3, "max");
        if (lua_isnumber(L, -1)) {
            s.max = lua_tonumber(L, -1);
            s.hasMax = true;
        }
        lua_getfield(L, 3, "step");
        if (lua_isnumber(L, -1))
            s.step = lua_tonumber(L, -1);
        lua_getfield(L, 3, "unit");
        if (const char* u = lua_tostring(L, -1))
            s.unit = u;
        lua_getfield(L, 3, "help");
        if (const char* h = lua_tostring(L, -1))
            s.help = h;
        // preview = "brightness" — яскравість змінюється наживо, поки крутять (без збереження)
        lua_getfield(L, 3, "preview");
        if (const char* p = lua_tostring(L, -1))
            if (strcmp(p, "brightness") == 0)
                s.onChange = [](double v) { ui::setBrightness(int(v), false); };
        lua_pop(L, 6);
    }
    bool ok, picked;
    double v = 0;
    {
        auto w = std::make_shared<Wait>();
        auto val = std::make_shared<double>(0);
        ui::App* app = ui::makeNumberInput(title, s, [w, val](double x) {
            *val = x;
            w->ok = true;
        });
        ok = runDialog(L, w, app, true);
        picked = w->ok;
        v = *val;
    }
    if (!ok)
        return luaL_error(L, "interrupted");
    if (!picked)
        lua_pushnil(L);
    else if (v == double(lua_Integer(v)))
        lua_pushinteger(L, lua_Integer(v));
    else
        lua_pushnumber(L, v);
    return 1;
}

// ui.view_text(title, text) — прочитати довгий текст (тап / Back — закрити)
int ui_view_text(lua_State* L) {
    needScreen(L, "ui.view_text");
    const char* title = luaL_checkstring(L, 1);
    const char* text = luaL_checkstring(L, 2);
    bool ok;
    {
        auto w = std::make_shared<Wait>();
        ok = runDialog(L, w, TextViewerApp::fromText(title, text), false);
    }
    if (!ok)
        return luaL_error(L, "interrupted");
    return 0;
}

// Пароль root з екрана (Lua-таск чекає). true — вірний
bool askRootPassword(lua_State* L, bool& interrupted) {
    needScreen(L, "ui.require_admin");
    interrupted = false;
    bool entered;
    std::string pass;
    {
        auto w = std::make_shared<Wait>();
        auto* app = new ui::TextInput(ui::tr("Root password"), "", ui::TextInput::Password, [w](const std::string& s) {
            w->text = s;
            w->ok = true;
        });
        if (!runDialog(L, w, app, true)) {
            interrupted = true;
            return false;
        }
        entered = w->ok;
        pass = w->text;
    }
    if (!entered)
        return false;
    if (!users::check("root", pass)) {
        nilka::os::sleepMs(1000); // перебір — повільніше
        ui::notify(ui::tr("Wrong password"));
        return false;
    }
    return true;
}

// ui.require_admin(fn, ...) -> true, результати fn | false (скасували / не той пароль). Як pkexec: fn виконується
// від root. Як sudo в консолі: сеанс із sudo або нещодавній пароль (5 хв) — без питань, будь-який застосунок;
// кожен успіх продовжує вікно.
// Застосунок (не /rom) — спершу питання «NAME хоче права адміністратора»: щоразу, без «запам'ятати»
int ui_require_admin(lua_State* L) {
    luaL_checktype(L, 1, LUA_TFUNCTION);
    if (perm::restricted()) {
        needScreen(L, "ui.require_admin");
        const int tag = nilka::os::appTag();
        bool yes = false, checked = false;
        if (perm::canAskOnScreen(tag) &&
            !askOnScreen(L, perm::title(tag), ui::tr("wants administrator rights"), "", yes, checked))
            return luaL_error(L, "interrupted");
        nilka::os::log("[perm] %s: administrator rights %s\n", perm::id(tag).c_str(), yes ? "granted" : "denied");
        if (!yes) {
            lua_pushboolean(L, 0);
            return 1;
        }
    }
    if (!(users::isRoot() || ui::adminGranted())) {
        bool interrupted;
        const bool ok = askRootPassword(L, interrupted);
        if (interrupted)
            return luaL_error(L, "interrupted");
        if (!ok) {
            lua_pushboolean(L, 0);
            return 1;
        }
    }
    if (!users::isRoot())
        ui::grantAdmin(); // запам'ятати / продовжити вікно — як sudo
    const int prev = nilka::os::uid();
    const int nargs = lua_gettop(L) - 1;
    nilka::os::setUid(0);
    const int st = lua_pcall(L, nargs, LUA_MULTRET, 0);
    nilka::os::setUid(prev);
    if (st != LUA_OK)
        return lua_error(L);
    lua_pushboolean(L, 1);
    lua_insert(L, 1);
    return lua_gettop(L);
}

// Обгортка меню на Lua: ui.Menu(title) -> m; m:add(icon, text [, value] [, fn]), m:separator(), m:set(i, {...}),
// m:slider(icon, text, {min, max, step, value, unit}, fn) — fn(m, i, v) на кожну зміну,
// m:set_value(i, v), m:set_title(text), m:remove(i), m:clear(), m:select(i), m:show() — блокує до закриття; m:close();
// m.on_show(m) — відкрили / повернулись; m.on_menu(m, i) — довгий тап. fn(m, i) повертає true — закрити меню.
// m:move(i) — перенесення пункту енкодером / ↑↓ (Menu::startMove): m.on_move(m, from, to) після кожного кроку
// (пункти вже переставлено), m.on_move_end(m) — готово.
// На C, а не на Lua: обгортка на Lua коштувала кожному меню 9 КБ (і ще 10 під час компіляції).
// m — таблиця {h = примітив, items = {fn або false, ...}}; поля on_* і interval ставить скрипт. Тексти пунктів — у примітива,
// таблиця на кожен пункт коштувала б 150 байтів. m:get(i) робить з пункту таблицю {icon=, text=, value=, fn=, slider=, sep=}, і вона
// лишається в items: скрипти кладуть туди своє (m:get(i).key = ...)

// Поля пункту i (аргумент arg) — таблицею на стек: та, що вже є в items (true), або нова. Немає такого — nil
bool umFields(lua_State* L, int arg) {
    luaL_checktype(L, 1, LUA_TTABLE);
    const lua_Integer i = luaL_checkinteger(L, arg);
    lua_getfield(L, 1, "items");
    const int kind = lua_rawgeti(L, -1, i);
    lua_remove(L, -2);
    if (kind == LUA_TTABLE || kind == LUA_TNIL)
        return true;
    const int fn = lua_gettop(L);
    lua_getfield(L, 1, "h");
    const LMenu* m = static_cast<std::shared_ptr<LMenu>*>(luaL_checkudata(L, -1, MENU_META))->get();
    lua_createtable(L, 0, 4);
    if (size_t(i) <= m->items.size()) {
        const LMenu::Item& it = m->items[size_t(i - 1)]; // пункти міняє лише скрипт; move — під час його ж wait()
        const char* text = it.text.c_str();
        const char* tab = it.valued ? strchr(text, '\t') : nullptr;
        if (it.sep) {
            lua_pushboolean(L, 1);
            lua_setfield(L, -2, "sep");
        }
        lua_pushstring(L, it.icon.c_str());
        lua_setfield(L, -2, "icon");
        lua_pushlstring(L, text, tab ? size_t(tab - text) : strlen(text));
        lua_setfield(L, -2, "text");
        if (it.spec) {
            lua_pushinteger(L, it.spec->value);
            lua_setfield(L, -2, "value");
            lua_pushboolean(L, 1);
            lua_setfield(L, -2, "slider");
        } else if (tab) {
            lua_pushstring(L, tab + 1);
            lua_setfield(L, -2, "value");
        }
    }
    if (lua_toboolean(L, fn)) {
        lua_pushvalue(L, fn);
        lua_setfield(L, -2, "fn");
    }
    lua_replace(L, fn);
    lua_settop(L, fn);
    return false;
}

// Те саме, але пункту немає або це роздільник — помилка
bool umItem(lua_State* L, int arg) {
    const bool kept = umFields(L, arg);
    if (lua_istable(L, -1)) {
        const bool sep = lua_getfield(L, -1, "sep") != LUA_TNIL;
        lua_pop(L, 1);
        if (!sep)
            return kept;
    }
    return luaL_error(L, "no such item: %I", luaL_checkinteger(L, arg));
}

// h:fn(...): функція примітива і self.h — на стек (далі аргументи й lua_call)
void umHandle(lua_State* L, lua_CFunction fn) {
    luaL_checktype(L, 1, LUA_TTABLE);
    lua_pushcfunction(L, fn);
    lua_getfield(L, 1, "h");
}

// Значення value до тексту на вершині: text -> "text\tvalue", і чи було воно
void umJoin(lua_State* L, int value) {
    const bool has = !lua_isnil(L, value);
    if (has) {
        lua_pushliteral(L, "\t");
        luaL_tolstring(L, value, nullptr);
        lua_concat(L, 3);
    }
    lua_pushboolean(L, has);
}

// На вершині — i: self.items[i] = fn (на місці from) або false; лишається i
int umKeep(lua_State* L, int from) {
    lua_getfield(L, 1, "items");
    if (lua_toboolean(L, from) && !lua_isfunction(L, from)) { // не функція, а щось, що вміє викликатись
        lua_createtable(L, 0, 1);
        lua_pushvalue(L, from);
        lua_setfield(L, -2, "fn");
    } else if (lua_toboolean(L, from)) {
        lua_pushvalue(L, from);
    } else {
        lua_pushboolean(L, 0);
    }
    lua_rawseti(L, -2, lua_tointeger(L, -3));
    lua_pop(L, 1);
    return 1;
}

void umField(lua_State* L, int it, const char* name, int from) {
    lua_pushvalue(L, from);
    lua_setfield(L, it, name);
}

// m:add(icon, text [, value] [, fn]) -> i
int um_add(lua_State* L) {
    lua_settop(L, 5);
    luaL_checktype(L, 1, LUA_TTABLE);
    luaL_checkstring(L, 3);
    if (lua_isfunction(L, 4) && lua_isnil(L, 5))
        lua_insert(L, 4); // без значення: (icon, text, fn)
    umHandle(L, menu_add);
    lua_pushstring(L, luaL_optstring(L, 2, ""));
    lua_pushvalue(L, 3);
    umJoin(L, 4);
    lua_call(L, 4, 1);
    return umKeep(L, 5);
}

lua_Integer umOpt(lua_State* L, const char* name, lua_Integer def) { // поле таблиці 4; не ціле — типове
    lua_getfield(L, 4, name);
    int ok;
    const lua_Integer v = lua_tointegerx(L, -1, &ok);
    lua_pop(L, 1);
    return ok ? v : def;
}

// m:slider(icon, text, {min=, max=, step=, value=, unit=}, fn) -> i
int um_slider(lua_State* L) {
    lua_settop(L, 5);
    luaL_checkstring(L, 3);
    if (!lua_istable(L, 4)) {
        lua_newtable(L);
        lua_replace(L, 4);
    }
    const lua_Integer min = umOpt(L, "min", 0), v = umOpt(L, "value", min);
    umHandle(L, menu_add_slider);
    lua_pushstring(L, luaL_optstring(L, 2, ""));
    lua_pushvalue(L, 3);
    lua_pushinteger(L, min);
    lua_pushinteger(L, umOpt(L, "max", 100));
    lua_pushinteger(L, umOpt(L, "step", 1));
    lua_pushinteger(L, v);
    if (lua_getfield(L, 4, "unit") == LUA_TNIL) {
        lua_pop(L, 1);
        lua_pushliteral(L, "");
    }
    lua_call(L, 8, 1);
    return umKeep(L, 5);
}

int um_separator(lua_State* L) {
    lua_settop(L, 2);
    umHandle(L, menu_add_sep);
    lua_pushvalue(L, 2);
    lua_call(L, 2, 1);
    lua_pushboolean(L, 0);
    lua_insert(L, 3);
    return umKeep(L, 3);
}

// Поля пункту i (аргумент 2) з таблиці на вершині — показати; kept — вона вже в items, інакше лишити саму функцію
void umShowItem(lua_State* L, bool kept) {
    const int it = lua_gettop(L);
    umHandle(L, menu_set);
    lua_pushvalue(L, 2);
    if (lua_getfield(L, it, "icon") == LUA_TNIL) {
        lua_pop(L, 1);
        lua_pushliteral(L, "");
    }
    lua_getfield(L, it, "value");
    lua_getfield(L, it, "text");
    umJoin(L, lua_gettop(L) - 1);
    lua_remove(L, -3); // value
    lua_call(L, 5, 0);
    if (kept)
        return;
    lua_pushvalue(L, 2);
    lua_getfield(L, it, "fn");
    lua_insert(L, -2);
    umKeep(L, lua_gettop(L) - 1);
}

// m:set(i, {icon=, text=, value=, fn=})
int um_set(lua_State* L) {
    lua_settop(L, 3);
    luaL_checktype(L, 3, LUA_TTABLE);
    bool kept = umItem(L, 2);
    lua_pushnil(L);
    while (lua_next(L, 3)) {
        if (!kept && lua_type(L, -2) == LUA_TSTRING) { // своє поле — таблиця лишається
            const char* k = lua_tostring(L, -2);
            if (strcmp(k, "icon") && strcmp(k, "text") && strcmp(k, "value") && strcmp(k, "fn")) {
                lua_getfield(L, 1, "items");
                lua_pushvalue(L, 4);
                lua_rawseti(L, -2, lua_tointeger(L, 2));
                lua_pop(L, 1);
                kept = true;
            }
        }
        lua_pushvalue(L, -2);
        lua_insert(L, -2);
        lua_settable(L, 4);
    }
    umShowItem(L, kept);
    return 0;
}

int um_set_value(lua_State* L) {
    lua_settop(L, 3);
    const bool kept = umItem(L, 2);
    umField(L, 4, "value", 3);
    lua_getfield(L, 4, "slider");
    const bool slider = lua_toboolean(L, -1);
    lua_pop(L, 1);
    if (!slider) {
        umShowItem(L, kept);
        return 0;
    }
    umHandle(L, menu_set_slider);
    lua_pushvalue(L, 2);
    lua_pushinteger(L, lua_tointeger(L, 3));
    lua_call(L, 3, 0);
    return 0;
}

int um_get(lua_State* L) {
    lua_settop(L, 2);
    if (!umFields(L, 2)) {
        lua_getfield(L, 1, "items");
        lua_pushvalue(L, 3);
        lua_rawseti(L, -2, lua_tointeger(L, 2));
        lua_settop(L, 3);
    }
    return 1;
}

int um_count(lua_State* L) {
    lua_getfield(L, 1, "items");
    lua_pushinteger(L, lua_Integer(lua_rawlen(L, -1)));
    return 1;
}

// Метод без своєї роботи: те саме в примітива, аргументи як є
template <lua_CFunction FN>
int um_pass(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    lua_getfield(L, 1, "h");
    lua_replace(L, 1);
    return FN(L);
}

int um_remove(lua_State* L) {
    const lua_Integer i = luaL_checkinteger(L, 2);
    lua_settop(L, 2);
    lua_getfield(L, 1, "items");
    const lua_Integer n = lua_Integer(lua_rawlen(L, 3));
    if (i < 1 || i > n)
        return 0;
    umHandle(L, menu_remove);
    lua_pushvalue(L, 2);
    lua_call(L, 2, 0);
    for (lua_Integer k = i; k <= n; k++) {
        lua_rawgeti(L, 3, k + 1); // останній — nil
        lua_rawseti(L, 3, k);
    }
    return 0;
}

int um_clear(lua_State* L) {
    lua_settop(L, 1);
    umHandle(L, menu_clear);
    lua_call(L, 1, 0);
    lua_newtable(L);
    lua_setfield(L, 1, "items");
    return 0;
}

// fn(self, a, b), якщо fn (місце на стеку) є; a, b = 0 — без них. Повертає, чи функція дала true
bool umFn(lua_State* L, int fn, int a = 0, int b = 0) {
    if (!lua_toboolean(L, fn))
        return false;
    lua_pushvalue(L, fn);
    lua_pushvalue(L, 1);
    if (a)
        lua_pushvalue(L, a);
    if (b)
        lua_pushvalue(L, b);
    lua_call(L, 1 + (a != 0) + (b != 0), 1);
    const bool yes = lua_isboolean(L, -1) && lua_toboolean(L, -1);
    lua_pop(L, 1);
    return yes;
}

void umCall(lua_State* L, const char* name, int a = 0, int b = 0) { // self[name], якщо є
    lua_getfield(L, 1, name);
    umFn(L, lua_gettop(L), a, b);
    lua_pop(L, 1);
}

// Події меню до закриття. Стек: 1 — self, далі "подія", i, v
int umLoop(lua_State* L) {
    bool armed = false; // on_tick можна поставити / прибрати будь-коли
    uint32_t next = 0;
    for (;;) {
        lua_settop(L, 1);
        lua_getfield(L, 1, "on_tick");
        if (!lua_toboolean(L, -1)) {
            armed = false;
        } else if (!armed) {
            lua_getfield(L, 1, "interval");
            next = nilka::os::millis() + uint32_t(luaL_optnumber(L, -1, 1000));
            armed = true;
        }
        lua_settop(L, 1);
        umHandle(L, menu_wait);
        if (armed)
            lua_pushinteger(L, std::max<int32_t>(0, int32_t(next - nilka::os::millis())));
        lua_call(L, armed ? 2 : 1, 3);
        const char* ev = lua_tostring(L, 2);
        const auto is = [ev](const char* s) { return strcmp(ev, s) == 0; };
        if (is("closed"))
            return 0;
        if (is("tick")) {
            armed = false;
            umCall(L, "on_tick");
        } else if (is("show")) {
            umCall(L, "on_show");
        } else if (is("menu")) {
            umCall(L, "on_menu", 3);
        } else if (is("move_end")) {
            umCall(L, "on_move_end");
        } else {
            lua_getfield(L, 1, "items"); // 5
            const lua_Integer i = lua_tointeger(L, 3), v = lua_tointeger(L, 4);
            if (is("move")) {
                lua_rawgeti(L, 5, i);
                lua_rawgeti(L, 5, v);
                lua_rawseti(L, 5, i);
                lua_rawseti(L, 5, v);
                umCall(L, "on_move", 3, 4);
            } else if (lua_rawgeti(L, 5, i) != LUA_TNIL) { // 6
                const bool change = is("change");
                if (lua_istable(L, 6)) {
                    if (change)
                        umField(L, 6, "value", 4);
                    lua_getfield(L, 6, "fn");
                    lua_replace(L, 6);
                }
                if (umFn(L, 6, 3, change ? 4 : 0)) {
                    umHandle(L, menu_close);
                    lua_call(L, 1, 0);
                }
            }
        }
    }
}

int um_show(lua_State* L) {
    lua_settop(L, 1);
    luaL_checktype(L, 1, LUA_TTABLE);
    lua_getfield(L, 1, "settings");
    if (lua_toboolean(L, -1)) {
        umHandle(L, menu_mark_settings);
        lua_call(L, 1, 0);
    }
    lua_settop(L, 1);
    umHandle(L, menu_open);
    lua_call(L, 1, 0);
    lua_pushcfunction(L, umLoop);
    lua_pushvalue(L, 1);
    if (lua_pcall(L, 1, 0, 0) == LUA_OK)
        return 0;
    umHandle(L, menu_close);
    lua_call(L, 1, 0);
    return lua_error(L); // текст помилки — на вершині
}

// ui.Menu(title) -> m; метатаблиця — upvalue
int ui_Menu(lua_State* L) {
    lua_settop(L, 1);
    lua_createtable(L, 0, 6);
    lua_pushcfunction(L, menu_new);
    lua_pushvalue(L, 1);
    lua_call(L, 1, 1);
    lua_setfield(L, 2, "h");
    lua_newtable(L);
    lua_setfield(L, 2, "items");
    lua_pushvalue(L, lua_upvalueindex(1));
    lua_setmetatable(L, 2);
    return 1;
}

// ui.config([script]) -> changed — екран налаштувань @config (rom/lua/appconfig.lua); свої — config перечитано
int ui_config(lua_State* L) {
    lua_settop(L, 1);
    lua_getglobal(L, "require");
    lua_pushliteral(L, "appconfig");
    lua_call(L, 1, 1);
    lua_getfield(L, 2, "edit");
    lua_pushvalue(L, 1);
    lua_call(L, 1, 1);
#if NILKA_LITE // модуль екрана — 16 КБ, а відкривають його раз
    if (lua_getglobal(L, "package") == LUA_TTABLE && lua_getfield(L, -1, "loaded") == LUA_TTABLE) {
        lua_pushnil(L);
        lua_setfield(L, -2, "appconfig");
    }
    lua_settop(L, 3);
    lua_pushnil(L);
    lua_replace(L, 2);
    lua_gc(L, LUA_GCCOLLECT);
#endif
    lua_pushcfunction(L, sys_reload_config);
    lua_pushvalue(L, 1);
    lua_call(L, 1, 0);
    return 1; // changed
}

const char* const UIMENU_FIELDS[] = {"Menu", "config", nullptr};

int loadUiMenu(lua_State* L) {
    static const luaL_Reg methods[] = {
        {"add", um_add}, {"slider", um_slider}, {"separator", um_separator}, {"set", um_set}, {"set_value", um_set_value},
        {"set_title", um_pass<menu_set_title>}, {"get", um_get}, {"count", um_count}, {"remove", um_remove}, {"clear", um_clear},
        {"select", um_pass<menu_select>}, {"move", um_pass<menu_move>}, {"selected", um_pass<menu_selected>},
        {"close", um_pass<menu_close>}, {"is_open", um_pass<menu_is_open>}, {"show", um_show}, {nullptr, nullptr},
    };
    lua_createtable(L, 0, 2); // поля ui (lazyFields)
    luaL_newlib(L, methods);
    lua_pushvalue(L, -1);
    lua_setfield(L, -2, "__index");
    lua_pushcclosure(L, ui_Menu, 1);
    lua_setfield(L, -2, "Menu");
    lua_pushcfunction(L, ui_config);
    lua_setfield(L, -2, "config");
    return 1;
}

// ---------------------------------------------------------------- statusbar

const char* const SB_META = "nilka.statusbar";

int* sbId(lua_State* L) {
    return static_cast<int*>(luaL_checkudata(L, 1, SB_META));
}

int sb_add(lua_State* L) {
    needScreen(L, "statusbar.add");
    const char* t = luaL_checkstring(L, 1);
    static const char* const aligns[] = {"left", "center", "right", nullptr};
    const int a = luaL_checkoption(L, 2, "right", aligns);
    int* id = static_cast<int*>(lua_newuserdatauv(L, sizeof(int), 0));
    *id = 0;
    luaL_setmetatable(L, SB_META);
    {
        ui::Lock lock;
        *id = ui::statusbar::add(t, ui::statusbar::Align(a));
    }
    return 1;
}

int sb_set(lua_State* L) {
    int* id = sbId(L);
    const char* t = luaL_checkstring(L, 2);
    ui::Lock lock;
    ui::statusbar::setText(*id, t);
    return 0;
}

int sb_remove(lua_State* L) {
    int* id = sbId(L);
    if (*id) {
        ui::Lock lock;
        ui::statusbar::remove(*id);
        *id = 0;
    }
    return 0;
}

void openStatusbar(lua_State* L) {
    static const luaL_Reg methods[] = {
        {"set", sb_set},
        {"remove", sb_remove},
        {nullptr, nullptr},
    };
    luaL_newmetatable(L, SB_META);
    lua_newtable(L);
    luaL_setfuncs(L, methods, 0);
    lua_setfield(L, -2, "__index");
    lua_pushcfunction(L, sb_remove);
    lua_setfield(L, -2, "__gc"); // кінець скрипта (lua_close) — прибрати з статусбару
    lua_pop(L, 1);

    static const luaL_Reg fns[] = {
        {"add", sb_add},
        {nullptr, nullptr},
    };
    lua_newtable(L);
    luaL_setfuncs(L, fns, 0);
    statusbarHost(L);
    lua_setglobal(L, "statusbar");
}

#else // без екрана: екрана немає — повідомлення в термінал скрипта, діалоги — помилка

void headlessPrint(lua_State* L, const std::string& s) {
    Context* ctx = context(L);
    if (ctx && ctx->out)
        ctx->out->print(s + "\n");
    else
        nilka::os::log("[lua] %s\n", s.c_str());
}

int ui_notify(lua_State* L) {
    headlessPrint(L, luaL_checkstring(L, 1));
    return 0;
}

int ui_alert(lua_State* L) {
    const std::string title = luaL_checkstring(L, 1);
    const char* text = luaL_optstring(L, 2, "");
    headlessPrint(L, *text ? title + ": " + text : title);
    return 0;
}

int ui_noScreen(lua_State* L) {
    return luaL_error(L, "no screen on this device");
}

#define ui_ask ui_noScreen
#define ui_pick_file ui_noScreen
#define ui_pick_folder ui_noScreen
#define ui_menu ui_noScreen
#define ui_input ui_noScreen
#define ui_pick_color ui_noScreen

int sb_noop(lua_State* L) {
    lua_newtable(L); // w:set / w:remove — нічого не роблять
    lua_pushcfunction(L, [](lua_State*) { return 0; });
    lua_setfield(L, -2, "set");
    lua_pushcfunction(L, [](lua_State*) { return 0; });
    lua_setfield(L, -2, "remove");
    return 1;
}

void openStatusbar(lua_State* L) {
    lua_newtable(L);
    lua_pushcfunction(L, sb_noop);
    lua_setfield(L, -2, "add");
    lua_setglobal(L, "statusbar");
}
#endif

void lib(lua_State* L, const char* name, const luaL_Reg* fns) {
    lua_newtable(L);
    luaL_setfuncs(L, fns, 0);
    lua_setglobal(L, name);
}

} // namespace

namespace {
const char* const SERVICE_FIELDS[] = {"set_status", "list", "all", "info", "start", "stop", "restart", "enable", "disable", "add",
                                      "remove", "set_restart", "reload", "wait_stopped", nullptr};

int loadService(lua_State* L) {
    static const luaL_Reg fns[] = {
        {"set_status", svc_set_status},
        {"list", svc_list},
        {"all", svc_all},
        {"info", svc_info},
        {"start", svcAction<svcStart>},
        {"stop", svcAction<svcStop>},
        {"restart", svcAction<svcRestart>},
        {"enable", svc_enable},
        {"disable", svc_disable},
        {"add", svc_add},
        {"remove", svcAction<svcRemove>},
        {"set_restart", svc_set_restart},
        {"reload", svc_reload},
        {"wait_stopped", svc_wait_stopped},
        {nullptr, nullptr},
    };
    // Захист — ще в закритому оточенні: там service — ця таблиця
    lua_getglobal(L, "service");
    luaL_newlib(L, fns);
    lua_pushvalue(L, -1);
    lua_setglobal(L, "service");
    protectModule(L, "service");
    lua_insert(L, -2);
    lua_setglobal(L, "service");
    return 1;
}
} // namespace

void openService(lua_State* L) {
    if (lua_getglobal(L, "service") == LUA_TTABLE) {
        lua_pushcfunction(L, svc_stopping);
        lua_setfield(L, -2, "stopping");
        lazyFields(L, SERVICE_FIELDS, loadService);
    }
    lua_pop(L, 1);
}

// ---------------------------------------------------------------- prefs
// Енергонезалежні налаштування «простір/ключ -> рядок» (NVS; простір і ключ до 15 символів)

// prefs.get(ns, key [, default]) -> рядок або default (nil)
// Паролі WiFi (wifi/p<хеш SSID>) і ключі хоста SSH бачить лише root
bool secretPref(const char* ns, const char* key) {
    if (users::isRoot())
        return false;
    return (strcmp(ns, "wifi") == 0 &&
            ((key[0] == 'p' && isxdigit((unsigned char)key[1])) || strcmp(key, "appass") == 0)) ||
           (strcmp(ns, "ssh") == 0 && strcmp(key, "enabled") != 0);
}

int prefs_get(lua_State* L) {
    const char* ns = luaL_checkstring(L, 1);
    const char* key = luaL_checkstring(L, 2);
    if (secretPref(ns, key))
        return luaL_error(L, "prefs.get: permission denied (need root)");
    if (!nilka::prefs::has(ns, key)) {
        lua_settop(L, 3);
        return 1;
    }
    {
        const std::string v = nilka::prefs::getString(ns, key);
        lua_pushlstring(L, v.data(), v.size());
    }
    return 1;
}

// prefs.set(ns, key, value) -> bool (value — рядок або число)
int prefs_set(lua_State* L) {
    const char* ns = luaL_checkstring(L, 1);
    const char* key = luaL_checkstring(L, 2);
    size_t n;
    const char* v = luaL_tolstring(L, 3, &n);
    lua_pushboolean(L, nilka::prefs::putString(ns, key, std::string(v, n)));
    return 1;
}

int prefs_remove(lua_State* L) {
    const char* ns = luaL_checkstring(L, 1);
    const char* key = luaL_checkstring(L, 2);
    lua_pushboolean(L, nilka::prefs::remove(ns, key));
    return 1;
}

// prefs.clear(ns) — увесь простір
int prefs_clear(lua_State* L) {
    lua_pushboolean(L, nilka::prefs::clear(luaL_checkstring(L, 1)));
    return 1;
}

// prefs.list([ns]) -> {{ns=, key=, value=}, ...}; без ns — усі простори (і системні ESP-IDF: nvs.net80211, phy...)
int prefs_list(lua_State* L) {
    const char* ns = luaL_optstring(L, 1, nullptr);
    {
        const std::vector<nilka::prefs::Item> v = nilka::prefs::list(ns);
        lua_createtable(L, int(v.size()), 0);
        for (size_t i = 0; i < v.size(); i++) {
            lua_createtable(L, 0, 3);
            setField(L, "ns", v[i].ns.c_str());
            setField(L, "key", v[i].key.c_str());
            if (secretPref(v[i].ns.c_str(), v[i].key.c_str()))
                lua_pushliteral(L, "******");
            else
                lua_pushlstring(L, v[i].value.data(), v[i].value.size());
            lua_setfield(L, -2, "value");
            lua_rawseti(L, -2, lua_Integer(i + 1));
        }
    }
    return 1;
}

// prefs.spaces() -> {"clock", "wifi", ...} — імена просторів за абеткою
int prefs_spaces(lua_State* L) {
    {
        std::vector<std::string> names;
        for (const nilka::prefs::Item& i : nilka::prefs::list())
            if (std::find(names.begin(), names.end(), i.ns) == names.end())
                names.push_back(i.ns);
        std::sort(names.begin(), names.end());
        lua_createtable(L, int(names.size()), 0);
        for (size_t i = 0; i < names.size(); i++) {
            lua_pushstring(L, names[i].c_str());
            lua_rawseti(L, -2, lua_Integer(i + 1));
        }
    }
    return 1;
}

namespace {

void openSys(lua_State* L) {
    static const luaL_Reg sys[] = {
        {"millis", sys_millis},
        {"sleep", sys_sleep},
        {"log", sys_log},
        {"version", sys_version},
        {"board", sys_board},
        {"info", sys_info},
        {"reboot", sys_reboot},
        {"env", sys_env},
        {"screenshot", sys_screenshot},
        {"heap", sys_heap},
        {"tasks", sys_tasks},
        {"inputs", sys_inputs},
        {"audio", sys_audio},
        {"syslog", sys_syslog},
        {"has", sys_has},
        {"capabilities", sys_capabilities},
        {"manifest", sys_manifest},
        {"app_config", sys_app_config},
        {"set_app_config", sys_set_app_config},
        {"reload_config", sys_reload_config},
        {nullptr, nullptr},
    };
    lib(L, "sys", sys);
}

void openFs(lua_State* L) {
    static const luaL_Reg fsl[] = {
        {"list", fs_list},
        {"zip_list", fs_zip_list},
        {"unzip", fs_unzip},
        {"exists", fs_exists},
        {"is_dir", fs_isdir},
        {"size", fs_size},
        {"mkdir", fs_mkdir},
        {"remove", fs_remove},
        {"remove_all", fs_remove_all},
        {"rename", fs_rename},
        {"path", fs_path},
        {"cwd", fs_cwd},
        {"data_dir", fs_data_dir},
        {"cache_dir", fs_cache_dir},
        {"app_dir", fs_app_dir},
        {"temp_path", fs_temp_path},
        {"temp_file", fs_temp_file},
        {"temp_dir", fs_temp_dir},
        {"random_name", fs_random_name},
        {"info", fs_info},
        {"home", fs_home},
        {"set_home", fs_set_home},
        {nullptr, nullptr},
    };
    lib(L, "fs", fsl);
}

void openWifi(lua_State* L) {
    static const luaL_Reg wifil[] = {
        {"state", wifi_state},
        {"ip", wifi_ip},
        {"ssid", wifi_ssid},
        {"rssi", wifi_rssi},
        {"enabled", wifi_enabled},
        {"set_enabled", wifi_set_enabled},
        {"scan", wifi_scan},
        {"connect", wifi_connect},
        {"disconnect", wifi_disconnect},
        {"forget", wifi_forget},
        {"hostname", wifi_hostname},
        {"set_hostname", wifi_set_hostname},
        {"txpower", wifi_txpower},
        {"set_txpower", wifi_set_txpower},
        {"mac", wifi_mac},
        {"status", wifi_status},
        {"scan_start", wifi_scan_start},
        {"scan_result", wifi_scan_result},
        {"saved", wifi_saved},
        {"last_error", wifi_last_error},
        {"default_hostname", wifi_default_hostname},
        {"hold", wifi_hold},
        {"setup", wifi_setup},
        {"set_setup", wifi_set_setup},
        {"set_fallback", wifi_set_fallback},
        {"set_setup_password", wifi_set_setup_password},
        {nullptr, nullptr},
    };
    lib(L, "wifi", wifil);
}

void openBattery(lua_State* L) {
    static const luaL_Reg batl[] = {
        {"level", bat_level}, {"usb", bat_usb}, {"computer", bat_computer}, {"mv", bat_mv}, {"status", bat_status}, {nullptr, nullptr},
    };
    lib(L, "battery", batl);
    lua_getglobal(L, "battery");
    lua_pushboolean(L, nilka::battery::level() >= 0 || nilka::battery::external());
    lua_setfield(L, -2, "available");
    lua_pop(L, 1);
}

void openTime(lua_State* L) {
    static const luaL_Reg timel[] = {
        {"now", time_now}, {"synced", time_synced}, {"sync", time_sync}, {"zone", time_zone},
        {"set_zone", time_set_zone}, {"zones", time_zones}, {nullptr, nullptr},
    };
    lib(L, "time", timel);
}

void openPrefs(lua_State* L) {
    static const luaL_Reg prefsl[] = {
        {"get", prefs_get},
        {"set", prefs_set},
        {"remove", prefs_remove},
        {"clear", prefs_clear},
        {"list", prefs_list},
        {"spaces", prefs_spaces},
        {nullptr, nullptr},
    };
    lib(L, "prefs", prefsl);
}

void openUi(lua_State* L) {
    static const luaL_Reg uil[] = {
        {"alert", ui_alert},
        {"ask", ui_ask},
        {"pick_file", ui_pick_file},
        {"pick_folder", ui_pick_folder},
        {"notify", ui_notify},
        {"menu", ui_menu},
        {"input", ui_input},
        {"pick_color", ui_pick_color},
        {"tr", ui_tr},
#if NILKA_HAS_DISPLAY
        {"_menu", menu_new},
        {"pick_number", ui_pick_number},
        {"view_text", ui_view_text},
        {"require_admin", ui_require_admin},
        {"console", ui_console},
#endif
        {nullptr, nullptr},
    };
    lib(L, "ui", uil);
#if NILKA_HAS_DISPLAY
    openMenuMeta(L);
    openSystemUi(L);
    lua_getglobal(L, "ui");
    lazyFields(L, UIMENU_FIELDS, loadUiMenu);
    lua_pop(L, 1);
#endif
    openTextUi(L);
}

} // namespace

extern const Module CORE_MODULES[];
const Module CORE_MODULES[] = {
    {"sys", openSys}, {"fs", openFs}, {"wifi", openWifi}, {"battery", openBattery}, {"time", openTime}, {"prefs", openPrefs},
    {"ui", openUi}, {"statusbar", openStatusbar}, {nullptr, nullptr},
};

} // namespace luart
