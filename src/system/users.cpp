#include "users.h"
#include "perm.h"

#include <atomic>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>

#include <algorithm>
#include <map>
#include <mutex>

#include <nilka.h>

namespace fs = nilka::fs;
namespace os = nilka::os;

namespace users {

namespace {

constexpr const char* PASSWD = "/etc/passwd";
constexpr const char* GROUP = "/etc/group";
constexpr const char* SHADOW = "/etc/shadow";
constexpr const char* DEFAULT_PASS = "nilka"; // root, nilka

std::recursive_mutex dbMutex;

struct Db {
    std::vector<User> users;
    std::vector<Group> groups;
    std::vector<std::pair<std::string, std::string>> shadow; // name -> "$5$salt$hash" | "!"
};

std::vector<std::string> split(const std::string& s, char c) {
    std::vector<std::string> r;
    size_t from = 0;
    for (;;) {
        const size_t p = s.find(c, from);
        r.push_back(s.substr(from, p == std::string::npos ? std::string::npos : p - from));
        if (p == std::string::npos)
            return r;
        from = p + 1;
    }
}

bool readLines(const char* path, std::vector<std::string>& out) {
    FILE* f = fs::open(path, "r");
    if (!f)
        return false;
    char buf[256];
    while (fgets(buf, sizeof(buf), f)) {
        std::string l = buf;
        while (!l.empty() && (l.back() == '\n' || l.back() == '\r'))
            l.pop_back();
        if (!l.empty() && l[0] != '#')
            out.push_back(l);
    }
    fs::close(f);
    return true;
}

std::string hashPass(const std::string& salt, const std::string& pass) {
    const std::string s = salt + ":" + pass;
    uint8_t h[32];
    nilka::crypto::sha256(s.data(), s.size(), h);
    return nilka::crypto::toHex(h, sizeof(h));
}

std::string makeHash(const std::string& pass) {
    uint8_t salt[6];
    nilka::crypto::random(salt, sizeof(salt));
    const std::string sh = nilka::crypto::toHex(salt, sizeof(salt));
    return "$5$" + sh + "$" + hashPass(sh, pass);
}

Db loadFiles() {
    AsRoot r;
    Db d;
    std::vector<std::string> lines;
    if (readLines(PASSWD, lines)) {
        for (const std::string& l : lines) {
            const auto f = split(l, ':');
            if (f.size() < 4 || f[0].empty())
                continue;
            User u;
            u.name = f[0];
            u.uid = atoi(f[2].c_str());
            u.gid = atoi(f[3].c_str());
            u.home = f.size() > 5 && !f[5].empty() ? f[5] : std::string(fs::HOME) + "/" + u.name;
            if (f.size() > 6 && !f[6].empty())
                u.shell = f[6];
            d.users.push_back(u);
        }
    }
    if (d.users.empty()) {
        d.users.push_back({"root", 0, 0, "/home/root", "/bin/sh"});
        d.users.push_back({DEFAULT_USER, 1000, 1000, std::string("/home/") + DEFAULT_USER, "/bin/sh"});
    }
    // Системний — завжди саме такий: рядок у /etc/passwd не зробить із нього root
    d.users.erase(std::remove_if(d.users.begin(), d.users.end(), [](const User& u) { return isSystem(u.name) || u.uid == SERVICE_UID; }), d.users.end());
    d.users.push_back({SERVICE_USER, SERVICE_UID, SERVICE_UID, SERVICE_HOME, "/sbin/nologin"});
    lines.clear();
    if (readLines(GROUP, lines)) {
        for (const std::string& l : lines) {
            const auto f = split(l, ':');
            if (f.size() < 3 || f[0].empty())
                continue;
            Group g;
            g.name = f[0];
            g.gid = atoi(f[2].c_str());
            if (f.size() > 3)
                for (const std::string& m : split(f[3], ','))
                    if (!m.empty())
                        g.members.push_back(m);
            d.groups.push_back(g);
        }
    }
    if (d.groups.empty()) {
        d.groups.push_back({"root", 0, {"root"}});
        d.groups.push_back({"sudo", 27, {DEFAULT_USER}});
        d.groups.push_back({DEFAULT_USER, 1000, {}});
    }
    d.groups.erase(std::remove_if(d.groups.begin(), d.groups.end(), [](const Group& g) { return g.name == SERVICE_USER || g.gid == SERVICE_UID; }), d.groups.end());
    for (Group& g : d.groups)
        g.members.erase(std::remove(g.members.begin(), g.members.end(), SERVICE_USER), g.members.end());
    d.groups.push_back({SERVICE_USER, SERVICE_UID, {}});
    lines.clear();
    if (readLines(SHADOW, lines)) {
        for (const std::string& l : lines) {
            const size_t c = l.find(':');
            if (c != std::string::npos && c > 0)
                d.shadow.push_back({l.substr(0, c), l.substr(c + 1, l.find(':', c + 1) - c - 1)});
        }
    }
    return d;
}

// Кеш: перевірка прав (хук fs) питає домашню папку на кожен запис — не читати /etc щоразу. Зміни руками — за 2 с
Db cache;
uint32_t cacheAt = 0;
bool cacheOk = false;

Db load() {
    const os::NoAppTag sys; // /etc застосункам закрита, а кеш — спільний
    std::lock_guard<std::recursive_mutex> l(dbMutex);
    const uint32_t now = os::millis();
    if (!cacheOk || now - cacheAt > 2000) {
        cache = loadFiles();
        cacheAt = now;
        cacheOk = true;
    }
    return cache;
}

bool save(const Db& d, std::string* err) {
    cacheOk = false;
    AsRoot r;
    fs::mkdir("/etc");
    auto write = [err](const char* path, const std::string& text) {
        FILE* f = fs::open(path, "w");
        if (!f) {
            if (err)
                *err = std::string("can't write ") + path;
            return false;
        }
        fwrite(text.data(), 1, text.size(), f);
        if (!fs::close(f)) {
            if (err)
                *err = std::string("can't write ") + path;
            return false;
        }
        return true;
    };
    std::string p, g, s;
    for (const User& u : d.users)
        p += u.name + ":x:" + std::to_string(u.uid) + ":" + std::to_string(u.gid) + ":" + u.name + ":" + u.home + ":" +
             u.shell + "\n";
    for (const Group& gr : d.groups) {
        g += gr.name + ":x:" + std::to_string(gr.gid) + ":";
        for (size_t i = 0; i < gr.members.size(); i++)
            g += (i ? "," : "") + gr.members[i];
        g += "\n";
    }
    for (const auto& e : d.shadow)
        s += e.first + ":" + e.second + "\n";
    return write(PASSWD, p) && write(GROUP, g) && write(SHADOW, s);
}

// Запис shadow: є — його значення; немає — типовий пароль для root і nilka, решта заблоковані без пароля
std::string shadowOf(const Db& d, const std::string& name) {
    if (isSystem(name))
        return "!";
    for (const auto& e : d.shadow)
        if (e.first == name)
            return e.second;
    if (name == "root" || name == DEFAULT_USER)
        return "$5$$" + hashPass("", DEFAULT_PASS);
    return "!";
}

// "!$5$..." -> "$5$..." (пароль вимкненого користувача)
std::string unlocked(const std::string& s) {
    return s.compare(0, 1, "!") == 0 ? s.substr(1) : s;
}

// Перед збереженням: записати й типові паролі явно (інакше зміна одного «забула» б про інших)
void materializeShadow(Db& d) {
    for (const User& u : d.users) {
        bool have = false;
        for (const auto& e : d.shadow)
            have = have || e.first == u.name;
        if (!have)
            d.shadow.push_back({u.name, shadowOf(d, u.name)});
    }
}

bool fail(std::string* err, const std::string& msg) {
    if (err)
        *err = msg;
    return false;
}

bool validName(const std::string& n) {
    if (n.empty() || n.size() > 31 || !(islower((unsigned char)n[0]) || n[0] == '_'))
        return false;
    // Зарезервовані: спільна папка /home/public і системні імена Linux
    static const char* const RESERVED[] = {"public", "shared", SERVICE_USER, "nobody", "daemon", "bin", "sys", "adm", "admin",
                                           "all", "everyone", "users", "sudo", "wheel", "tmp", "etc", "var", "usr"};
    for (const char* r : RESERVED)
        if (n == r)
            return false;
    for (char c : n)
        if (!(islower((unsigned char)c) || isdigit((unsigned char)c) || c == '_' || c == '-'))
            return false;
    return true;
}

std::string lower(std::string s) {
    for (char& c : s)
        c = char(tolower((unsigned char)c));
    return s;
}

bool under(const std::string& path, const std::string& dir) {
    if (dir.empty())
        return false;
    return path == dir || (path.size() > dir.size() && path.compare(0, dir.size(), dir) == 0 && path[dir.size()] == '/');
}

// Папки, куди пише лише root: логічні (їхня справжня ціль — теж) і справжні корені на томах
const char* const PROTECTED[] = {"/etc", "/var", "/usr", "/sys", "/rom"};
const char* const PROTECTED_REAL[] = {"/flash/etc", "/sd/etc", "/flash/var", "/sd/var", "/flash/usr", "/sd/usr", "/flash/.rom",
                                      "/sd/backup", "/flash/backup"};

// FAT не розрізняє регістр — порівнюємо без регістру (на LittleFS це лише суворіше)
bool inside(const std::string& path, const char* const* list, size_t n, bool viaReal) {
    const std::string p = lower(path), rp = lower(fs::real(path));
    for (size_t i = 0; i < n; i++) {
        const std::string d = lower(list[i]);
        if (under(p, d) || under(rp, d))
            return true;
        if (viaReal && under(rp, lower(fs::real(list[i]))))
            return true;
    }
    return false;
}

bool accessHook(const std::string& path, bool write) {
    return (write ? mayWrite(path) : mayRead(path)) && perm::mayAccess(path, write);
}

} // namespace

void begin() {
    fs::setAccessHook(accessHook);
    fs::mkdir("/var");
    fs::mkdir("/var/lib");
    // Домашні папки всіх користувачів (старт — таск root): без них nilka не створив би собі ~ сам (/home — лише root)
    fs::mkdir(fs::HOME);
    for (const User& u : list()) {
        fs::Entry e;
        if (!u.home.empty() && u.home != "/" && !fs::stat(u.home, e))
            fs::mkdir(u.home);
    }
    fs::mkdir(std::string(fs::HOME) + "/public"); // спільна папка: читати й писати — усім
}

std::vector<User> list() {
    std::lock_guard<std::recursive_mutex> l(dbMutex);
    return load().users;
}

bool find(const std::string& name, User& out) {
    for (const User& u : list())
        if (u.name == name) {
            out = u;
            return true;
        }
    return false;
}

bool byUid(int uid, User& out) {
    for (const User& u : list())
        if (u.uid == uid) {
            out = u;
            return true;
        }
    return false;
}

std::string nameOf(int uid) {
    if (uid == ROOT_UID)
        return "root";
    User u;
    return byUid(uid, u) ? u.name : std::to_string(uid);
}

bool isSystem(const std::string& name) {
    return name == SERVICE_USER;
}

std::vector<Group> groups() {
    std::lock_guard<std::recursive_mutex> l(dbMutex);
    return load().groups;
}

std::vector<std::string> groupsOf(const std::string& user) {
    std::lock_guard<std::recursive_mutex> l(dbMutex);
    const Db d = load();
    std::vector<std::string> r;
    int gid = -1;
    for (const User& u : d.users)
        if (u.name == user)
            gid = u.gid;
    for (const Group& g : d.groups)
        if (g.gid == gid)
            r.push_back(g.name);
    for (const Group& g : d.groups) {
        if (g.gid == gid)
            continue;
        for (const std::string& m : g.members)
            if (m == user) {
                r.push_back(g.name);
                break;
            }
    }
    return r;
}

bool inGroup(const std::string& user, const std::string& group) {
    for (const std::string& g : groupsOf(user))
        if (g == group)
            return true;
    return false;
}

bool check(const std::string& name, const std::string& pass) {
    std::lock_guard<std::recursive_mutex> l(dbMutex);
    const Db d = load();
    bool known = false;
    for (const User& u : d.users)
        known = known || u.name == name;
    if (!known) {
        (void)hashPass("", pass); // той самий час, що й для наявного: за часом відповіді не вгадати, чи є такий користувач
        return false;
    }
    const std::string s = shadowOf(d, name);
    if (s.compare(0, 3, "$5$") != 0)
        return false; // "!" — заблоковано
    const size_t d2 = s.find('$', 3);
    if (d2 == std::string::npos)
        return false;
    const std::string got = hashPass(s.substr(3, d2 - 3), pass), want = s.substr(d2 + 1);
    if (got.size() != want.size())
        return false;
    unsigned diff = 0; // за сталий час
    for (size_t i = 0; i < got.size(); i++)
        diff |= unsigned(uint8_t(got[i]) ^ uint8_t(want[i]));
    return diff == 0;
}

namespace {
struct Throttle {
    int fails = 0;
    uint32_t last = 0, until = 0;
};
std::mutex throttleMutex;
std::map<std::string, Throttle> throttles; // джерело -> невдачі
constexpr int FREE_TRIES = 5;
constexpr uint32_t LOCK_MS = 30000, LOCK_MAX_MS = 15 * 60 * 1000, FORGET_MS = 15 * 60 * 1000;
} // namespace

bool defaultPassword(const std::string& name) {
    return check(name, DEFAULT_PASS);
}

bool checkRemote(const std::string& name, const std::string& pass, const std::string& source) {
    const uint32_t now = os::millis();
    {
        std::lock_guard<std::mutex> l(throttleMutex);
        auto it = throttles.find(source);
        if (it != throttles.end()) {
            if (it->second.until && int32_t(it->second.until - now) > 0)
                return false;
            if (int32_t(now - it->second.last) > int32_t(FORGET_MS))
                throttles.erase(it);
        }
    }
    if (check(name, pass)) {
        std::lock_guard<std::mutex> l(throttleMutex);
        throttles.erase(source);
        return true;
    }
    std::lock_guard<std::mutex> l(throttleMutex);
    if (throttles.size() >= 32 && !throttles.count(source)) { // забути найдавніше
        auto oldest = throttles.begin();
        for (auto it = throttles.begin(); it != throttles.end(); ++it)
            if (int32_t(oldest->second.last - it->second.last) > 0)
                oldest = it;
        throttles.erase(oldest);
    }
    Throttle& t = throttles[source];
    t.fails++;
    t.last = now;
    if (t.fails >= FREE_TRIES) {
        const int k = t.fails - FREE_TRIES < 5 ? t.fails - FREE_TRIES : 5;
        uint32_t ms = LOCK_MS << k;
        if (ms > LOCK_MAX_MS)
            ms = LOCK_MAX_MS;
        t.until = now + ms;
        os::log("[auth] %s: %d failed logins, locked for %u s\n", source.c_str(), t.fails, unsigned(ms / 1000));
    }
    return false;
}

bool hasPassword(const std::string& name) {
    std::lock_guard<std::recursive_mutex> l(dbMutex);
    return unlocked(shadowOf(load(), name)).compare(0, 3, "$5$") == 0;
}

bool enabled(const std::string& name) {
    std::lock_guard<std::recursive_mutex> l(dbMutex);
    const Db d = load();
    for (const User& u : d.users)
        if (u.name == name)
            return shadowOf(d, name).compare(0, 3, "$5$") == 0;
    return false;
}

bool setEnabled(const std::string& name, bool on, std::string* err) {
    if (!isRoot())
        return fail(err, "permission denied");
    if (isSystem(name))
        return fail(err, name + ": system user");
    std::lock_guard<std::recursive_mutex> l(dbMutex);
    Db d = load();
    materializeShadow(d);
    bool known = false;
    int others = 0; // інші ввімкнені
    for (const User& u : d.users) {
        known = known || u.name == name;
        if (u.name != name && shadowOf(d, u.name).compare(0, 3, "$5$") == 0)
            others++;
    }
    if (!known)
        return fail(err, "no such user: " + name);
    for (auto& e : d.shadow) {
        if (e.first != name)
            continue;
        const std::string pass = unlocked(e.second);
        if (on) {
            if (pass.compare(0, 3, "$5$") != 0)
                return fail(err, name + ": set a password first");
            e.second = pass;
        } else {
            if (others == 0)
                return fail(err, name + ": the last enabled user");
            if (name == session())
                return fail(err, name + ": logged in now");
            e.second = "!" + pass;
        }
    }
    if (!save(d, err))
        return false;
    if (!on && autoLogin() == name)
        setAutoLogin(""); // вимкнений не входить сам — тепер вибір користувача
    return true;
}

bool setPassword(const std::string& name, const std::string& pass, std::string* err) {
    if (!isRoot() && currentName() != name)
        return fail(err, "permission denied");
    if (pass.empty())
        return fail(err, "empty password");
    if (isSystem(name))
        return fail(err, name + ": system user");
    std::lock_guard<std::recursive_mutex> l(dbMutex);
    Db d = load();
    bool known = false;
    for (const User& u : d.users)
        known = known || u.name == name;
    if (!known)
        return fail(err, "no such user: " + name);
    materializeShadow(d);
    for (auto& e : d.shadow)
        if (e.first == name) // вимкнений лишається вимкненим ("!"); без пароля ("!") — новий пароль вмикає, як passwd
            e.second = e.second.size() > 1 && e.second[0] == '!' ? "!" + makeHash(pass) : makeHash(pass);
    return save(d, err);
}

bool add(const std::string& name, std::string* err) {
    if (!isRoot())
        return fail(err, "permission denied");
    if (!validName(name))
        return fail(err, "bad user name: " + name);
    std::lock_guard<std::recursive_mutex> l(dbMutex);
    Db d = load();
    int uid = 1000;
    for (const User& u : d.users) {
        if (u.name == name)
            return fail(err, "user exists: " + name);
        if (u.uid >= uid)
            uid = u.uid + 1;
    }
    for (const Group& g : d.groups)
        if (g.gid >= uid)
            uid = g.gid + 1;
    materializeShadow(d);
    d.users.push_back({name, uid, uid, std::string(fs::HOME) + "/" + name, "/bin/sh"});
    d.groups.push_back({name, uid, {}});
    d.shadow.push_back({name, "!"});
    if (!save(d, err))
        return false;
    AsRoot r;
    fs::mkdir(fs::HOME);
    fs::mkdir(d.users.back().home); // домашня папка — одразу (su, FTP, сервіси); старий вміст лишається
    return true;
}

bool remove(const std::string& name, std::string* err) {
    if (!isRoot())
        return fail(err, "permission denied");
    if (name == "root" || isSystem(name))
        return fail(err, "can't remove " + name);
    if (name == session()) // його застосунки ще працюють
        return fail(err, name + ": logged in now");
    perm::forgetUser(name);
    std::lock_guard<std::recursive_mutex> l(dbMutex);
    Db d = load();
    materializeShadow(d);
    const size_t n = d.users.size();
    int gid = -1;
    for (const User& u : d.users)
        if (u.name == name)
            gid = u.gid;
    d.users.erase(std::remove_if(d.users.begin(), d.users.end(), [&](const User& u) { return u.name == name; }), d.users.end());
    if (d.users.size() == n)
        return fail(err, "no such user: " + name);
    d.shadow.erase(std::remove_if(d.shadow.begin(), d.shadow.end(), [&](const std::pair<std::string, std::string>& e) {
        return e.first == name;
    }), d.shadow.end());
    for (Group& g : d.groups)
        g.members.erase(std::remove(g.members.begin(), g.members.end(), name), g.members.end());
    // Особиста група (та сама назва, без учасників) — теж
    d.groups.erase(std::remove_if(d.groups.begin(), d.groups.end(), [&](const Group& g) {
        return g.name == name && g.gid == gid && g.members.empty();
    }), d.groups.end());
    if (!save(d, err))
        return false;
    if (autoLogin() == name)
        setAutoLogin("");
    return true;
}

bool addToGroup(const std::string& user, const std::string& group, std::string* err) {
    if (!isRoot())
        return fail(err, "permission denied");
    if (isSystem(user))
        return fail(err, user + ": system user");
    std::lock_guard<std::recursive_mutex> l(dbMutex);
    Db d = load();
    bool known = false;
    for (const User& u : d.users)
        known = known || u.name == user;
    if (!known)
        return fail(err, "no such user: " + user);
    for (Group& g : d.groups)
        if (g.name == group) {
            if (std::find(g.members.begin(), g.members.end(), user) == g.members.end())
                g.members.push_back(user);
            materializeShadow(d);
            return save(d, err);
        }
    return fail(err, "no such group: " + group);
}

bool removeFromGroup(const std::string& user, const std::string& group, std::string* err) {
    if (!isRoot())
        return fail(err, "permission denied");
    if (user == "root" && group == "root")
        return fail(err, "root stays in group root");
    std::lock_guard<std::recursive_mutex> l(dbMutex);
    Db d = load();
    for (Group& g : d.groups)
        if (g.name == group) {
            g.members.erase(std::remove(g.members.begin(), g.members.end(), user), g.members.end());
            materializeShadow(d);
            return save(d, err);
        }
    return fail(err, "no such group: " + group);
}

static std::atomic<uint32_t> deskSerial{0};

void desktopChanged() {
    deskSerial++;
}

uint32_t desktopSerial() {
    return deskSerial;
}

namespace {
bool copyTree(const std::string& from, const std::string& to) {
    std::vector<fs::Entry> list;
    if (!fs::list(from, list))
        return false;
    fs::mkdir(to);
    bool ok = true;
    for (const fs::Entry& e : list) {
        const std::string a = fs::join(from, e.name), b = fs::join(to, e.name);
        if (e.dir) {
            ok = copyTree(a, b) && ok;
            continue;
        }
        FILE* in = fs::open(a, "r");
        FILE* out = in ? fs::open(b, "w") : nullptr;
        char buf[512];
        size_t n;
        while (out && (n = fread(buf, 1, sizeof(buf), in)) > 0)
            ok = fwrite(buf, 1, n, out) == n && ok;
        ok = out && fs::close(out) && ok;
        if (in)
            fs::close(in);
    }
    return ok;
}
} // namespace

bool hasOwnDesktop() {
    fs::Entry e;
    return fs::stat(dataDir("desktop"), e) && e.dir;
}

std::string desktop(bool own) {
    const std::string d = dataDir("desktop");
    if (hasOwnDesktop())
        return d;
    if (!own)
        return DEFAULT_DESKTOP;
    dataDir("desktop", true);
    copyTree(DEFAULT_DESKTOP, d);
    return d;
}

void resetDesktop() {
    fs::removeAll(dataDir("desktop"));
    desktopChanged();
}

std::string icon(const std::string& name) {
    User u;
    if (!find(name, u))
        return "";
    AsRoot r; // екран входу читає чужі домашні
    std::string s;
    if (FILE* f = fs::open(u.home + "/.face", "rb")) {
        char b[160];
        const size_t n = fread(b, 1, sizeof(b) - 1, f);
        fclose(f);
        s.assign(b, n);
        while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' '))
            s.pop_back();
    }
    return s;
}

