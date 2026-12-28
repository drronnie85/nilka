// Спільне для ESP і симулятора: шляхи, сортування, розміри.
#include <ctype.h>
#include <errno.h>
#include <string.h>

#include <algorithm>
#include <map>
#include <mutex>

#include "filesystem.h"
#include <stdio.h>

#include <vector>
#ifdef NILKA_SIM
#include <fcntl.h>
#include <io.h>
#include <future>
#include <thread>
#else
#include <unistd.h>
#endif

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
const char* usrSource() {
    return mounted(SD) ? "/sd/usr" : "/flash/usr";
}
// /home без рядка у fstab
const char* homeSource() {
    return mounted(SD) ? "/sd/home" : "/flash/home";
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
    mkdir(usrSource());
}

bool builtin(const std::string& target) {
    return target == ETC || target == TMP || target == VAR || target == USR;
}

void ensureLoaded() {
    if (loaded && loadedSd == mounted(SD))
        return;
    table.clear();
    table.push_back({etcSource(), ETC, false});
    table.push_back({tmpSource(), TMP, false});
    table.push_back({varSource(), VAR, false});
    table.push_back({usrSource(), USR, false});
    if (!mounted(FLASH) && !mounted(SD)) { // fs::begin ще попереду — лише вбудовані, не кешуємо
        table.push_back({homeSource(), HOME, false});
        loaded = false;
        return;
    }
    loaded = true;
    loadedSd = mounted(SD);
    const std::vector<std::string> lines = readLines(FSTAB);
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
        table.push_back({homeSource(), HOME, false});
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
    lines.push_back("# options: bind | bind,ro. Без рядка для /home — /sd/home (без картки /flash/home); /etc — завжди /sd/etc (без картки /flash/etc).");
    lines.push_back("# Змінюють mount/umount; можна правити руками (діє після перезапуску).");
    for (const Mount& m : table)
        // типова /home — без рядка: інакше прибило б до картки
        if (!builtin(m.target) && !(m.target == HOME && m.source == homeSource() && !m.readOnly))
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
    return m && m->target == HOME ? m->source : std::string(homeSource());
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
        table.push_back({homeSource(), HOME, false});
    return saveTable();
}

bool readOnly(const std::string& path) {
    const Mount* m = mountFor(path);
    return m && m->readOnly;
}

namespace {
AccessHook accessHook = nullptr;
} // namespace

// FAT (і Win32 у симуляторі) відкидає крапки й пробіли в кінці кожної частини шляху: "/sd/etc./shadow." — той самий
// файл, що "/sd/etc/shadow". Хук порівнює рядки — тож показуємо йому шлях без них, інакше обхід заборон.
std::string canonical(const std::string& path) {
    std::string out;
    size_t i = 0;
    while (i <= path.size()) {
        size_t e = path.find('/', i);
        if (e == std::string::npos)
            e = path.size();
        std::string part = path.substr(i, e - i);
        if (part != "." && part != "..")
            while (!part.empty() && (part.back() == '.' || part.back() == ' '))
                part.pop_back();
        out += part;
        if (e < path.size())
            out += '/';
        i = e + 1;
    }
    return out;
}

namespace {
bool allowed(const std::string& path, bool write) {
    if (!accessHook || accessHook(canonical(path), write))
        return true;
    errno = EACCES;
    return false;
}
} // namespace

void setAccessHook(AccessHook hook) {
    accessHook = hook;
}

bool writable(const std::string& path, const char* mode) {
    if (mode && !strchr(mode, 'w') && !strchr(mode, 'a') && !strchr(mode, '+'))
        return allowed(path, false);
    if (isVirtual(path) || under(path, ROM))
        return false;
    return !readOnly(path) && allowed(path, true);
}

// ---------------------------------------------------------------- /proc, /sys, /dev

