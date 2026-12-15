// Віддалений бік scp (класичний протокол rcp: scp -O): -t — прийняти, -f — віддати. Права — uid таску (хук fs).
#include <stdio.h>
#include <stdlib.h>

#include <algorithm>
#include <vector>

#include "pipe.h"

namespace ssh {

namespace {

namespace fs = nilka::fs;
constexpr size_t CHUNK = 8192;
constexpr size_t VIRTUAL_MAX = 256 * 1024; // /proc, /sys: розмір наперед невідомий — читаємо в пам'ять

std::string base(const std::string& p) {
    const size_t i = p.find_last_of('/');
    return i == std::string::npos ? p : p.substr(i + 1);
}

std::string join(const std::string& d, const std::string& n) {
    return d.empty() || d.back() == '/' ? d + n : d + "/" + n;
}

struct Scp {
    Pipe& p;
    bool recursive = false;
    bool failed = false;
    std::vector<char> buf;

    explicit Scp(Pipe& p) : p(p), buf(CHUNK) {
    }

    void put(const void* d, size_t n) {
        p.write(static_cast<const char*>(d), n, false);
        p.throttle();
    }
    void put(const std::string& s) {
        put(s.data(), s.size());
    }
    void ack() {
        put("", 1);
    }
    void error(const std::string& s) {
        failed = true;
        put("\x01"
            "scp: " +
            s + "\n");
    }
    bool line(std::string& s) {
        s.clear();
        char c;
        while (p.readAll(&c, 1)) {
            if (c == '\n')
                return true;
            if (s.size() > 1024)
                return false;
            s += c;
        }
        return false;
    }
    // Відповідь клієнта: ok — нуль; false — далі не можна (розрив, фатальна помилка)
    bool answer(bool& ok) {
        char c;
        ok = false;
        if (!p.readAll(&c, 1))
            return false;
        if (c == 0)
            return ok = true;
        std::string s;
        line(s);
        failed = true;
        return c == 1;
    }

    int sink(const std::string& target, bool mustDir) {
        fs::Entry e;
        const bool isDir = target == "/" || (fs::stat(target, e) && e.dir);
        if (mustDir && !isDir) {
            error(target + ": not a directory");
            return 1;
        }
        struct Level {
            std::string path;
            bool dir;
        };
        std::vector<Level> at{{target, isDir}};
        ack();
        std::string l;
        char c;
        while (p.readAll(&c, 1)) {
            if (c == 1 || c == 2) { // помилка на боці клієнта
                line(l);
                failed = true;
                if (c == 2)
                    break;
                continue;
            }
            if (!line(l)) {
                failed = true;
                break;
            }
            if (c == 'T') { // час файлу — не зберігаємо
                ack();
            } else if (c == 'E') {
                if (at.size() < 2) {
                    error("protocol error");
                    break;
                }
                at.pop_back();
                ack();
            } else if (c == 'C' || c == 'D') { // "0644 РОЗМІР ІМ'Я"
                const size_t a = l.find(' '), b = a == std::string::npos ? a : l.find(' ', a + 1);
                const std::string name = b == std::string::npos ? "" : l.substr(b + 1);
                if (name.empty() || name == "." || name == ".." || name.find_first_of("/\\") != std::string::npos) {
                    error("bad file name");
                    break;
                }
                const uint64_t size = strtoull(l.c_str() + a + 1, nullptr, 10);
                const std::string path = at.back().dir ? join(at.back().path, name) : at.back().path;
                if (c == 'D') {
                    fs::Entry d;
                    if (!recursive || !((fs::stat(path, d) && d.dir) || fs::mkdir(path))) {
                        error(path + ": can't create directory");
                        break;
                    }
                    at.push_back({path, true});
                    ack();
                } else if (!receive(path, size)) {
                    failed = true;
                    break;
                }
            } else {
                error("protocol error");
                break;
            }
        }
        return failed || p.stop() ? 1 : 0;
    }