bool setIcon(const std::string& name, const std::string& value, std::string* err) {
    if (!isRoot() && currentName() != name)
        return fail(err, "permission denied");
    User u;
    if (!find(name, u))
        return fail(err, "no such user: " + name);
    AsRoot r;
    const std::string path = u.home + "/.face";
    if (value.empty())
        return fs::remove(path) || true;
    fs::mkdir(u.home);
    FILE* f = fs::open(path, "w");
    if (!f)
        return fail(err, "can't write " + path);
    fwrite(value.data(), 1, value.size(), f);
    return fs::close(f) || fail(err, "can't write " + path);
}

std::string homeOf(int uid) {
    User u;
    if (byUid(uid, u))
        return u.home;
    return std::string(fs::HOME) + "/" + nameOf(uid); // невідомий — нічия тека, а не чужа домашня
}

std::string dataHome() {
    if (isRoot()) { // інтерфейс, сервіси root — від імені того, хто зараз в інтерфейсі (до входу — nilka, видалено — root)
        const std::string s = session();
        User u;
        return find(s.empty() ? DEFAULT_USER : s, u) ? u.home : homeOf(ROOT_UID);
    }
    return homeOf(current());
}

std::string dataDir(const char* name, bool create) {
    const std::string home = dataHome(), d = home + "/" + name;
    if (create) {
        fs::mkdir(home);
        fs::mkdir(d);
    }
    return d;
}