namespace {

std::mutex& vMutex() {
    static std::mutex m;
    return m;
}

std::map<std::string, VirtualFile>& vTable() {
    static std::map<std::string, VirtualFile> t;
    return t;
}

bool findVirtual(const std::string& path, VirtualFile& out) {
    std::lock_guard<std::mutex> l(vMutex());
    const auto it = vTable().find(path);
    if (it == vTable().end())
        return false;
    out = it->second;
    return true;
}

// Є віртуальні файли глибше за dir (тобто dir — папка)
bool virtualDir(const std::string& dir) {
    if (dir == PROC || dir == SYS || dir == DEV)
        return true;
    std::lock_guard<std::mutex> l(vMutex());
    const std::string pre = dir + "/";
    const auto it = vTable().lower_bound(pre);
    return it != vTable().end() && it->first.compare(0, pre.size(), pre) == 0;
}

#ifdef NILKA_SIM
// Симулятор (MSVC без fopencookie): анонімний pipe + потік. Запис: потік збирає все до закриття і викликає обробник
// (після fclose, асинхронно). Потік читання: пише, поки читач не закриє свій кінець.
// Результати обробників запису: fs::close чекає свій (інакше наступне читання могло б випередити запис)
std::mutex writersMutex;
std::map<FILE*, std::shared_future<bool>> writers;

FILE* openWriter(std::function<bool(const std::string&)> fn) {
    int fds[2];
    if (_pipe(fds, 4096, _O_BINARY) != 0)
        return nullptr;
    auto done = std::make_shared<std::promise<bool>>();
    std::shared_future<bool> result = done->get_future().share();
    std::thread([rfd = fds[0], fn, done] {
        std::string s;
        char b[512];
        int n;
        while ((n = _read(rfd, b, sizeof(b))) > 0)
            s.append(b, size_t(n));
        _close(rfd);
        done->set_value(fn(s));
    }).detach();
    FILE* f = _fdopen(fds[1], "wb");
    if (f) {
        std::lock_guard<std::mutex> l(writersMutex);
        writers[f] = result;
    }
    return f;
}

FILE* openStream(std::function<size_t(uint8_t*, size_t)> fn) {
    int fds[2];
    if (_pipe(fds, 4096, _O_BINARY) != 0)
        return nullptr;
    std::thread([wfd = fds[1], fn] {
        uint8_t b[512];
        for (;;) {
            const size_t n = fn(b, sizeof(b));
            if (n == 0 || _write(wfd, b, unsigned(n)) <= 0)
                break;
        }
        _close(wfd);
    }).detach();
    return _fdopen(fds[0], "rb");
}
#else
struct WriterCookie {
    std::string data;
    std::function<bool(const std::string&)> fn;
};

FILE* openWriter(std::function<bool(const std::string&)> fn) {
    cookie_io_functions_t io = {};
    io.write = [](void* c, const char* b, size_t n) -> ssize_t {
        static_cast<WriterCookie*>(c)->data.append(b, n);
        return ssize_t(n);
    };
    io.close = [](void* c) -> int {
        auto* w = static_cast<WriterCookie*>(c);
        const bool ok = w->fn(w->data);
        delete w;
        return ok ? 0 : -1;
    };
    auto* w = new WriterCookie{std::string(), std::move(fn)};
    FILE* f = fopencookie(w, "w", io);
    if (!f)
        delete w;
    return f;
}

FILE* openStream(std::function<size_t(uint8_t*, size_t)> fn) {
    cookie_io_functions_t io = {};
    io.read = [](void* c, char* b, size_t n) -> ssize_t {
        return ssize_t((*static_cast<std::function<size_t(uint8_t*, size_t)>*>(c))(reinterpret_cast<uint8_t*>(b), n));
    };
    io.close = [](void* c) -> int {
        delete static_cast<std::function<size_t(uint8_t*, size_t)>*>(c);
        return 0;
    };
    auto* fp = new std::function<size_t(uint8_t*, size_t)>(std::move(fn));
    FILE* f = fopencookie(fp, "r", io);
    if (!f)
        delete fp;
    return f;
}
#endif

// Вміст на читання — у тимчасовий FILE*
FILE* openData(const std::string& data) {
#ifdef NILKA_SIM
    char name[L_tmpnam_s];
    if (tmpnam_s(name, sizeof(name)) != 0)
        return nullptr;
    FILE* f = fopen(name, "w+bD"); // зникне після fclose
#else
    FILE* f = fmemopen(nullptr, data.size() + 1, "w+");
#endif
    if (f) {
        fwrite(data.data(), 1, data.size(), f);
        rewind(f);
    }
    return f;
}

} // namespace

long readDirect(FILE* f, void* buf, size_t n) {
#ifdef _WIN32
    const size_t got = fread(buf, 1, n, f);
    return !got && ferror(f) ? -1 : long(got);
#else
    size_t got = 0;
    while (got < n) {
        const auto r = ::read(fileno(f), static_cast<uint8_t*>(buf) + got, n - got);
        if (r < 0)
            return got ? long(got) : -1;
        if (!r)
            break;
        got += size_t(r);
    }
    return long(got);
#endif
}

bool close(FILE* f) {
    if (!f)
        return false;
#ifdef NILKA_SIM
    std::shared_future<bool> result;
    {
        std::lock_guard<std::mutex> l(writersMutex);
        auto it = writers.find(f);
        if (it != writers.end()) {
            result = it->second;
            writers.erase(it);
        }
    }
    const bool closed = fclose(f) == 0;
    return result.valid() ? result.get() && closed : closed;
#else
    return fclose(f) == 0;
#endif
}

