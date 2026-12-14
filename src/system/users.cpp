#include "users.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>

#include <algorithm>
#include <mutex>

#include <nilka.h>

namespace fs = nilka::fs;
namespace os = nilka::os;

namespace users {

namespace {

constexpr const char* PASSWD = "/etc/passwd";
constexpr const char* GROUP = "/etc/group";
constexpr const char* SHADOW = "/etc/shadow";
constexpr const char* DEFAULT_PASS = "nilka";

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

// Запис shadow: є — його значення; немає — типовий пароль для root і nilka, решта заблоковані
std::string shadowOf(const Db& d, const std::string& name) {
    for (const auto& e : d.shadow)
        if (e.first == name)
            return e.second;
    if (name == "root" || name == DEFAULT_USER)
        return "$5$$" + hashPass("", DEFAULT_PASS);
    return "!";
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
const char* const PROTECTED_REAL[] = {"/flash/etc", "/sd/etc", "/flash/var", "/sd/var", "/flash/usr", "/sd/usr", "/flash/.rom"};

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
    return write ? mayWrite(path) : mayRead(path);
}

} // namespace

void begin() {
    fs::setAccessHook(accessHook);
    // Домашні папки всіх користувачів (старт — таск root): без них nilka не створив би собі ~ сам (/home — лише root)
    fs::mkdir(fs::HOME);
    for (const User& u : list()) {
        fs::Entry e;
        if (!u.home.empty() && u.home != "/" && !fs::stat(u.home, e))
            fs::mkdir(u.home);
    }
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
    if (!known)
        return false;
    const std::string s = shadowOf(d, name);
    if (s.compare(0, 3, "$5$") != 0)
        return false; // "!" — заблоковано
    const size_t d2 = s.find('$', 3);
    if (d2 == std::string::npos)
        return false;
    return hashPass(s.substr(3, d2 - 3), pass) == s.substr(d2 + 1);
}

bool hasPassword(const std::string& name) {
    std::lock_guard<std::recursive_mutex> l(dbMutex);
    return shadowOf(load(), name).compare(0, 3, "$5$") == 0;
}

bool setPassword(const std::string& name, const std::string& pass, std::string* err) {
    if (!isRoot() && currentName() != name)
        return fail(err, "permission denied");
    if (pass.empty())
        return fail(err, "empty password");
    std::lock_guard<std::recursive_mutex> l(dbMutex);
    Db d = load();
    bool known = false;
    for (const User& u : d.users)
        known = known || u.name == name;
    if (!known)
        return fail(err, "no such user: " + name);
    materializeShadow(d);
    for (auto& e : d.shadow)
        if (e.first == name)
            e.second = makeHash(pass);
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
    if (name == "root")
        return fail(err, "can't remove root");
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
    return save(d, err);
}

bool addToGroup(const std::string& user, const std::string& group, std::string* err) {
    if (!isRoot())
        return fail(err, "permission denied");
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

std::string homeOf(int uid) {
    User u;
    if (byUid(uid, u))
        return u.home;
    return uid == ROOT_UID ? std::string(fs::HOME) + "/root" : std::string(fs::HOME) + "/" + DEFAULT_USER;
}

std::string dataHome() {
    if (isRoot()) {
        User u;
        return find(DEFAULT_USER, u) ? u.home : std::string(fs::HOME) + "/" + DEFAULT_USER;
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

bool canSudo(const std::string& name) {
    return name == "root" || inGroup(name, "sudo");
}

bool mayWrite(const std::string& path) {
    if (isRoot())
        return true;
    if (inside(path, PROTECTED, sizeof(PROTECTED) / sizeof(PROTECTED[0]), true) ||
        inside(path, PROTECTED_REAL, sizeof(PROTECTED_REAL) / sizeof(PROTECTED_REAL[0]), false))
        return false;
    // /home: лише у своїй домашній папці (справжні шляхи — і через /sd/home...)
    const std::string rp = lower(fs::real(path)), homes = lower(fs::real(fs::HOME));
    if (!under(rp, homes))
        return true;
    User u;
    return byUid(current(), u) && under(rp, lower(fs::real(u.home)));
}

bool mayRead(const std::string& path) {
    if (isRoot())
        return true;
    static const char* const SECRET[] = {SHADOW, "/flash/etc/shadow", "/sd/etc/shadow"};
    return !inside(path, SECRET, 3, true);
}

AsRoot::AsRoot() : prev(os::uid()) {
    os::setUid(ROOT_UID);
}

AsRoot::~AsRoot() {
    os::setUid(prev);
}

} // namespace users