int current() {
    return os::uid();
}

std::string currentName() {
    return nameOf(current());
}

bool isRoot() {
    return current() == ROOT_UID;
}

bool become(const std::string& name) {
    User u;
    if (!find(name, u))
        return false;
    os::setUid(u.uid);
    return true;
}

void becomeSession() {
    const std::string s = session();
    if (s.empty() || !become(s))
        os::setUid(SERVICE_UID);
}

bool isAdmin() {
    return isRoot() || canSudo(currentName());
}

bool maySeeScreen(int uid) {
    if (uid == ROOT_UID)
        return true;
    const std::string name = nameOf(uid);
    return name == session() || canSudo(name);
}

// Правило sudoers для name: файли /etc/sudoers і /etc/sudoers.d/* (не .приховані, не ~), рядок
// "ХТО ...", ХТО — ім'я або %група; "NOPASSWD:" у рядку — без пароля. # — коментар. Решту полів не розбираємо:
// рядок дає все (як ALL=(ALL) ALL). -> є правило; nopasswd — хоч одне без пароля
bool sudoersRule(const std::string& name, bool* nopasswd) {
    const os::NoAppTag sys;
    std::vector<std::string> files = {"/etc/sudoers"};
    std::vector<fs::Entry> list;
    if (fs::list("/etc/sudoers.d", list))
        for (const fs::Entry& e : list)
            if (!e.dir && e.name[0] != '.' && e.name.back() != '~')
                files.push_back("/etc/sudoers.d/" + e.name);
    bool found = false;
    if (nopasswd)
        *nopasswd = false;
    for (const std::string& p : files) {
        FILE* f = fs::open(p, "r");
        if (!f)
            continue;
        char b[256];
        while (fgets(b, sizeof(b), f)) {
            std::string l = b;
            const size_t hash = l.find('#');
            if (hash != std::string::npos)
                l.resize(hash);
            size_t s = l.find_first_not_of(" \t\r\n");
            if (s == std::string::npos)
                continue;
            const size_t e = l.find_first_of(" \t\r\n", s);
            const std::string who = l.substr(s, e == std::string::npos ? std::string::npos : e - s);
            const bool match = who[0] == '%' ? inGroup(name, who.substr(1)) : who == name;
            if (!match || e == std::string::npos)
                continue;
            found = true;
            if (nopasswd && l.find("NOPASSWD:", e) != std::string::npos)
                *nopasswd = true;
        }
        fs::close(f);
    }
    return found;
}