bool isVirtual(const std::string& path) {
    if (under(path, PROC) || under(path, SYS) || under(path, DEV))
        return true;
    VirtualFile f; // окремий віртуальний файл у звичайній папці (/etc/hostname)
    return findVirtual(trimSlash(path), f);
}

void addVirtual(const std::string& path, VirtualFile f) {
    std::lock_guard<std::mutex> l(vMutex());
    vTable()[path] = std::move(f);
}

void addProc(const std::string& name, std::function<std::string()> gen) {
    VirtualFile f;
    f.read = std::move(gen);
    addVirtual(std::string(PROC) + "/" + name, std::move(f));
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
    if (!isVirtual(d))
        return false;
    ok = virtualDir(d);
    if (!ok)
        return true;
    out.clear();
    std::vector<std::pair<std::string, VirtualFile>> files;
    std::vector<std::string> dirs;
    {
        std::lock_guard<std::mutex> l(vMutex());
        const std::string pre = d + "/";
        for (auto it = vTable().lower_bound(pre); it != vTable().end() && it->first.compare(0, pre.size(), pre) == 0; ++it) {
            const std::string rest = it->first.substr(pre.size());
            const size_t slash = rest.find('/');
            if (slash == std::string::npos)
                files.push_back({rest, it->second});
            else if (dirs.empty() || dirs.back() != rest.substr(0, slash))
                dirs.push_back(rest.substr(0, slash));
        }
    }
    for (const std::string& n : dirs)
        out.push_back({n, true, 0});
    for (auto& f : files)
        out.push_back({f.first, false, f.second.read ? f.second.read().size() : 0});
    if (d == DEV)
        out.push_back({"null", false, 0});
    sortEntries(out);
    return true;
}

bool virtualStat(const std::string& path, Entry& out, bool& ok) {
    const std::string p = trimSlash(path);
    if (!isVirtual(p))
        return false;
    if (p == DEV_NULL) {
        out = {"null", false, 0};
        ok = true;
        return true;
    }
    VirtualFile f;
    if (findVirtual(p, f)) {
        out = {basename(p), false, f.read ? f.read().size() : 0};
        ok = true;
    } else {
        ok = virtualDir(p);
        if (ok)
            out = {basename(p), true, 0};
    }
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
    if (!isVirtual(p))
        return false;
    VirtualFile v;
    if (!findVirtual(p, v))
        return true;
    if (strchr(mode, 'w') || strchr(mode, 'a') || strchr(mode, '+')) {
        if (v.write && allowed(p, true))
            f = openWriter(v.write);
        return true;
    }
    if (!allowed(p, false))
        return true;
    if (v.stream)
        f = openStream(v.stream);
    else if (v.read)
        f = openData(v.read());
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
    r.push_back(SYS);
    r.push_back(DEV);
    return r;
}

void addMountPoints(const std::string& dir, std::vector<Entry>& out) {
    ensureLoaded();
    const std::string d = trimSlash(dir);
    // Окремі віртуальні файли цієї папки (/etc/hostname) — замість справжніх з тим самим ім'ям
    std::vector<std::pair<std::string, VirtualFile>> vf;
    {
        std::lock_guard<std::mutex> l(vMutex());
        const std::string pre = d + "/";
        for (auto it = vTable().lower_bound(pre); it != vTable().end() && it->first.compare(0, pre.size(), pre) == 0; ++it)
            if (it->first.find('/', pre.size()) == std::string::npos)
                vf.push_back({it->first.substr(pre.size()), it->second});
    }
    for (auto& f : vf) {
        out.erase(std::remove_if(out.begin(), out.end(), [&](const Entry& e) { return e.name == f.first; }), out.end());
        out.push_back({f.first, false, f.second.read ? f.second.read().size() : 0});
    }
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
    // Відносна ціль — від теки ярлика; "схема:ім'я" (ui:files) — як є
    const size_t colon = t.find(':');
    if (!t.empty() && t[0] != '/' && (colon == std::string::npos || t.find('/') < colon))
        t = resolve(parent(linkFile), t);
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

std::string resolve(const std::string& dir, const std::string& rel) {
    const std::string p = !rel.empty() && rel[0] == '/' ? rel : join(dir, rel);
    std::vector<std::string> parts;
    size_t i = 0;
    while (i <= p.size()) {
        const size_t j = std::min(p.find('/', i), p.size());
        const std::string part = p.substr(i, j - i);
        if (part == "..") {
            if (!parts.empty())
                parts.pop_back();
        } else if (!part.empty() && part != ".") {
            parts.push_back(part);
        }
        i = j + 1;
    }
    std::string out;
    for (const std::string& s : parts)
        out += "/" + s;
    return out.empty() ? "/" : out;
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
