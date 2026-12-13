// Спільне для ESP і симулятора: шляхи, сортування, розміри.
#include <ctype.h>
#include <string.h>

#include <algorithm>
#include <map>
#include <mutex>

#include "filesystem.h"
#include <stdio.h>

#include <vector>

#ifdef NILKA_SIM
#include <stdlib.h>
#endif

namespace nilka {
namespace fs {

namespace {

bool under(const std::string& path, const char* root) {
    const size_t n = strlen(root);
    return path.compare(0, n, root) == 0 && (path.size() == n || path[n] == '/');
}

constexpr const char* FSTAB = "/etc/fstab";
constexpr const char* OLD_FSTAB = "/flash/etc/fstab"; // до перенесення /etc на SD
constexpr const char* DEFAULT_HOME = "/sd/home";

// Поля рядка fstab (пробіли/таби); коментар чи порожній — нуль полів
std::vector<std::string> fields(const std::string& line) {
    std::vector<std::string> f;
    size_t i = 0;
    while (i < line.size()) {
        while (i < line.size() && (line[i] == ' ' || line[i] == '\t' || line[i] == '\r'))
            i++;
        if (i >= line.size() || line[i] == '#')
            break;
        size_t e = i;
        while (e < line.size() && line[e] != ' ' && line[e] != '\t' && line[e] != '\r')
            e++;
        f.push_back(line.substr(i, e - i));
        i = e;
    }
    return f;
}

std::vector<std::string> readLines(const char* path) {
    std::vector<std::string> lines;
    if (FILE* f = open(path, "r")) {
        char buf[256];
        while (fgets(buf, sizeof(buf), f)) {
            std::string l = buf;
            while (!l.empty() && (l.back() == '\n' || l.back() == '\r'))
                l.pop_back();
            lines.push_back(l);
        }
        fclose(f);
    }
    return lines;
}

// Таблиця bind-монтувань (з fstab). source — справжній шлях на /flash чи /sd (уже без псевдонімів).
std::vector<Mount> table;
bool loaded = false;
bool loadedSd = false; // з картою чи без — /etc на різних томах, тож при зміні — перечитати

// /etc — вбудований bind: /sd/etc (переживає перезапис flash), без картки — /flash/etc
const char* etcSource() {
    return mounted(SD) ? "/sd/etc" : "/flash/etc";
}
const char* tmpSource() {
    return mounted(SD) ? "/sd/tmp" : "/flash/tmp";
}
const char* varSource() {
    return mounted(SD) ? "/sd/var" : "/flash/var";
}
bool tmpCleared[2] = {false, false}; // flash, sd — кожен том чистимо раз за запуск

// /tmp цього запуску: стерти залишки минулого й створити папку (таблиця вже готова — рекурсії немає)
void prepareTmp() {
    const bool sd = mounted(SD);
    if (tmpCleared[sd] || !mounted(sd ? SD : FLASH))
        return;
    tmpCleared[sd] = true;
    removeAll(tmpSource());
    mkdir(tmpSource());
    mkdir(varSource());
    mkdir(std::string(varSource()) + "/log");
}

bool builtin(const std::string& target) {
    return target == ETC || target == TMP || target == VAR;
}

void ensureLoaded() {
    if (loaded && loadedSd == mounted(SD))
        return;
    table.clear();
    table.push_back({etcSource(), ETC, false});
    table.push_back({tmpSource(), TMP, false});
    table.push_back({varSource(), VAR, false});
    if (!mounted(FLASH) && !mounted(SD)) { // fs::begin ще попереду — лише вбудовані, не кешуємо
        table.push_back({DEFAULT_HOME, HOME, false});
        loaded = false;
        return;
    }
    loaded = true;
    loadedSd = mounted(SD);
    std::vector<std::string> lines = readLines(FSTAB);
    if (lines.empty())
        lines = readLines(OLD_FSTAB);
    for (const std::string& l : lines) {
        const auto f = fields(l);
        // SRC DST TYPE OPTIONS: лише bind
        if (f.size() < 2 || f[0].empty() || f[0][0] != '/' || f[1].empty() || f[1][0] != '/')
            continue;
        const std::string opts = f.size() >= 4 ? "," + f[3] + "," : ",bind,";
        if (opts.find(",bind,") == std::string::npos || builtin(f[1]))
            continue;
        table.push_back({f[0], f[1], opts.find(",ro,") != std::string::npos});
    }
    bool home = false;
    for (const Mount& m : table)
        home = home || m.target == HOME;
    if (!home)
        table.push_back({DEFAULT_HOME, HOME, false});
    prepareTmp();
}

// Найглибша точка монтування, під якою лежить path; nullptr — жодна
const Mount* mountFor(const std::string& path) {
    ensureLoaded();
    const Mount* best = nullptr;
    for (const Mount& m : table)
        if (under(path, m.target.c_str()) && (!best || m.target.size() > best->target.size()))
            best = &m;
    return best;
}

std::string trimSlash(std::string p) {
    while (p.size() > 1 && p.back() == '/')
        p.pop_back();
    return p;
}

bool saveTable() {
    std::vector<std::string> lines;
    lines.push_back("# <source> <mountpoint> <type> <options> — bind: будь-яка папка/файл з /flash чи /sd у будь-який шлях");
    lines.push_back("# options: bind | bind,ro. Без рядка для /home — /sd/home; /etc — завжди /sd/etc (без картки /flash/etc).");
    lines.push_back("# Змінюють mount/umount; можна правити руками (діє після перезапуску).");
    for (const Mount& m : table)
        if (!builtin(m.target))
            lines.push_back(m.source + " " + m.target + " none " + (m.readOnly ? "bind,ro" : "bind"));
    mkdir(ETC);
    FILE* f = open(FSTAB, "w");
    if (!f)
        return false;
    for (const std::string& l : lines)
        fprintf(f, "%s\n", l.c_str());
    fclose(f);
    return true;
}

} // namespace

const char* volumeOf(const std::string& path) {
    if (under(path, ROM)) // на ESP real() веде в /flash/.rom, але це окремий том (лише читання)
        return ROM;
    const std::string p = real(path);
    if (under(p, FLASH))
        return FLASH;
    if (under(p, SD))
        return SD;
    return nullptr;
}

std::string home() {
    const Mount* m = mountFor(HOME);
    return m && m->target == HOME ? m->source : std::string(DEFAULT_HOME);
}

bool setHome(const std::string& target) {
    return fs::bind(target, HOME, false, nullptr);
}

std::string real(const std::string& path) {
#ifndef NILKA_SIM
    if (under(path, ROM)) // вбудовані файли обслуговує проксі /flash (filesystem_esp.cpp)
        return std::string(FLASH) + "/.rom" + path.substr(strlen(ROM));
#endif
    const Mount* m = mountFor(path);
    return m ? m->source + path.substr(m->target.size()) : path;
}

std::vector<Mount> mounts() {
    ensureLoaded();
    return table;
}

bool bind(const std::string& source, const std::string& target, bool readOnly, std::string* err) {
    auto fail = [err](const char* e) {
        if (err)
            *err = e;
        return false;
    };
    const std::string dst = trimSlash(target);
    const std::string src = trimSlash(real(trimSlash(source))); // через інший bind — до справжнього
    if (src.empty() || src[0] != '/' || dst.empty() || dst[0] != '/')
        return fail("paths must be absolute");
    if (!(under(src, FLASH) || under(src, SD)))
        return fail("source must be on /flash or /sd");
    if (dst == "/" || dst == FLASH || dst == SD || builtin(dst))
        return fail("can't mount over /, /flash, /sd, /etc, /tmp or /var");
    if (under(dst, src.c_str()) || under(src, dst.c_str()))
        return fail("source and target overlap");
    Entry st;
    const size_t slash = dst.rfind('/');
    if (slash > 0 && !stat(dst.substr(0, slash), st))
        return fail("target folder doesn't exist");
    if (dst == HOME)
        mkdir(src); // домашня папка — створити, якщо нема
    if (!stat(src, st))
        return fail("source not found");
    ensureLoaded();
    bool found = false;
    for (Mount& m : table)
        if (m.target == dst) {
            m.source = src;
            m.readOnly = readOnly;
            found = true;
        }
    if (!found)
        table.push_back({src, dst, readOnly});
    if (!saveTable())
        return fail("can't write /flash/etc/fstab");
    return true;
}

bool unbind(const std::string& target) {
    ensureLoaded();
    const std::string dst = trimSlash(target);
    if (builtin(dst))
        return false;
    const size_t n = table.size();
    table.erase(std::remove_if(table.begin(), table.end(), [&](const Mount& m) {
        return m.target == dst;
    }), table.end());
    if (table.size() == n)
        return false;
    if (dst == HOME) // /home є завжди
        table.push_back({DEFAULT_HOME, HOME, false});
    return saveTable();
}

bool readOnly(const std::string& path) {
    const Mount* m = mountFor(path);
    return m && m->readOnly;
}

bool writable(const std::string& path, const char* mode) {
    if (mode && !strchr(mode, 'w') && !strchr(mode, 'a') && !strchr(mode, '+'))
        return true;
    if (under(path, PROC) || under(path, ROM))
        return false;
    return !readOnly(path);
}

// ---------------------------------------------------------------- /proc, /dev/null

namespace {

std::mutex& procMutex() {
    static std::mutex m;
    return m;
}

std::map<std::string, std::function<std::string()>>& procTable() {
    static std::map<std::string, std::function<std::string()>> t;
    return t;
}

bool procGen(const std::string& path, std::string& data) {
    if (path.size() <= strlen(PROC) + 1)
        return false;
    std::function<std::string()> gen;
    {
        std::lock_guard<std::mutex> l(procMutex());
        const auto it = procTable().find(path.substr(strlen(PROC) + 1));
        if (it == procTable().end())
            return false;
        gen = it->second;
    }
    data = gen();
    return true;
}

} // namespace

void addProc(const std::string& name, std::function<std::string()> gen) {
    std::lock_guard<std::mutex> l(procMutex());
    procTable()[name] = std::move(gen);
}

void sortEntries(std::vector<Entry>& v); // нижче

bool virtualList(const std::string& dir, std::vector<Entry>& out, bool& ok) {
    const std::string d = trimSlash(dir);
    if (d.empty() || d == "/") { // віртуальний корінь: змонтовані корені (home sd flash etc ... rom proc), як ls /
        out.clear();
        for (const std::string& r : roots()) {
            Entry e;
            if (mounted(r.c_str()) && stat(r, e))
                out.push_back({r.substr(1), e.dir, e.size});
        }
        sortEntries(out);
        ok = true;
        return true;
    }
    if (d == "/dev") {
        out = {{"null", false, 0}};
        ok = true;
        return true;
    }
    if (d != PROC)
        return false;
    out.clear();
    std::vector<std::string> names;
    {
        std::lock_guard<std::mutex> l(procMutex());
        for (const auto& kv : procTable())
            names.push_back(kv.first);
    }
    for (const std::string& n : names)
        out.push_back({n, false, 0});
    ok = true;
    return true;
}

bool virtualStat(const std::string& path, Entry& out, bool& ok) {
    const std::string p = trimSlash(path);
    if (p == PROC || p == "/dev") {
        out = {basename(p), true, 0};
        ok = true;
        return true;
    }
    if (p == DEV_NULL) {
        out = {"null", false, 0};
        ok = true;
        return true;
    }
    if (!under(p, PROC))
        return false;
    std::string data;
    ok = procGen(p, data);
    if (ok)
        out = {basename(p), false, data.size()};
    return true;
}

bool virtualOpen(const std::string& path, const char* mode, FILE*& f) {
    const std::string p = trimSlash(path);
    f = nullptr;
    if (p == DEV_NULL) {
#ifdef NILKA_SIM
        f = fopen("NUL", mode);
#else
        f = fopen("/dev/null", mode);
#endif
        return true;
    }
    if (!under(p, PROC) && p != "/dev")
        return false;
    std::string data;
    if (strchr(mode, 'w') || strchr(mode, 'a') || strchr(mode, '+') || !procGen(p, data))
        return true;
#ifdef NILKA_SIM
    // тимчасовий файл, що зникне після fclose
    char name[L_tmpnam_s];
    if (tmpnam_s(name, sizeof(name)) != 0)
        return true;
    f = fopen(name, "w+bD");
#else
    f = fmemopen(nullptr, data.size() + 1, "w+");
#endif
    if (f) {
        fwrite(data.data(), 1, data.size(), f);
        rewind(f);
    }
    return true;
}

bool isMountPoint(const std::string& path) {
    ensureLoaded();
    for (const Mount& m : table)
        if (m.target == path)
            return true;
    return false;
}

std::vector<std::string> roots() {
    ensureLoaded();
    std::vector<std::string> r = {HOME, SD, FLASH};
    for (const Mount& m : table)
        if (m.target.find('/', 1) == std::string::npos && std::find(r.begin(), r.end(), m.target) == r.end())
            r.push_back(m.target);
    r.push_back(ROM);
    r.push_back(PROC);
    return r;
}

void addMountPoints(const std::string& dir, std::vector<Entry>& out) {
    ensureLoaded();
    const std::string d = trimSlash(dir);
    for (const Mount& m : table) {
        const size_t slash = m.target.rfind('/');
        if (slash == std::string::npos || (slash == 0 ? std::string("/") : m.target.substr(0, slash)) != d)
            continue;
        const std::string name = m.target.substr(slash + 1);
        bool have = false;
        for (const Entry& e : out)
            have = have || e.name == name;
        Entry st;
        if (!have && stat(m.source, st))
            out.push_back({name, st.dir, st.size});
    }
}

bool isLink(const std::string& path) {
    return path.size() > 5 && path.compare(path.size() - 5, 5, ".link") == 0;
}

std::string readLink(const std::string& linkFile) {
    std::string t;
    if (FILE* f = open(linkFile, "r")) {
        char b[256];
        if (fgets(b, sizeof(b), f))
            t = b;
        fclose(f);
    }
    while (!t.empty() && (t.back() == '\n' || t.back() == '\r' || t.back() == ' '))
        t.pop_back();
    return t;
}

std::string readLinkArgs(const std::string& linkFile) {
    std::string t;
    if (FILE* f = open(linkFile, "r")) {
        char b[256];
        if (fgets(b, sizeof(b), f) && fgets(b, sizeof(b), f))
            t = b;
        fclose(f);
    }
    while (!t.empty() && (t.back() == '\n' || t.back() == '\r' || t.back() == ' '))
        t.pop_back();
    return t;
}

std::string makeLink(const std::string& dir, const std::string& target, const std::string& args) {
    mkdir(dir);
    const std::string base = basename(target);
    std::string p = join(dir, base + ".link");
    Entry e;
    for (int n = 2; stat(p, e); n++)
        p = join(dir, base + "-" + std::to_string(n) + ".link");
    FILE* f = open(p, "w");
    if (!f)
        return "";
    fprintf(f, "%s\n", target.c_str());
    if (!args.empty())
        fprintf(f, "%s\n", args.c_str());
    fclose(f);
    return p;
}

bool removeAll(const std::string& path) {
    Entry e;
    if (!stat(path, e))
        return false;
    if (e.dir) {
        std::vector<Entry> items;
        list(path, items);
        for (const Entry& c : items)
            removeAll(join(path, c.name));
    }
    return remove(path);
}

std::string join(const std::string& dir, const std::string& name) {
    if (dir.empty())
        return name;
    if (dir.back() == '/')
        return dir + name;
    return dir + "/" + name;
}

std::string parent(const std::string& path) {
    const size_t p = path.find_last_of('/');
    if (p == std::string::npos || p == 0)
        return "/";
    return path.substr(0, p);
}

std::string basename(const std::string& path) {
    const size_t p = path.find_last_of('/');
    return p == std::string::npos ? path : path.substr(p + 1);
}

std::string formatSize(uint64_t b) {
    char buf[24];
    if (b < 1024)
        snprintf(buf, sizeof(buf), "%u B", unsigned(b));
    else if (b < 1024 * 1024)
        snprintf(buf, sizeof(buf), "%.1f KB", b / 1024.0);
    else if (b < 1024ull * 1024 * 1024)
        snprintf(buf, sizeof(buf), "%.1f MB", b / (1024.0 * 1024));
    else
        snprintf(buf, sizeof(buf), "%.2f GB", b / (1024.0 * 1024 * 1024));
    return buf;
}

// Для list(): папки спершу, далі за іменем без регістру
void sortEntries(std::vector<Entry>& v) {
    std::sort(v.begin(), v.end(), [](const Entry& a, const Entry& b) {
        if (a.dir != b.dir)
            return a.dir;
        const size_t n = std::min(a.name.size(), b.name.size());
        for (size_t i = 0; i < n; i++) {
            const int ca = tolower(uint8_t(a.name[i])), cb = tolower(uint8_t(b.name[i]));
            if (ca != cb)
                return ca < cb;
        }
        return a.name.size() < b.name.size();
    });
}

} // namespace fs
} // namespace nilka