bool canSudo(const std::string& name) {
    if (isSystem(name)) // і під "ALL ..." у sudoers
        return false;
    return name == "root" || inGroup(name, "sudo") || sudoersRule(name, nullptr);
}

bool sudoNoPassword(const std::string& name) {
    bool np = false;
    return name == "root" || (sudoersRule(name, &np) && np);
}

bool systemPath(const std::string& path) {
    return inside(path, PROTECTED, sizeof(PROTECTED) / sizeof(PROTECTED[0]), true) ||
           inside(path, PROTECTED_REAL, sizeof(PROTECTED_REAL) / sizeof(PROTECTED_REAL[0]), false);
}

bool servicePath(const std::string& path) {
    static const char* const DIRS[] = {SERVICE_HOME, "/sd/var/lib/service", "/flash/var/lib/service"};
    return inside(path, DIRS, sizeof(DIRS) / sizeof(DIRS[0]), true);
}

// Домашня service: він сам і застосунок у своїй спільній теці (хоч би хто його запустив)
static bool mayService(const std::string& path) {
    return current() == SERVICE_UID || perm::ownDir(path);
}

bool mayWrite(const std::string& path) {
    if (isRoot())
        return true;
    if (servicePath(path))
        return mayService(path);
    if (systemPath(path))
        return false;
    // /home: лише у своїй домашній папці (справжні шляхи — і через /sd/home...)
    const std::string rp = lower(fs::real(path)), homes = lower(fs::real(fs::HOME));
    if (!under(rp, homes))
        return true;
    User u;
    return byUid(current(), u) && under(rp, lower(fs::real(u.home)));
}