    bool receive(const std::string& path, uint64_t size) {
        FILE* f = fs::open(path, "wb");
        if (!f) {
            error(path + ": can't create file");
            return true; // даних файлу клієнт не надішле — далі наступний
        }
        ack();
        bool ok = true;
        while (size) {
            const size_t n = size < CHUNK ? size_t(size) : CHUNK;
            if (!p.readAll(buf.data(), n)) {
                fs::close(f);
                return false;
            }
            ok = ok && fwrite(buf.data(), 1, n, f) == n; // і після помилки — дочитати, щоб не збити протокол
            size -= n;
        }
        ok = fs::close(f) && ok;
        bool good;
        if (!answer(good))
            return false;
        if (ok)
            ack();
        else
            error(path + ": write error");
        return true;
    }

    bool sendPath(const std::string& path) { // false — далі не можна
        fs::Entry e;
        if (!fs::stat(path, e)) {
            error(path + ": no such file or directory");
            return true;
        }
        bool ok;
        if (e.dir) {
            std::vector<fs::Entry> list;
            if (!recursive || !fs::list(path, list)) {
                error(path + (recursive ? ": permission denied" : ": not a regular file"));
                return true;
            }
            put("D0755 0 " + base(path) + "\n");
            if (!answer(ok))
                return false;
            if (!ok)
                return true;
            for (const fs::Entry& x : list)
                if (!sendPath(join(path, x.name)))
                    return false;
            put("E\n");
            return answer(ok);
        }
        FILE* f = fs::open(path, "rb");
        if (!f) {
            error(path + ": permission denied");
            return true;
        }
        const bool isVirtual = fs::isVirtual(path);
        std::string data;
        uint64_t size = e.size;
        if (isVirtual) {
            size_t n;
            while (data.size() < VIRTUAL_MAX && !p.stop() && (n = fread(buf.data(), 1, CHUNK, f)) > 0)
                data.append(buf.data(), n);
            size = data.size();
        }
        put("C0644 " + std::to_string(size) + " " + base(path) + "\n");
        if (!answer(ok) || !ok) {
            fclose(f);
            return !p.stop();
        }
        bool good = true;
        if (isVirtual) {
            put(data);
        } else {
            while (size && !p.stop()) {
                const size_t n = size < CHUNK ? size_t(size) : CHUNK;
                const size_t got = good ? fread(buf.data(), 1, n, f) : 0;
                if (got < n) { // обіцяне число байт треба віддати в будь-якому разі
                    good = false;
                    memset(buf.data() + got, 0, n - got);
                }
                put(buf.data(), n);
                size -= n;
            }
        }
        fclose(f);
        if (good)
            ack();
        else
            error(path + ": read error");
        return answer(ok);
    }
};

} // namespace

int scp(Pipe& p, const std::vector<std::string>& args, const std::string& cwd) {
    Scp s(p);
    bool to = false, from = false, dir = false, opts = true;
    std::vector<std::string> paths;
    for (const std::string& a : args) {
        if (opts && a == "--") {
            opts = false;
        } else if (opts && a.size() > 1 && a[0] == '-') {
            to = to || a.find('t') != std::string::npos;
            from = from || a.find('f') != std::string::npos;
            dir = dir || a.find('d') != std::string::npos;
            s.recursive = s.recursive || a.find('r') != std::string::npos;
        } else {
            paths.push_back(shell::resolvePath(cwd, a));
        }
    }
    if (to == from || paths.empty() || (to && paths.size() != 1)) {
        s.error("only the remote side of 'scp -O' is supported");
        return 1;
    }
    if (to)
        return s.sink(paths[0], dir);
    bool ok;
    if (!s.answer(ok))
        return 1;
    for (const std::string& f : paths)
        if (!s.sendPath(f))
            return 1;
    return s.failed ? 1 : 0;
}

} // namespace ssh
