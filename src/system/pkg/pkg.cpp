#include "pkg.h"

#include <ctype.h>

#include <algorithm>
#include <cstring>
#include <functional>

#include <lua.hpp>
#include <nilka.h>

#include "system/caps.h"
#include "system/perm.h"
#include "system/users.h"
#include "system/lua/lang.h"
#include "system/lua/manifest.h"
#include "system/lua/pool.h"
#include "system/lua/runtime.h"
#include "system/shell/shell.h"
#include "system/svc.h"
#include "zip.h"

namespace pkg {

namespace {

namespace fs = nilka::fs;
namespace os = nilka::os;

// Тека робочого столу для ярликів пакетів
constexpr const char* DESKTOP_FOLDER = "Apps";
constexpr const char* NAME_FILE = ".name"; // назва теки стола на екрані (apps/desktop)

struct ServiceDef {
    std::string name, script, restart = "no", desc, user = users::SERVICE_USER;
    std::vector<std::string> args;
    bool enabled = true, screen = false, mic = false;
};

// Поля install.lua (те, що бачить менеджер без виконання хуків)
struct Meta : Info {
    std::vector<std::string> desktop;
    std::vector<std::string> desklets, applets; // віджети стола / статусбару: ярлики в каталогах share/desklets|applets
    std::vector<ServiceDef> services;
    std::vector<perm::Provide> provides;
    bool hasInstall = false, hasUpgrade = false;
};

class LogOut : public shell::Output {
public:
    void write(const char* s, size_t n) override {
        for (size_t i = 0; i < n; i++) {
            if (s[i] == '\n') {
                os::log("[pkg] %s\n", line.c_str());
                line.clear();
            } else {
                line += s[i];
            }
        }
    }
    ~LogOut() override {
        if (!line.empty())
            os::log("[pkg] %s\n", line.c_str());
    }

private:
    std::string line;
};

os::RecursiveMutex& mtx() {
    static os::RecursiveMutex m;
    return m;
}

struct Guard {
    Guard() {
        mtx().lock();
    }
    ~Guard() {
        mtx().unlock();
    }
};

bool fail(std::string* err, const std::string& s) {
    if (err)
        *err = s;
    return false;
}

void mkdirs(const std::string& dir) {
    if (dir.empty() || dir == "/")
        return;
    fs::Entry e;
    if (fs::stat(dir, e))
        return;
    mkdirs(fs::parent(dir));
    fs::mkdir(dir);
}

bool validName(const std::string& n) {
    if (n.empty() || n.size() > 32)
        return false;
    for (char c : n)
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.'))
            return false;
    return n[0] != '.' && n.back() != '.'; // "gps." на FAT — та сама тека, що й "gps"
}

std::string dbFile(const std::string& name, const char* ext) {
    return fs::join(DB, name + ext);
}

bool readText(const std::string& path, std::string& out) {
    const os::NoAppTag sys; // облік у /var читає й застосунок (pkg.list)
    FILE* f = fs::open(path, "rb");
    if (!f)
        return false;
    out.clear();
    char b[512];
    size_t n;
    while ((n = fread(b, 1, sizeof(b), f)) > 0)
        out.append(b, n);
    fclose(f);
    return true;
}

bool writeText(const std::string& path, const std::string& s) {
    mkdirs(fs::parent(path));
    FILE* f = fs::open(path, "wb");
    if (!f)
        return false;
    bool ok = fwrite(s.data(), 1, s.size(), f) == s.size();
    ok = fclose(f) == 0 && ok;
    return ok;
}

bool writeLines(const std::string& path, const std::vector<std::string>& list) {
    FILE* f = fs::open(path, "wb");
    if (!f)
        return false;
    bool ok = true;
    for (const std::string& s : list)
        ok = ok && fprintf(f, "%s\n", s.c_str()) > 0;
    return fclose(f) == 0 && ok;
}

// Записи пакета з бази — по одному, а не всі в пам'яті
void eachRecord(const std::string& name, const std::function<void(const std::string&)>& fn) {
    FILE* f = fs::open(dbFile(name, ".list"), "rb");
    if (!f)
        return;
    std::string l;
    try {
        for (;;) {
            const int c = fgetc(f);
            if (c != '\n' && c != EOF) {
                l += char(c);
                continue;
            }
            while (!l.empty() && (l.back() == '\r' || l.back() == ' '))
                l.pop_back();
            if (!l.empty())
                fn(l);
            l.clear();
            if (c == EOF)
                break;
        }
    } catch (...) {
        fclose(f);
        throw;
    }
    fclose(f);
}

std::vector<std::string> lines(const std::string& s) {
    std::vector<std::string> out;
    size_t p = 0;
    while (p < s.size()) {
        size_t e = s.find('\n', p);
        if (e == std::string::npos)
            e = s.size();
        std::string l = s.substr(p, e - p);
        while (!l.empty() && (l.back() == '\r' || l.back() == ' '))
            l.pop_back();
        if (!l.empty())
            out.push_back(l);
        p = e + 1;
    }
    return out;
}

// ---------------------------------------------------------------- поля install.lua (пісочниця)

// Рядок поля (рядок або {en=, uk=} — за мовою системи); таблиця на -1
const char* rawStr(lua_State* L, const char* key) {
    lua_pushstring(L, key);
    lua_rawget(L, -2);
    const char* r = nullptr;
    if (lua_type(L, -1) == LUA_TSTRING || lua_type(L, -1) == LUA_TNUMBER) {
        r = lua_tostring(L, -1);
    } else if (lua_istable(L, -1)) {
        lua_pushstring(L, luart::langCode());
        lua_rawget(L, -2);
        if (!lua_isstring(L, -1)) {
            lua_pop(L, 1);
            lua_pushstring(L, "en");
            lua_rawget(L, -2);
        }
        r = lua_isstring(L, -1) ? lua_tostring(L, -1) : nullptr;
        lua_remove(L, -2); // значення лишається на стеку (рядок живий)
    }
    return r; // значення поля лишається на стеку: викликач робить lua_pop(1)
}

void strList(lua_State* L, const char* key, std::vector<std::string>& out) {
    lua_pushstring(L, key);
    lua_rawget(L, -2);
    if (lua_type(L, -1) == LUA_TSTRING) {
        out.push_back(lua_tostring(L, -1));
    } else if (lua_istable(L, -1)) {
        const lua_Integer n = lua_Integer(lua_rawlen(L, -1));
        for (lua_Integer i = 1; i <= n; i++) {
            lua_rawgeti(L, -1, i);
            if (lua_isstring(L, -1))
                out.push_back(lua_tostring(L, -1));
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);
}

bool rawFunc(lua_State* L, const char* key) {
    lua_pushstring(L, key);
    lua_rawget(L, -2);
    const bool f = lua_isfunction(L, -1);
    lua_pop(L, 1);
    return f;
}

// Захищено (lua_pcall): таблиця на 1, Meta* — upvalue
int extractMeta(lua_State* L) {
    Meta* m = static_cast<Meta*>(lua_touserdata(L, lua_upvalueindex(1)));
    lua_settop(L, 1);
    struct F {
        const char* key;
        std::string Meta::*field;
    };
    static const F fields[] = {{"name", &Meta::name},     {"version", &Meta::version}, {"title", &Meta::title},
                               {"desc", &Meta::desc},     {"author", &Meta::author},   {"main", &Meta::main},
                               {"root", &Meta::root}};
    for (const F& f : fields) {
        if (const char* v = rawStr(L, f.key))
            m->*f.field = v;
        lua_pop(L, 1);
    }
    strList(L, "depends", m->depends);
    strList(L, "requires", m->needs);
    strList(L, "desktop", m->desktop);
    strList(L, "desklets", m->desklets);
    strList(L, "applets", m->applets);
    m->hasInstall = rawFunc(L, "install");
    m->hasUpgrade = rawFunc(L, "upgrade");
    m->hasRemoveHook = rawFunc(L, "remove");
    lua_pushstring(L, "services");
    lua_rawget(L, 1);
    if (lua_istable(L, -1)) {
        const lua_Integer n = lua_Integer(lua_rawlen(L, -1));
        for (lua_Integer i = 1; i <= n; i++) {
            lua_rawgeti(L, -1, i);
            if (lua_istable(L, -1)) {
                m->services.emplace_back();
                ServiceDef& s = m->services.back();
                const char* v;
                if ((v = rawStr(L, "name")))
                    s.name = v;
                lua_pop(L, 1);
                if ((v = rawStr(L, "script")))
                    s.script = v;
                lua_pop(L, 1);
                if ((v = rawStr(L, "restart")))
                    s.restart = v;
                lua_pop(L, 1);
                if ((v = rawStr(L, "desc")))
                    s.desc = v;
                lua_pop(L, 1);
                if ((v = rawStr(L, "user")))
                    s.user = v;
                lua_pop(L, 1);
                lua_pushstring(L, "screen");
                lua_rawget(L, -2);
                s.screen = lua_toboolean(L, -1);
                lua_pop(L, 1);
                lua_pushstring(L, "mic");
                lua_rawget(L, -2);
                s.mic = lua_toboolean(L, -1);
                lua_pop(L, 1);
                lua_pushstring(L, "enabled");
                lua_rawget(L, -2);
                if (lua_isboolean(L, -1))
                    s.enabled = lua_toboolean(L, -1);
                lua_pop(L, 1);
                lua_pushstring(L, "args");
                lua_rawget(L, -2);
                if (lua_type(L, -1) == LUA_TSTRING) {
                    s.args = luart::splitArgs(lua_tostring(L, -1));
                    lua_pop(L, 1);
                } else {
                    lua_pop(L, 1);
                    strList(L, "args", s.args);
                }
            }
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);
    return 0;
}

// Оточення install.lua (нова таблиця на стек): без ФС, load, require, os, io
void pushSandbox(lua_State* L) {
    lua_newtable(L);
    static const char* const SAFE[] = {"pairs", "ipairs", "next", "select", "tostring", "tonumber", "type", "error",
                                       "assert", "pcall", "rawget", "rawset", "rawlen", "rawequal", "setmetatable",
                                       "getmetatable", "string", "table", "math", "_VERSION"};
    for (const char* k : SAFE) {
        lua_getglobal(L, k);
        lua_setfield(L, -2, k);
    }
}

// Поля читаються й для чужого архіву, якого ніхто не запускав: нескінченний цикл не повинен підвісити пристрій
void stopLoop(lua_State* L, lua_Debug*) {
    lua_sethook(L, stopLoop, LUA_MASKCOUNT, 1); // pcall у циклі зловив би помилку: далі — на кожній інструкції
    luaL_error(L, "install.lua: too slow");
}

int l_identity(lua_State* L) {
    lua_settop(L, 1);
    return 1;
}

// Стан лише з тим, що потрібне пісочниці: ~5 КБ замість ~16 повного (luart::open)
lua_State* openLight(luart::Pool& pool) {
    lua_State* L = lua_newstate(luart::Pool::alloc, &pool);
    if (!L)
        return nullptr;
    luaL_requiref(L, "_G", luaopen_base, 1);
    luaL_requiref(L, "string", luaopen_string, 1);
    luaL_requiref(L, "table", luaopen_table, 1);
    luaL_requiref(L, "math", luaopen_math, 1);
    lua_settop(L, 0);
    return L;
}

bool loadMeta(const std::string& code, Meta& m, std::string* err) {
    luart::Pool pool;
    lua_State* L = openLight(pool);
    if (!L)
        return fail(err, "out of memory");
    lua_sethook(L, stopLoop, LUA_MASKCOUNT, 5000000);
    pushSandbox(L);
    lua_pushcfunction(L, l_identity);
    lua_setfield(L, -2, "_");
    bool ok = false;
    std::string e;
    if (luaL_loadbufferx(L, code.data(), code.size(), "=install.lua", "t") == LUA_OK) {
        lua_pushvalue(L, 1);
        lua_setupvalue(L, -2, 1);
        if (lua_pcall(L, 0, 1, 0) == LUA_OK) {
            if (lua_istable(L, -1)) {
                lua_pushlightuserdata(L, &m);
                lua_pushcclosure(L, extractMeta, 1);
                lua_insert(L, -2);
                ok = lua_pcall(L, 1, 0, 0) == LUA_OK;
            } else {
                lua_pushstring(L, "install.lua must return a table");
            }
        }
    }
    if (!ok)
        e = lua_isstring(L, -1) ? lua_tostring(L, -1) : "install.lua: error";
    lua_close(L);
    if (!ok)
        return fail(err, e);
    if (!validName(m.name))
        return fail(err, "install.lua: bad name '" + m.name + "' (a-z 0-9 - _ .)");
    if (m.version.empty())
        return fail(err, "install.lua: no version");
    return true;
}

std::string lower(std::string s) {
    for (char& c : s)
        c = char(tolower((unsigned char)c));
    return s;
}

// FAT регістру не розрізняє
uint64_t pathHash(const std::string& path) {
    uint64_t h = 1469598103934665603ull;
    for (const char c : lower(path))
        h = (h ^ uint8_t(c)) * 1099511628211ull;
    return h;
}

bool endsWith(const std::string& s, const char* end) {
    const size_t n = strlen(end);
    return s.size() >= n && s.compare(s.size() - n, n, end) == 0;
}

// Скрипт оболонки: дозволи на нього не діють, тож просить він усе, що може shell
bool isShellScript(const std::string& path, bool command) {
    const std::string p = lower(path);
    return endsWith(p, ".sh") || (command && !endsWith(p, ".lua"));
}

bool declares(const std::vector<perm::Need>& needs, const std::string& name) {
    return std::any_of(needs.begin(), needs.end(), [&](const perm::Need& n) { return n.name == name; });
}

// Що просять скрипти архіву: усі @permission (без повторів) і @provides
bool readNeeds(zip::Reader& z, Meta& m, std::string* err) {
    std::vector<perm::Need> all;
    for (const zip::Entry& e : z.entries()) {
        if (e.dir() || e.name == "install.lua")
            continue;
        if (isShellScript(e.name, e.name.rfind("bin/", 0) == 0))
            all.push_back({"shell", ""});
        if (!endsWith(lower(e.name), ".lua"))
            continue;
        std::string text;
        if (!z.head(e, text, luart::headerGoesOn, err))
            return false;
        luart::declaredIn(text, all, m.provides);
    }
    for (const perm::Need& n : all) {
        auto it = std::find_if(m.permissions.begin(), m.permissions.end(), [&](const perm::Need& o) { return o.name == n.name; });
        if (it == m.permissions.end())
            m.permissions.push_back(n);
        else if (it->reason.empty())
            it->reason = n.reason;
    }
    return true;
}

bool readMetaZip(zip::Reader& z, const std::string& zipPath, Meta& m, std::string& code, std::string* err) {
    if (!z.open(zipPath, err))
        return false;
    const zip::Entry* e = z.find("install.lua");
    if (!e)
        return fail(err, "no install.lua in " + zipPath);
    if (!z.read(*e, code, err))
        return false;
    if (!loadMeta(code, m, err))
        return false;
    m.source = zipPath;
    return readNeeds(z, m, err);
}

// ---------------------------------------------------------------- база (/var/lib/pkg)

bool readInfo(const std::string& name, Info& i) {
    std::string s;
    if (!readText(dbFile(name, ".info"), s))
        return false;
    i = Info{};
    for (const std::string& l : lines(s)) {
        const size_t eq = l.find('=');
        if (eq == std::string::npos)
            continue;
        const std::string k = l.substr(0, eq), v = l.substr(eq + 1);
        if (k == "name")
            i.name = v;
        else if (k == "version")
            i.version = v;
        else if (k == "title")
            i.title = v;
        else if (k == "desc")
            i.desc = v;
        else if (k == "author")
            i.author = v;
        else if (k == "main")
            i.main = v;
        else if (k == "app_dir")
            i.appDir = v;
        else if (k == "source")
            i.source = v;
        else if (k == "root")
            i.root = v;
        else if (k == "remove_hook")
            i.hasRemoveHook = v == "yes";
        else if (k == "depends")
            for (const std::string& d : luart::splitArgs(v))
                i.depends.push_back(d);
        else if (k == "requires")
            for (const std::string& d : luart::splitArgs(v))
                i.needs.push_back(d);
    }
    return !i.name.empty();
}

bool writeInfo(const Info& i) {
    std::string s;
    auto add = [&s](const char* k, std::string v) { // значення — один рядок: переведення рядка дописало б чуже поле
        for (char& c : v)
            if (c == '\n' || c == '\r')
                c = ' ';
        if (!v.empty())
            s += std::string(k) + "=" + v + "\n";
    };
    add("name", i.name);
    add("version", i.version);
    add("title", i.title);
    add("desc", i.desc);
    add("author", i.author);
    add("main", i.main);
    add("app_dir", i.appDir);
    add("source", i.source);
    add("root", i.root);
    add("depends", luart::joinArgs(i.depends));
    add("requires", luart::joinArgs(i.needs));
    s += std::string("remove_hook=") + (i.hasRemoveHook ? "yes" : "no") + "\n";
    return writeText(dbFile(i.name, ".info"), s);
}

std::string absIn(const std::string& base, const std::string& p) {
    if (p.empty())
        return base;
    return p[0] == '/' ? p : fs::join(base, p);
}

// ---------------------------------------------------------------- встановлювач (стан хуків)

// Чи є десь на столі (з теками) ярлик на target з такими аргументами
bool hasLink(const std::string& dir, const std::string& target, const std::string& args) {
    std::vector<fs::Entry> list;
    fs::list(dir, list);
    return std::any_of(list.begin(), list.end(), [&](const fs::Entry& e) {
        const std::string p = fs::join(dir, e.name);
        if (e.dir)
            return hasLink(p, target, args);
        return fs::isLink(p) && fs::readLink(p) == target && fs::readLinkArgs(p) == args;
    });
}

struct Installer {
    zip::Reader* z = nullptr;
    std::string name, version, appDir, old;
    // Записи: "f шлях", "d шлях", "a app_dir", "s сервіс". Пошук — перебором: у man 340 файлів, і set забрав би ще ~100 байтів на кожен
    std::vector<std::string> rec;
    shell::Output* out = nullptr;
    std::string err;
    bool root = false; // сервіси від root: оголошено (root = "...") і погоджено
    std::vector<uint64_t> others; // файли інших пакетів: pathHash, за зростанням

    // Куди пакету можна: своя тека, команди, бібліотеки, спільне. dst стає канонічним абсолютним шляхом
    bool place(std::string& dst, bool file) {
        dst = fs::canonical(shell::resolvePath("/", absIn(appDir, dst)));
        const std::string p = lower(dst);
        const auto in = [&p](const std::string& dir) {
            const std::string d = lower(dir);
            return p == d || p.rfind(d + "/", 0) == 0;
        };
        if (!in(appDir) && !in(binDir()) && !in(libDir()) && !in(std::string(fs::USR) + "/share")) {
            err = dst + ": outside the package folders";
            return false;
        }
        fs::Entry e;
        if (file && in(binDir()) && fs::stat("/rom/bin/" + fs::basename(p), e)) {
            err = dst + ": built-in command";
            return false;
        }
        if (file && std::binary_search(others.begin(), others.end(), pathHash(p))) {
            err = dst + ": belongs to another package";
            return false;
        }
        return true;
    }
    // Ярлик з архіву чи pkg.write: ціль — лише свій файл (чужий скрипт з довільними аргументами діяв би з чужими правами)
    bool linkOk(const std::string& path) {
        if (!fs::isLink(path))
            return true;
        const std::string t = fs::readLink(path);
        if (t.rfind("ui:", 0) == 0 || lower(fs::canonical(shell::resolvePath("/", t))).rfind(lower(appDir) + "/", 0) == 0)
            return true;
        err = path + ": shortcut to a file outside the package";
        return false;
    }
    // Файл, який поставив цей пакет
    bool mine(const std::string& target0, std::string& target) {
        target = fs::canonical(shell::resolvePath("/", absIn(appDir, target0)));
        if (has(rec, "f " + target))
            return true;
        err = target + ": not a file of this package";
        return false;
    }

    static bool has(const std::vector<std::string>& list, const std::string& r) {
        return std::find(list.rbegin(), list.rend(), r) != list.rend(); // шукають переважно щойно додане
    }
    // Оновлення: чи був запис у старої версії. База до кінця встановлення — стара; тримати її в пам'яті задорого
    bool had(const std::string& r) const {
        bool found = false;
        if (!old.empty())
            eachRecord(name, [&](const std::string& o) { found = found || o == r; });
        return found;
    }
    void record(const std::string& r) {
        if (!has(rec, r))
            rec.push_back(r);
    }
    // Перед створенням: папки, яких ще немає (лише їх прибирати при видаленні, і лише порожні)
    void noteNewDirs(const std::string& dir) {
        std::vector<std::string> fresh;
        fs::Entry e;
        for (std::string d = dir; d.size() > 1 && !fs::stat(d, e); d = fs::parent(d))
            fresh.push_back(d);
        for (const std::string& d : fresh)
            record("d " + d);
    }
    bool copy(const std::string& src, std::string dst) {
        std::string s = src;
        while (!s.empty() && s.back() == '/')
            s.pop_back();
        if (s == ".")
            s.clear();
        if (!z) {
            err = "no package archive";
            return false;
        }
        if (!s.empty()) {
            if (const zip::Entry* e = z->find(s)) { // один файл
                fs::Entry de;
                dst = absIn(appDir, dst);
                if (!dst.empty() && (dst.back() == '/' || (fs::stat(dst, de) && de.dir)))
                    dst = fs::join(dst, fs::basename(s));
                if (!place(dst, true))
                    return false;
                noteNewDirs(fs::parent(dst));
                if (!z->extract(*e, dst, &err))
                    return false;
                record("f " + dst);
                return linkOk(dst);
            }
        }
        if (!place(dst, false))
            return false;
        const std::string prefix = s.empty() ? "" : s + "/";
        fs::WriteBatch batch;
        int n = 0;
        for (const zip::Entry& e : z->entries()) {
            if (e.name.compare(0, prefix.size(), prefix) != 0 || e.name == "install.lua")
                continue;
            if (!zip::safeName(e.name)) {
                err = "unsafe name in zip: " + e.name;
                return false;
            }
            std::string rel = e.name.substr(prefix.size());
            if (rel.empty())
                continue;
            std::string target = fs::join(dst, e.dir() ? rel.substr(0, rel.size() - 1) : rel);
            if (!place(target, !e.dir()))
                return false;
            noteNewDirs(e.dir() ? target : fs::parent(target));
            if (!z->extract(e, target, &err))
                return false;
            if (!e.dir()) {
                record("f " + target);
                if (!linkOk(target))
                    return false;
            }
            n++;
        }
        if (n == 0) {
            err = "not in package: " + src;
            return false;
        }
        if (!batch.finish()) {
            err = "write error";
            return false;
        }
        return true;
    }
    bool write(const std::string& dst0, const std::string& data) {
        std::string dst = dst0;
        if (!place(dst, true))
            return false;
        noteNewDirs(fs::parent(dst));
        if (!writeText(dst, data)) {
            err = "can't write " + dst;
            return false;
        }
        record("f " + dst);
        return linkOk(dst);
    }
    bool mkdir(const std::string& dst0) {
        std::string dst = dst0;
        if (!place(dst, false))
            return false;
        noteNewDirs(dst);
        mkdirs(dst);
        fs::Entry e;
        if (!fs::stat(dst, e) || !e.dir) {
            err = "can't create " + dst;
            return false;
        }
        return true;
    }
    bool desktop(const std::string& target0, const std::string& args) {
        std::string target;
        if (!mine(target0, target))
            return false;
        fs::Entry e;
        // Ярлик — у ~/desktop того, хто в інтерфейсі (тека Apps), і далі він його: перенести чи прибрати
        // можна будь-як, тому серед файлів пакета його немає (видалення пакета — dropLinks). Оновлення не повертає прибраного
        const std::string desk = users::desktop(true);
        if (had("f " + target) || hasLink(desk, target, args))
            return true;
        const std::string dir = fs::join(desk, DESKTOP_FOLDER);
        if (!fs::stat(dir, e)) { // теку прибрали чи перейменували
            fs::mkdir(dir);
            writeText(fs::join(dir, NAME_FILE), "en=Apps\nuk=Застосунки\n");
        }
        if (fs::makeLink(dir, target, args).empty()) {
            err = "can't create shortcut";
            return false;
        }
        return true;
    }
    // Віджет пакета — ярлик у каталозі (dir: share/desklets|applets); id — ім'я ярлика: "" — назва пакета, якщо файл
    // зветься так само (gps.lua), інакше ПАКЕТ-ФАЙЛ
    bool widget(const std::string& target0, const std::string& dir, std::string id) {
        std::string target;
        if (!mine(target0, target))
            return false;
        if (id.empty()) {
            std::string stem = fs::basename(target);
            if (stem.size() > 4 && stem.compare(stem.size() - 4, 4, ".lua") == 0)
                stem.resize(stem.size() - 4);
            id = stem == name ? name : name + "-" + stem;
        }
        if (id.empty() || id[0] == '.' || id.find('/') != std::string::npos) {
            err = "bad widget id: " + id;
            return false;
        }
        noteNewDirs(dir);
        mkdirs(dir);
        std::string link = fs::join(dir, id + ".link");
        if (!place(link, true))
            return false;
        if (!writeText(link, target + "\n")) {
            err = "can't write " + link;
            return false;
        }
        record("f " + link);
        return true;
    }
    bool service(const ServiceDef& d) {
        svc::AddOptions o;
        o.args = d.args;
        o.restart = d.restart;
        o.desc = d.desc;
        o.enabled = d.enabled;
        o.user = d.user;
        o.screen = d.screen;
        o.mic = d.mic;
        o.replace = true;
        const std::string id = d.name.empty() ? name : d.name;
        std::string script;
        if (!mine(d.script, script))
            return false;
        if (!validName(id)) {
            err = "bad service name '" + id + "' (a-z 0-9 - _ .)";
            return false;
        }
        svc::Info was;
        if (svc::get(id, was) && !had("s " + id) && !has(rec, "s " + id)) {
            err = "service " + id + " already exists";
            return false;
        }
        users::User u;
        if (!users::find(o.user, u)) {
            err = "service " + id + ": unknown user " + o.user;
            return false;
        }
        if (u.uid != 0 && u.name != users::SERVICE_USER) { // людей на пристрої пакет не знає, і їх можуть видалити
            err = "service " + id + ": user = \"" + o.user + "\" - only \"root\" can be set, without it: " + users::SERVICE_USER;
            return false;
        }
        if (u.uid == 0 && !root) {
            err = "service " + id + " runs as root: install.lua needs root = \"why\"";
            return false;
        }
        const std::string n = svc::add(script, id, &err, o);
        if (n.empty())
            return false;
        record("s " + n);
        return true;
    }
    void say(const std::string& s) {
        if (out)
            out->print(s + "\n");
    }
};

Installer* self(lua_State* L) {
    return static_cast<Installer*>(lua_touserdata(L, lua_upvalueindex(1)));
}

int result(lua_State* L, bool ok, Installer* in) {
    if (ok) {
        lua_pushboolean(L, 1);
        return 1;
    }
    lua_pushnil(L);
    lua_pushstring(L, in->err.c_str());
    return 2;
}

// pkg.dirs() -> {apps, bin, lib, themes, desklets, applets, keyboards, settings, man} — куди ставиться вміст архіву
int l_dirs(lua_State* L) {
    static const struct {
        const char* key;
        std::string (*dir)();
    } DIRS[] = {{"apps", appsRoot}, {"bin", binDir}, {"lib", libDir}, {"themes", themesDir}, {"desklets", deskletsDir}, {"applets", appletsDir}, {"keyboards", keyboardsDir}, {"settings", settingsDir}, {"man", manDir}};
    lua_createtable(L, 0, 9);
    for (const auto& k : DIRS) {
        {
            const std::string d = k.dir();
            lua_pushlstring(L, d.data(), d.size());
        }
        lua_setfield(L, -2, k.key);
    }
    return 1;
}

int l_copy(lua_State* L) {
    const char* src = luaL_checkstring(L, 1);
    const char* dst = luaL_optstring(L, 2, "");
    Installer* in = self(L);
    return result(L, in->copy(src, dst), in);
}

int l_write(lua_State* L) {
    const char* dst = luaL_checkstring(L, 1);
    size_t n;
    const char* data = luaL_checklstring(L, 2, &n);
    Installer* in = self(L);
    return result(L, in->write(dst, std::string(data, n)), in);
}

int l_mkdir(lua_State* L) {
    const char* dst = luaL_checkstring(L, 1);
    Installer* in = self(L);
    return result(L, in->mkdir(dst), in);
}

// pkg.desklet(script [, id]) / pkg.applet(script [, id]) — віджет стола / статусбару в каталог
int l_desklet(lua_State* L) {
    const char* t = luaL_checkstring(L, 1);
    const char* id = luaL_optstring(L, 2, "");
    Installer* in = self(L);
    return result(L, in->widget(t, deskletsDir(), id), in);
}

int l_applet(lua_State* L) {
    const char* t = luaL_checkstring(L, 1);
    const char* id = luaL_optstring(L, 2, "");
    Installer* in = self(L);
    return result(L, in->widget(t, appletsDir(), id), in);
}

int l_desktop(lua_State* L) {
    const char* t = luaL_checkstring(L, 1);
    const char* args = luaL_optstring(L, 2, "");
    Installer* in = self(L);
    return result(L, in->desktop(t, args), in);
}

// pkg.service(name, script [, {args=, enabled=, restart=, desc=, user=, screen=, mic=}])
int l_service(lua_State* L) {
    const char* name = luaL_checkstring(L, 1);
    const char* script = luaL_checkstring(L, 2);
    const char* restart = "no";
    const char* desc = "";
    const char* user = users::SERVICE_USER;
    bool screen = false, mic = false;
    const char* argStr = nullptr;
    bool enabled = true;
    int argTable = 0;
    if (lua_istable(L, 3)) {
        lua_getfield(L, 3, "restart");
        if (lua_isstring(L, -1))
            restart = lua_tostring(L, -1);
        lua_getfield(L, 3, "desc");
        if (lua_isstring(L, -1))
            desc = lua_tostring(L, -1);
        lua_getfield(L, 3, "user");
        if (lua_isstring(L, -1))
            user = lua_tostring(L, -1);
        lua_getfield(L, 3, "screen");
        screen = lua_toboolean(L, -1);
        lua_getfield(L, 3, "mic");
        mic = lua_toboolean(L, -1);
        lua_getfield(L, 3, "enabled");
        if (lua_isboolean(L, -1))
            enabled = lua_toboolean(L, -1);
        lua_getfield(L, 3, "args");
        if (lua_type(L, -1) == LUA_TSTRING)
            argStr = lua_tostring(L, -1);
        else if (lua_istable(L, -1))
            argTable = lua_gettop(L);
        // значення лишаються на стеку, доки рядки потрібні
    }
    // Аргументи-таблицю — у рядок через Lua (без C++-об'єктів між викликами, що кидають)
    if (argTable) {
        luaL_Buffer b;
        luaL_buffinit(L, &b);
        const lua_Integer n = lua_Integer(lua_rawlen(L, argTable));
        for (lua_Integer i = 1; i <= n; i++) {
            lua_rawgeti(L, argTable, i);
            size_t len;
            const char* s = lua_tolstring(L, -1, &len);
            lua_pop(L, 1);
            if (!s)
                continue;
            // у лапках — розбере splitArgs
            luaL_addchar(&b, '"');
            luaL_addlstring(&b, s, len);
            luaL_addchar(&b, '"');
            luaL_addchar(&b, ' ');
        }
        luaL_pushresult(&b);
        argStr = lua_tostring(L, -1);
    }
    Installer* in = self(L);
    bool ok;
    {
        ServiceDef d;
        d.name = name;
        d.script = script;
        d.restart = restart;
        d.desc = desc;
        d.enabled = enabled;
        d.user = user;
        d.screen = screen;
        d.mic = mic;
        if (argStr)
            d.args = luart::splitArgs(argStr);
        ok = in->service(d);
    }
    return result(L, ok, in);
}

// pkg.has("psram") -> bool — можливість пристрою, як sys.has
int l_has(lua_State* L) {
    lua_pushboolean(L, ::sys::has(luaL_checkstring(L, 1)));
    return 1;
}

// pkg.read(name) -> рядок | nil, err
int l_read(lua_State* L) {
    const char* name = luaL_checkstring(L, 1);
    Installer* in = self(L);
    const zip::Entry* e = in->z ? in->z->find(name) : nullptr;
    if (!e) {
        lua_pushnil(L);
        lua_pushstring(L, "not in package");
        return 2;
    }
    std::string* s = new std::string;
    const bool ok = in->z->read(*e, *s, &in->err);
    if (ok)
        lua_pushlstring(L, s->data(), s->size()); // OOM тут — витік рядка, не падіння
    delete s;
    return ok ? 1 : result(L, false, in);
}

int l_exists(lua_State* L) {
    const char* name = luaL_checkstring(L, 1);
    Installer* in = self(L);
    lua_pushboolean(L, in->z && (in->z->find(name) || in->z->find(std::string(name) + "/")));
    return 1;
}

int l_files(lua_State* L) {
    Installer* in = self(L);
    lua_newtable(L);
    if (!in->z)
        return 1;
    lua_Integer i = 1;
    for (const zip::Entry& e : in->z->entries()) {
        lua_pushlstring(L, e.name.data(), e.name.size());
        lua_rawseti(L, -2, i++);
    }
    return 1;
}

int l_log(lua_State* L) {
    const int n = lua_gettop(L);
    luaL_Buffer b;
    luaL_buffinit(L, &b);
    for (int i = 1; i <= n; i++) {
        if (i > 1)
            luaL_addchar(&b, ' ');
        luaL_tolstring(L, i, nullptr);
        luaL_addvalue(&b);
    }
    luaL_addchar(&b, '\n');
    luaL_pushresult(&b);
    size_t len;
    const char* s = lua_tolstring(L, -1, &len);
    Installer* in = self(L);
    if (in->out)
        in->out->write(s, len);
    return 0;
}

void pushPkgTable(lua_State* L, Installer* in) {
    lua_newtable(L);
    lua_pushstring(L, in->name.c_str());
    lua_setfield(L, -2, "name");
    lua_pushstring(L, in->version.c_str());
    lua_setfield(L, -2, "version");
    lua_pushstring(L, in->appDir.c_str());
    lua_setfield(L, -2, "app_dir");
    lua_pushstring(L, luart::langCode());
    lua_setfield(L, -2, "lang");
    lua_pushcfunction(L, l_dirs); // pkg.dirs() — як поза хуками
    lua_setfield(L, -2, "dirs");
    if (!in->old.empty()) {
        lua_pushstring(L, in->old.c_str());
        lua_setfield(L, -2, "old_version");
    }
    static const luaL_Reg FN[] = {{"copy", l_copy},     {"write", l_write}, {"mkdir", l_mkdir}, {"desktop", l_desktop},
                                  {"desklet", l_desklet}, {"applet", l_applet},
                                  {"service", l_service}, {"read", l_read}, {"exists", l_exists}, {"files", l_files},
                                  {"log", l_log},       {"has", l_has},   {nullptr, nullptr}};
    lua_pushlightuserdata(L, in);
    luaL_setfuncs(L, FN, 1);
}

#if !NILKA_LITE
// statusbar у пісочниці — лише розкладка. Модуль з'являється з першим зверненням: без PSRAM його пам'ять потрібна самому встановленню
int sandboxStatusbar(lua_State* L) {
    const char* k = lua_type(L, 2) == LUA_TSTRING ? lua_tostring(L, 2) : "";
    if (strcmp(k, "layout") != 0 && strcmp(k, "set_layout") != 0)
        return 0;
    if (lua_getglobal(L, "statusbar") != LUA_TTABLE)
        return 0;
    lua_getfield(L, -1, k);
    return 1;
}
#endif

// Виконати хук hook з install.lua (code) у пісочниці: файли, ярлики й сервіси — лише через pkg.*, ще print і розкладка
// статусбару. Стан — повний (statusbar.* потребує контексту), але скрипт бачить тільки своє оточення. Немає хука — hadHook = false
bool runHook(const std::string& code, const char* hook, Installer& in, shell::Output* out, bool& hadHook, std::string* err) {
    hadHook = false;
#if NILKA_LITE // поруч ще pkg і розпакування архіву: стан легкий, statusbar немає (nil, як на платі без екрана)
    luart::Pool pool;
    LogOut log;
    in.out = out ? out : &log;
    lua_State* L = openLight(pool);
    if (L) {
        lua_sethook(L, stopLoop, LUA_MASKCOUNT, 50000000);
        lua_pushlightuserdata(L, &in);
        lua_pushcclosure(L, l_log, 1);
        lua_setglobal(L, "print");
        lua_pushcfunction(L, l_identity);
        lua_setglobal(L, "_");
    }
#else
    luart::Context ctx;
    LogOut log;
    ctx.out = out ? out : &log;
    ctx.cwd = in.appDir;
    ctx.script = fs::join(in.appDir, "install.lua");
    const uint32_t started = os::millis();
    ctx.aborted = [started] { return os::millis() - started > 300000; }; // завис
    lua_State* L = luart::open(&ctx);
#endif
    if (!L)
        return fail(err, "out of memory");
    bool ok = true;
    std::string e;
    bool loaded = luaL_loadbufferx(L, code.data(), code.size(), "=install.lua", "t") == LUA_OK;
    if (loaded) {
        pushSandbox(L);
        for (const char* k : {"print", "_"}) {
            lua_getglobal(L, k);
            lua_setfield(L, -2, k);
        }
#if !NILKA_LITE
        lua_createtable(L, 0, 0);
        lua_createtable(L, 0, 1);
        lua_pushcfunction(L, sandboxStatusbar);
        lua_setfield(L, -2, "__index");
        lua_setmetatable(L, -2);
        lua_setfield(L, -2, "statusbar");
#endif
        lua_setupvalue(L, -2, 1); // _ENV
        loaded = lua_pcall(L, 0, 1, 0) == LUA_OK;
    }
    if (!loaded) {
        ok = false;
    } else if (lua_istable(L, -1)) {
        lua_getfield(L, -1, hook);
        if (lua_isfunction(L, -1)) {
            hadHook = true;
            pushPkgTable(L, &in);
            int nargs = 1;
            if (!in.old.empty()) {
                lua_pushstring(L, in.old.c_str());
                nargs = 2;
            }
            if (lua_pcall(L, nargs, 1, 0) != LUA_OK)
                ok = false;
            else if (lua_type(L, -1) == LUA_TBOOLEAN && !lua_toboolean(L, -1)) { // return false, "чому"
                ok = false;
                lua_pushstring(L, "install.lua: hook returned false");
            }
        }
    }
    if (!ok)
        e = lua_isstring(L, -1) ? lua_tostring(L, -1) : "install.lua: error";
#if NILKA_LITE
    lua_close(L);
#else
    luart::close(L);
#endif
    if (!ok)
        return fail(err, std::string(hook) + ": " + e);
    return true;
}

// Записи всіх встановлених пакетів, крім self: їхнього не чіпаємо. Файл міг перейти до іншого пакета (напр. бібліотеку
// винесли в окремий пакет: залежність ставиться першою й перезаписує файл, а потім оновлення старого пакета
// прибирало б його разом зі своїми старими файлами).
// Лише ті, що стосуються rec: у man 340 файлів, а на 100 КБ RAM увесь перелік не дав би оновити й дрібний пакет.
// З тієї ж причини rec — не копія, а хеші.
std::vector<std::string> othersRecords(const std::string& self, const std::vector<std::string>& rec) { // за абеткою
    std::vector<std::string> out, apps;
    std::vector<uint64_t> ours;
    ours.reserve(rec.size());
    for (const std::string& r : rec) {
        ours.push_back(pathHash(r));
        if (r[0] == 'a')
            apps.push_back("f " + r.substr(2) + "/");
    }
    std::sort(ours.begin(), ours.end());
    for (const Info& i : installed())
        if (i.name != self)
            eachRecord(i.name, [&](const std::string& r) {
                if (std::binary_search(ours.begin(), ours.end(), pathHash(r)) ||
                    std::any_of(apps.begin(), apps.end(), [&](const std::string& a) { return r.compare(0, a.size(), a) == 0; }))
                    out.push_back(r);
            });
    std::sort(out.begin(), out.end());
    return out;
}

// Чи файл target — серед записаного пакетом: r — один запис
bool covers(const std::string& r, const std::string& target) {
    return (r[0] == 'f' && r.compare(2, std::string::npos, target) == 0) || (r[0] == 'a' && target.rfind(r.substr(2) + "/", 0) == 0);
}

// Прибрати зі столів усіх користувачів ярлики на файли пакета (ours), яких уже немає; тека, де лишилась сама назва, — теж
using Ours = std::function<bool(const std::string& target)>;
bool dropLinksIn(const std::string& dir, const Ours& ours) {
    std::vector<fs::Entry> list;
    fs::list(dir, list);
    bool dropped = false;
    for (const fs::Entry& e : list) {
        const std::string p = fs::join(dir, e.name);
        if (e.dir) {
            std::vector<fs::Entry> in;
            if (dropLinksIn(p, ours) && fs::list(p, in) && in.size() == 1 && in[0].name == NAME_FILE)
                fs::removeAll(p);
            continue;
        }
        if (!fs::isLink(p))
            continue;
        const std::string target = fs::readLink(p);
        fs::Entry t;
        if (fs::stat(target, t))
            continue;
        if (ours(target))
            dropped = fs::remove(p) || dropped;
    }
    return dropped;
}

void dropLinks(const Ours& ours) {
    for (const users::User& u : users::list())
        dropLinksIn(fs::join(u.home, "desktop"), ours);
}
void dropLinks(const std::vector<std::string>& rec) {
    dropLinks([&](const std::string& target) {
        return std::any_of(rec.begin(), rec.end(), [&](const std::string& r) { return r.size() > 2 && covers(r, target); });
    });
}

// Прибрати записане пакетом self (файли, ярлики, сервіси, порожні папки); те, що записав і інший пакет, лишається
void undo(const std::vector<std::string>& rec, bool keepServices, const std::string& self) {
    const std::vector<std::string> others = rec.empty() ? std::vector<std::string>() : othersRecords(self, rec);
    std::vector<std::string> dirs;
    for (const std::string& r : rec) {
        if (r.size() < 3)
            continue;
        const std::string p = r.substr(2);
        if (std::binary_search(others.begin(), others.end(), r))
            continue;
        if (r[0] == 'a') { // папку застосунку цілком — лише якщо всередині немає чужого
            const std::string in = "f " + p + "/";
            auto it = std::lower_bound(others.begin(), others.end(), in);
            if (it != others.end() && it->compare(0, in.size(), in) == 0) {
                dirs.push_back("d " + p); // лише порожня
                continue;
            }
        }
        switch (r[0]) {
        case 's':
            if (!keepServices)
                svc::remove(p);
            break;
        case 'f':
            fs::remove(p);
            break;
        case 'd':
        case 'a':
            dirs.push_back(r);
            break;
        }
    }
    std::sort(dirs.begin(), dirs.end(), [](const std::string& a, const std::string& b) {
        return a.size() > b.size();
    });
    for (const std::string& d : dirs) {
        const std::string p = d.substr(2);
        if (d[0] == 'a') {
            fs::removeAll(p);
            continue;
        }
        fs::remove(p); // лише порожня
    }
}

bool depsOk(const Meta& m, std::string* err) {
    for (const std::string& d : m.depends) {
        std::string n, o, v;
        if (!parseDep(d, n, o, v))
            return fail(err, "bad dependency " + d);
        Info i;
        if (!readInfo(n, i))
            return fail(err, "needs package " + d);
        if (!versionOk(i.version, o, v))
            return fail(err, "needs " + d + " (installed " + i.version + ")");
    }
    return true;
}

} // namespace

bool parseDep(const std::string& dep, std::string& name, std::string& op, std::string& ver) {
    name.clear();
    op.clear();
    ver.clear();
    size_t i = dep.find_first_not_of(" \t");
    if (i == std::string::npos)
        return false;
    size_t e = i;
    while (e < dep.size() && (isalnum((unsigned char)dep[e]) || dep[e] == '_' || dep[e] == '-' || dep[e] == '.'))
        e++;
    name = dep.substr(i, e - i);
    if (name.empty())
        return false;
    const size_t o = dep.find_first_not_of(" \t", e);
    if (o == std::string::npos)
        return true;
    const size_t oe = dep.find_first_not_of("<>=", o);
    op = dep.substr(o, oe - o);
    const size_t vb = oe == std::string::npos ? std::string::npos : dep.find_first_not_of(" \t", oe);
    if (vb != std::string::npos)
        ver = dep.substr(vb, dep.find_first_of(" \t", vb) - vb);
    if (op.empty() || ver.empty()) { // "name щось" — не версія
        op.clear();
        ver.clear();
    }
    return true;
}

bool versionOk(const std::string& version, const std::string& op, const std::string& ver) {
    if (op.empty())
        return true;
    const int c = compareVersions(version, ver);
    if (op == ">=")
        return c >= 0;
    if (op == ">")
        return c > 0;
    if (op == "<=")
        return c <= 0;
    if (op == "<")
        return c < 0;
    return c == 0; // = ==
}

std::vector<std::string> neededBy(const std::string& name) {
    std::vector<std::string> r;
    for (const Info& i : installed()) {
        if (i.name == name)
            continue;
        for (const std::string& d : i.depends) {
            std::string n, o, v;
            if (parseDep(d, n, o, v) && n == name) {
                r.push_back(i.name);
                break;
            }
        }
    }
    return r;
}

std::string appsRoot() {
    return std::string(fs::USR) + "/apps";
}

std::string binDir() {
    return std::string(fs::USR) + "/bin";
}

std::string libDir() {
    return std::string(fs::USR) + "/lib";
}

std::string themesDir() {
    return std::string(fs::USR) + "/share/themes";
}

std::string deskletsDir() {
    return std::string(fs::USR) + "/share/desklets";
}

std::string appletsDir() {
    return std::string(fs::USR) + "/share/applets";
}

std::string keyboardsDir() {
    return std::string(fs::USR) + "/share/keyboards";
}

std::string manDir() {
    return std::string(fs::USR) + "/share/man";
}

std::string settingsDir() {
    return std::string(fs::USR) + "/share/settings";
}

int compareVersions(const std::string& a, const std::string& b) {
    size_t i = 0, j = 0;
    while (i < a.size() || j < b.size()) {
        long x = 0, y = 0;
        while (i < a.size() && a[i] != '.') {
            if (a[i] >= '0' && a[i] <= '9')
                x = x * 10 + (a[i] - '0');
            i++;
        }
        while (j < b.size() && b[j] != '.') {
            if (b[j] >= '0' && b[j] <= '9')
                y = y * 10 + (b[j] - '0');
            j++;
        }
        if (x != y)
            return x < y ? -1 : 1;
        i++;
        j++;
    }
    return 0;
}

bool readPackage(const std::string& zipPath, Info& out, std::string* err) {
    zip::Reader z;
    Meta m;
    std::string code;
    if (!readMetaZip(z, zipPath, m, code, err))
        return false;
    out = m;
    return true;
}

namespace {
struct DesktopUpdate { // чим би не скінчилось — робочий стіл перечитає ярлики й віджети
    ~DesktopUpdate() {
        users::desktopChanged();
        perm::packagesChanged();
    }
};
} // namespace

bool install(const std::string& zipPath, shell::Output* out, const Options& o, std::string* err) {
    DesktopUpdate update;
    if (!nilka::os::requireRoot("pkg"))
        return fail(err, "permission denied");
    Guard g;
    zip::Reader z;
    Meta m;
    std::string code;
    if (!readMetaZip(z, zipPath, m, code, err))
        return false;
    if (!o.source.empty())
        m.source = o.source;
    Info old;
    const bool upgrade = readInfo(m.name, old);
    if (upgrade && !o.force) {
        const int c = compareVersions(m.version, old.version);
        if (c == 0)
            return fail(err, m.name + " " + old.version + " is already installed");
        if (c < 0)
            return fail(err, m.name + ": newer version " + old.version + " is installed");
    }
    if (!o.noDeps && !depsOk(m, err))
        return false;
    if (!o.force) {
        const std::vector<std::string> miss = sys::missing(m.needs);
        if (!miss.empty()) {
            std::string what;
            for (const std::string& q : miss)
                what += (what.empty() ? "" : ", ") + q;
            return fail(err, m.name + " needs " + what + " (-f to install anyway)");
        }
    }

    // Власні дозволи (@provides): не вбудовані й не чужі
    for (const perm::Provide& p : m.provides) {
        std::string why;
        if (!perm::canProvide(m.name, p.name, &why))
            return fail(err, m.name + ": " + why);
    }
    // Сервіси від root — поза дозволами: погодитись має той, хто ставить (старій версії вже дозволили — вдруге не питати)
    if (!m.root.empty() && !o.root && !(upgrade && !old.root.empty()))
        return fail(err, m.name + " wants to run services as root: " + m.root + " (--root to allow)");

    Installer in;
    in.z = &z;
    in.name = m.name;
    in.version = m.version;
    in.appDir = fs::join(appsRoot(), m.name);
    in.out = out;
    in.root = !m.root.empty();
    for (const Info& i : installed())
        if (i.name != m.name)
            eachRecord(i.name, [&](const std::string& r) {
                if (r[0] == 'f' && r.size() > 2)
                    in.others.push_back(pathHash(r.substr(2)));
            });
    std::sort(in.others.begin(), in.others.end());
    LogOut log;
    if (!in.out)
        in.out = &log;
    if (upgrade) {
        in.old = old.version;
        in.say("Upgrading " + m.name + " " + old.version + " -> " + m.version);
    } else {
        in.say("Installing " + m.name + " " + m.version);
    }

    // Оновлення: зупинити сервіси й прибрати старі файли (дані в appdata лишаються)
    std::vector<std::string> oldServices;
    if (upgrade) {
        const std::vector<std::string> oldRec = files(m.name); // лише тут: далі потрібна пам'ять на розпакування
        for (const std::string& r : oldRec)
            if (r.size() > 2 && r[0] == 's') {
                oldServices.push_back(r.substr(2));
                svc::stop(r.substr(2));
            }
        for (const std::string& s : oldServices)
            svc::waitStopped(s, 6000);
        undo(oldRec, true, m.name);
    }
    mkdirs(in.appDir);
    in.rec.reserve(z.entries().size() + 8); // без подвоєнь: 340 файлів — це 12 КБ одним шматком і 6 старих поруч
    in.record("a " + in.appDir);


    bool ok = true;
    bool hadHook = false;
    const char* hook = upgrade && m.hasUpgrade ? "upgrade" : "install";
    try { // забракло пам'яті посередині — прибрати поставлене, а не лишити половину
    if (m.hasInstall || (upgrade && m.hasUpgrade)) {
        ok = runHook(code, hook, in, in.out, hadHook, err);
    } else {
        // Типово: app/ -> app_dir, ярлики, сервіси
        if (z.find("app/") || std::any_of(z.entries().begin(), z.entries().end(), [](const zip::Entry& e) {
                return e.name.rfind("app/", 0) == 0;
            }))
            ok = in.copy("app", "");
        // bin/ -> команди оболонки (у PATH): /usr/bin
        if (ok && std::any_of(z.entries().begin(), z.entries().end(), [](const zip::Entry& e) {
                return e.name.rfind("bin/", 0) == 0;
            }))
            ok = in.copy("bin", binDir());
        // lib/ -> спільні Lua-бібліотеки (require з будь-якого скрипта): /usr/lib
        if (ok && std::any_of(z.entries().begin(), z.entries().end(), [](const zip::Entry& e) {
                return e.name.rfind("lib/", 0) == 0;
            }))
            ok = in.copy("lib", libDir());
        // themes/ -> теми інтерфейсу (Параметри -> Екран і звук -> Тема): /usr/share/themes/<тема>/theme.lua ...
        if (ok && std::any_of(z.entries().begin(), z.entries().end(), [](const zip::Entry& e) {
                return e.name.rfind("themes/", 0) == 0;
            }))
            ok = in.copy("themes", themesDir());
        // keyboards/ -> розкладки клавіатури (system/keyboard.h): /usr/share/keyboards/<мова>.lua
        if (ok && std::any_of(z.entries().begin(), z.entries().end(), [](const zip::Entry& e) {
                return e.name.rfind("keyboards/", 0) == 0;
            }))
            ok = in.copy("keyboards", keyboardsDir());
        // settings/ -> пункти Параметрів (тека стола /rom/share/settings): /usr/share/settings/<Розділ>/<пункт>.lua | .link | тека
        if (ok && std::any_of(z.entries().begin(), z.entries().end(), [](const zip::Entry& e) {
                return e.name.rfind("settings/", 0) == 0;
            }))
            ok = in.copy("settings", settingsDir());
        // man/ -> сторінки довідки: /usr/share/man/<мова>/<команда>.md
        if (ok && std::any_of(z.entries().begin(), z.entries().end(), [](const zip::Entry& e) {
                return e.name.rfind("man/", 0) == 0;
            }))
            ok = in.copy("man", manDir());
        for (size_t i = 0; ok && i < m.desktop.size(); i++)
            ok = in.desktop(m.desktop[i], "");
        // Віджети — ярлики в каталогах (файли лежать у застосунку); один — під назвою пакета
        for (size_t i = 0; ok && i < m.desklets.size(); i++)
            ok = in.widget(m.desklets[i], deskletsDir(), m.desklets.size() == 1 ? m.name : "");
        for (size_t i = 0; ok && i < m.applets.size(); i++)
            ok = in.widget(m.applets[i], appletsDir(), m.applets.size() == 1 ? m.name : "");
        for (size_t i = 0; ok && i < m.services.size(); i++)
            ok = in.service(m.services[i]);
        if (!ok)
            fail(err, in.err);
    }
    // Поставлене має просити рівно те, що показали: скрипт могли зібрати в хуку (pkg.write)
    for (size_t i = 0; ok && i < in.rec.size(); i++) {
        if (in.rec[i][0] != 'f')
            continue;
        const std::string f = in.rec[i].substr(2);
        luart::Manifest man;
        if (isShellScript(f, fs::parent(f) == binDir()))
            man.permissions.push_back({"shell", ""});
        if (endsWith(lower(f), ".lua"))
            luart::readManifest(f, man);
        for (const perm::Need& n : man.permissions)
            if (!declares(m.permissions, n.name))
                ok = fail(err, f + ": undeclared permission " + n.name);
        for (const perm::Provide& p : man.provides)
            if (std::none_of(m.provides.begin(), m.provides.end(), [&](const perm::Provide& d) { return d.name == p.name; }))
                ok = fail(err, f + ": undeclared @provides " + p.name);
    }
    } catch (const std::bad_alloc&) {
        z.close();
        in.others.clear();
        in.others.shrink_to_fit();
        ok = fail(err, "not enough memory");
    }
    if (!ok) {
        undo(in.rec, false, m.name);
        dropLinks(in.rec);
        if (upgrade) { // старої версії вже немає
            for (const std::string& s : oldServices)
                svc::remove(s);
            fs::remove(dbFile(m.name, ".info"));
            fs::remove(dbFile(m.name, ".list"));
            fs::remove(dbFile(m.name, ".lua"));
        }
        return false;
    }
    z.close();
    if (upgrade) // файли, яких у новій версії немає: старий перелік — з бази, не в пам'ять
        dropLinks([&](const std::string& target) {
            bool found = false;
            eachRecord(m.name, [&](const std::string& r) { found = found || (r.size() > 2 && covers(r, target)); });
            return found;
        });
    // Старі сервіси, яких нова версія не оголосила — прибрати
    for (const std::string& s : oldServices)
        if (!Installer::has(in.rec, "s " + s))
            svc::remove(s);

    // Нічого не лягло в app_dir (напр. лише команди з bin/) — папку не лишати
    {
        std::vector<fs::Entry> v;
        if (fs::list(in.appDir, v) && v.empty() && fs::remove(in.appDir)) {
            in.rec.erase(std::remove(in.rec.begin(), in.rec.end(), "a " + in.appDir), in.rec.end());
            in.appDir.clear();
        }
    }

    Info info = m;
    info.appDir = in.appDir;
    if (in.appDir.empty())
        info.main.clear(); // застосунку немає (лише команди)
    else if (!info.main.empty())
        info.main = absIn(in.appDir, info.main);
    else {
        fs::Entry e;
        const std::string guess = fs::join(in.appDir, m.name + ".lua");
        if (fs::stat(guess, e) && !e.dir)
            info.main = guess;
    }
    if (!writeInfo(info) || !writeLines(dbFile(m.name, ".list"), in.rec) || !writeText(dbFile(m.name, ".lua"), code))
        return fail(err, std::string("can't write ") + DB);
    in.say("Done: " + std::to_string(std::count_if(in.rec.begin(), in.rec.end(), [](const std::string& r) {
               return r[0] == 'f';
           })) + " files");
    return true;
}

bool remove(const std::string& name, bool purge, shell::Output* out, std::string* err) {
    DesktopUpdate update;
    if (!nilka::os::requireRoot("pkg"))
        return fail(err, "permission denied");
    Guard g;
    Info i;
    if (!readInfo(name, i))
        return fail(err, name + ": not installed");
    const std::vector<std::string> provided = perm::providedBy(name);
    LogOut log;
    shell::Output* o = out ? out : &log;
    o->print("Removing " + name + " " + i.version + "\n");
    const std::vector<std::string> data = purge ? dataDirs(name) : std::vector<std::string>{};
    if (i.hasRemoveHook) {
        std::string code, e;
        if (readText(dbFile(name, ".lua"), code)) {
            Installer in;
            in.name = i.name;
            in.version = i.version;
            in.appDir = i.appDir;
            in.out = o;
            bool had;
            if (!runHook(code, "remove", in, o, had, &e))
                o->print(e + "\n"); // помилка хука не зупиняє видалення
            // Те, що хук створив сам через pkg.* — теж прибрати
            undo(in.rec, false, name);
        }
    }
    const std::vector<std::string> rec = files(name);
    // Сервіси — спершу (скрипти ще на місці, зупиняються м'яко)
    for (const std::string& r : rec)
        if (r.size() > 2 && r[0] == 's')
            svc::stop(r.substr(2));
    for (const std::string& r : rec)
        if (r.size() > 2 && r[0] == 's')
            svc::waitStopped(r.substr(2), 6000);
    undo(rec, false, name);
    dropLinks(rec);
    for (const std::string& d : data) {
        o->print("Removing data " + d + "\n");
        fs::removeAll(d);
    }
    fs::remove(dbFile(name, ".info"));
    fs::remove(dbFile(name, ".list"));
    fs::remove(dbFile(name, ".lua"));
    perm::forgetPackage(name, provided);
    return true;
}

std::vector<Info> installed() {
    const os::NoAppTag sys;
    std::vector<Info> out;
    std::vector<fs::Entry> es;
    fs::list(DB, es);
    for (const fs::Entry& e : es) {
        if (e.dir || e.name.size() < 6 || e.name.compare(e.name.size() - 5, 5, ".info") != 0)
            continue;
        Info i;
        if (readInfo(e.name.substr(0, e.name.size() - 5), i))
            out.push_back(i);
    }
    std::sort(out.begin(), out.end(), [](const Info& a, const Info& b) {
        return a.name < b.name;
    });
    return out;
}

bool get(const std::string& name, Info& out) {
    return readInfo(name, out);
}

std::vector<std::string> files(const std::string& name) {
    std::vector<std::string> out;
    eachRecord(name, [&](const std::string& r) { out.push_back(r); });
    return out;
}

std::vector<std::string> dataDirs(const std::string& name) {
    std::vector<std::string> out;
    std::unique_ptr<users::AsRoot> sys; // чужі й спільна теки закриті, а видалення пакета стирає всі
    if (!perm::restricted())
        sys.reset(new users::AsRoot());
    for (const std::string& r : files(name)) {
        if (r.size() < 7 || r[0] != 'f' || r.compare(r.size() - 4, 4, ".lua") != 0)
            continue;
        const std::string script = r.substr(2);
        if (fs::basename(script) == "install.lua" || fs::parent(script).find("/lang") != std::string::npos)
            continue;
        for (const users::User& u : users::list()) { // дані кожного користувача
            const std::string d = luart::appDir(script, false, u.home);
            fs::Entry e;
            if (fs::stat(d, e) && e.dir && std::find(out.begin(), out.end(), d) == out.end())
                out.push_back(d);
        }
    }
    return out;
}

std::string owner(const std::string& path) {
    // FAT: регістр не важливий; /sd/usr/... — те саме, що /usr/...
    std::string p = lower(fs::canonical(path));
    const std::string src = lower(fs::real(fs::USR));
    if (p.rfind(src + "/", 0) == 0)
        p = fs::USR + p.substr(src.size());
    for (const Info& i : installed()) {
        bool own = false;
        eachRecord(i.name, [&](const std::string& r) { own = own || (r.size() > 2 && lower(r.substr(2)) == p); });
        if (own)
            return i.name;
    }
    return "";
}

} // namespace pkg