bool rootOnlyPath(const std::string& path) {
    const std::string p = fs::canonical(path);
    if (systemPath(p))
        return true;
    return under(lower(fs::real(p)), lower(fs::real(homeOf(ROOT_UID))));
}

bool mayRead(const std::string& path) {
    if (isRoot())
        return true;
    if (servicePath(path))
        return mayService(path);
    // Хеші паролів і резервні копії (у них shadow і паролі WiFi) — лише root
    static const char* const SECRET[] = {SHADOW, "/flash/etc/shadow", "/sd/etc/shadow", "/sd/backup", "/flash/backup"};
    if (inside(path, SECRET, sizeof(SECRET) / sizeof(SECRET[0]), true))
        return false;
    // Домашні папки приватні: у /home видно список, свою домашню і спільну /home/public; чужі — ні
    // (історія команд, ~/.config, дані застосунків). Справжні шляхи — і через /sd/home/...
    const std::string rp = lower(fs::real(path)), homes = lower(fs::real(fs::HOME));
    if (!under(rp, homes) || rp == homes || under(rp, homes + "/public"))
        return true;
    User u;
    return byUid(current(), u) && under(rp, lower(fs::real(u.home)));
}

AsRoot::AsRoot() : prev(os::uid()) {
    os::setUid(ROOT_UID);
}

AsRoot::~AsRoot() {
    os::setUid(prev);
}

namespace {
std::mutex sessionMutex;
std::string sessionName;
}

std::string session() {
    std::lock_guard<std::mutex> l(sessionMutex);
    return sessionName;
}

void setSession(const std::string& name) {
    std::lock_guard<std::mutex> l(sessionMutex);
    sessionName = name;
    os::log("[users] session: %s\n", name.empty() ? "-" : name.c_str());
}

int sessionUid() {
    User u;
    const std::string s = session();
    return !s.empty() && find(s, u) ? u.uid : ROOT_UID;
}

bool sessionAdmin() {
    const std::string s = session();
    return s.empty() || canSudo(s);
}

std::string autoLogin() {
    return nilka::prefs::getString("ui", "autologin", DEFAULT_USER);
}

void setAutoLogin(const std::string& name) {
    nilka::prefs::putString("ui", "autologin", name);
}

namespace {
// Особисті налаштування — текстові файли в домашній папці користувача сеансу: ~/.config/nilka/<base>.conf
// (рядки key=value). Кеш на 2 с (файл можуть правити й з оболонки); запис — через fs (права: свій home або root).
struct Conf {
    uint32_t at = 0;
    std::map<std::string, std::string> kv;
};
std::mutex confMutex;
std::map<std::string, Conf> confs;
constexpr uint32_t CONF_TTL_MS = 2000;

std::string confPath(const char* base) { // "" — до входу (тоді спільне значення з NVS)
    const std::string s = session();
    User u;
    if (s.empty() || !find(s, u) || u.home.empty())
        return "";
    return u.home + "/.config/nilka/" + base + ".conf";
}

// Під confMutex
Conf& confAt(const std::string& path) {
    const os::NoAppTag sys; // ~/.config застосункам закрита, а налаштування ОС (мова, гучність) читають усі
    Conf& c = confs[path];
    const uint32_t now = os::millis();
    if (c.at && now - c.at < CONF_TTL_MS)
        return c;
    c.kv.clear();
    c.at = now ? now : 1;
    if (FILE* f = fs::open(path, "r")) {
        char line[320];
        while (fgets(line, sizeof(line), f)) {
            std::string l = line;
            while (!l.empty() && (l.back() == '\n' || l.back() == '\r'))
                l.pop_back();
            const size_t eq = l.find('=');
            if (eq != std::string::npos && eq > 0 && l[0] != '#')
                c.kv[l.substr(0, eq)] = l.substr(eq + 1);
        }
        fs::close(f);
    }
    return c;
}

bool confGet(const char* base, const char* key, std::string& out) {
    const std::string path = confPath(base);
    if (path.empty())
        return false;
    std::lock_guard<std::mutex> l(confMutex);
    const Conf& c = confAt(path);
    auto it = c.kv.find(key);
    if (it == c.kv.end())
        return false;
    out = it->second;
    return true;
}

void confPut(const char* base, const char* key, const std::string& v) {
    const std::string path = confPath(base);
    if (path.empty()) { // до входу — спільне типове значення (NVS, лише root)
        nilka::prefs::putString(base, key, v);
        return;
    }
    std::lock_guard<std::mutex> l(confMutex);
    const os::NoAppTag sys;
    Conf& c = confAt(path);
    c.kv[key] = v;
    std::string text = "# nilka: " + std::string(base) + " (key=value)\n";
    for (const auto& kv : c.kv)
        text += kv.first + "=" + kv.second + "\n";
    // ~/.config/nilka — створити (по одному рівню; уже є — mkdir просто не вдається)
    const std::string dir = fs::parent(path);
    fs::mkdir(fs::parent(dir));
    fs::mkdir(dir);
    FILE* f = fs::open(path, "w");
    if (!f) {
        os::log("[users] %s: can't write\n", path.c_str());
        c.at = 0; // перечитати з диска наступного разу
        return;
    }
    fwrite(text.data(), 1, text.size(), f);
    if (!fs::close(f))
        c.at = 0;
}
} // namespace

int prefInt(const char* base, const char* key, int def) {
    std::string v;
    if (confGet(base, key, v) && !v.empty()) {
        char* end = nullptr;
        const long n = strtol(v.c_str(), &end, 0);
        if (end && *end == 0)
            return int(n);
    }
    return nilka::prefs::getInt(base, key, def);
}

std::string prefString(const char* base, const char* key, const char* def) {
    std::string v;
    if (confGet(base, key, v))
        return v;
    return nilka::prefs::getString(base, key, def);
}

void putPrefInt(const char* base, const char* key, int v) {
    confPut(base, key, std::to_string(v));
}

void putPrefString(const char* base, const char* key, const std::string& v) {
    confPut(base, key, v);
}

AsSession::AsSession() : prev(os::uid()) {
    os::setUid(sessionUid());
}

AsSession::~AsSession() {
    os::setUid(prev);
}

} // namespace users
