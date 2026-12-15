// SFTP версії 3 (draft-ietf-secsh-filexfer-02) — його чекають scp без -O, sftp, WinSCP, FileZilla, sshfs. Права — uid таску
// (хук fs). Бітів прав і власників у наших ФС немає: chmod/chown приймаються мовчки, у списках — умовні.
#include <stdio.h>
#include <sys/stat.h>
#include <time.h>
#ifdef NILKA_SIM
#include <io.h>
#include <sys/utime.h>
#else
#include <unistd.h>
#include <utime.h>
#endif

#include <algorithm>
#include <map>
#include <vector>

#include "pipe.h"
#include "system/users.h"
#include "transport.h"

namespace ssh {

namespace {

namespace fs = nilka::fs;

enum : uint8_t {
    INIT = 1, VERSION, OPEN, CLOSE, READ, WRITE, LSTAT, FSTAT, SETSTAT, FSETSTAT, OPENDIR, READDIR, REMOVE, MKDIR, RMDIR,
    REALPATH, STAT, RENAME, READLINK, SYMLINK,
    STATUS = 101, HANDLE, DATA, NAME, ATTRS,
    EXTENDED = 200,
};
enum : uint32_t { OK, END, NO_FILE, DENIED, FAILURE, BAD_MESSAGE, UNSUPPORTED = 8 };
enum : uint32_t { F_READ = 1, F_WRITE = 2, F_APPEND = 4, F_CREAT = 8, F_TRUNC = 16, F_EXCL = 32 };
enum : uint32_t { A_SIZE = 1, A_UIDGID = 2, A_PERM = 4, A_TIME = 8, A_EXT = 0x80000000u };

constexpr uint32_t MAX_PACKET = 256 * 1024; // як у OpenSSH
constexpr size_t MAX_READ = 32 * 1024;
constexpr size_t MAX_HANDLES = 6; // FAT тримає до 8 відкритих файлів на всіх
constexpr size_t VIRTUAL_MAX = 256 * 1024; // /proc, /sys: розмір наперед невідомий — читаємо в пам'ять
constexpr size_t DIR_BATCH = 64;

struct Handle {
    std::string path;
    bool dir = false;
    std::vector<fs::Entry> list; // папка: ще не віддане — від next
    size_t next = 0;
    FILE* f = nullptr;
    bool writing = false, append = false, isVirtual = false, reading = false;
    std::string data; // віртуальний файл цілком
    uint64_t pos = 0; // де зараз f: fseek скидає буфер stdio, тож лише коли треба
    uint32_t mtime = 0; // поставити після закриття (закриття запису міняє час)
};

struct Attrs {
    bool hasSize = false;
    uint64_t size = 0;
    uint32_t mtime = 0; // 0 — не задано
};

bool realStat(const std::string& path, struct stat& st) {
    return !fs::isVirtual(path) && ::stat(fs::native(path).c_str(), &st) == 0;
}

void setTime(const std::string& path, uint32_t t) {
    if (!t || fs::isVirtual(path))
        return;
#ifdef NILKA_SIM
    struct _utimbuf b = {time_t(t), time_t(t)};
    _utime(fs::native(path).c_str(), &b);
#else
    struct utimbuf b = {time_t(t), time_t(t)};
    ::utime(fs::native(path).c_str(), &b);
#endif
}

bool truncateTo(FILE* f, uint64_t size) {
    fflush(f);
#ifdef NILKA_SIM
    return _chsize_s(_fileno(f), int64_t(size)) == 0;
#else
    return ::ftruncate(fileno(f), off_t(size)) == 0;
#endif
}

uint64_t u64(Reader& r) {
    const uint64_t hi = r.u32();
    return hi << 32 | r.u32();
}

Attrs readAttrs(Reader& r) {
    Attrs a;
    const uint32_t flags = r.u32();
    if (flags & A_SIZE) {
        a.hasSize = true;
        a.size = u64(r);
    }
    if (flags & A_UIDGID) {
        r.u32();
        r.u32();
    }
    if (flags & A_PERM)
        r.u32();
    if (flags & A_TIME) {
        r.u32();
        a.mtime = r.u32();
    }
    if (flags & A_EXT)
        for (uint32_t n = r.u32(); n && r.ok; n--) {
            r.str();
            r.str();
        }
    return a;
}

struct Sftp {
    Pipe& p;
    const std::string home;
    std::map<uint32_t, Handle> handles;
    uint32_t lastHandle = 0;
    const int uid = nilka::os::uid();
    const std::string owner = users::nameOf(uid);

    Sftp(Pipe& p, const std::string& home) : p(p), home(home) {
    }
    ~Sftp() {
        for (auto& h : handles)
            if (h.second.f)
                fs::close(h.second.f);
    }

    void send(const Writer& w) {
        Writer head;
        head.u32(uint32_t(w.b.size()));
        p.write(head.b.data(), head.b.size(), false);
        p.write(w.b.data(), w.b.size(), false);
        p.throttle();
    }
    void status(uint32_t id, uint32_t code) {
        static const char* const TEXT[] = {"OK", "End of file", "No such file", "Permission denied", "Failure",
                                           "Bad message", "", "", "Operation unsupported"};
        send(Writer(STATUS).u32(id).u32(code).str(TEXT[code]).str("en"));
    }
    // Чому не вдалося: немає файлу, заборонено чи інше
    uint32_t why(const std::string& path, bool write) {
        fs::Entry e;
        if (!fs::writable(path, write ? nullptr : "r"))
            return DENIED;
        const std::string at = write ? fs::parent(path) : path;
        return at == "/" || at.empty() || fs::stat(at, e) ? FAILURE : NO_FILE;
    }
    void result(uint32_t id, bool ok, const std::string& path) {
        status(id, ok ? uint32_t(OK) : why(path, true));
    }

    std::string path(Reader& r) {
        return shell::resolvePath(home, r.str());
    }

    void attrs(Writer& w, const std::string& path, const fs::Entry& e, uint32_t* mtime = nullptr) {
        struct stat st;
        const uint32_t t = realStat(path, st) ? uint32_t(st.st_mtime) : 0;
        w.u32(A_SIZE | A_UIDGID | A_PERM | (t ? uint32_t(A_TIME) : 0)).u32(uint32_t(e.size >> 32)).u32(uint32_t(e.size));
        w.u32(uint32_t(uid)).u32(uint32_t(uid)).u32(e.dir ? 040755 : 0100644);
        if (t)
            w.u32(t).u32(t);
        if (mtime)
            *mtime = t;
    }

    void stat(uint32_t id, const std::string& path) {
        fs::Entry e;
        if (path == "/")
            e = {"/", true, 0};
        else if (!fs::stat(path, e))
            return status(id, why(path, false) == DENIED ? DENIED : NO_FILE);
        Writer w(ATTRS);
        w.u32(id);
        attrs(w, path, e);
        send(w);
    }

    Handle* handle(Reader& r, uint32_t* key = nullptr) {
        const Bytes s = r.str();
        if (s.size() != 4)
            return nullptr;
        Reader h(s);
        const uint32_t k = h.u32();
        auto it = handles.find(k);
        if (key)
            *key = k;
        return it == handles.end() ? nullptr : &it->second;
    }
    void give(uint32_t id, Handle&& h) {
        const uint32_t k = ++lastHandle;
        handles.emplace(k, std::move(h));
        send(Writer(HANDLE).u32(id).str(Writer().u32(k).b));
    }

    void open(uint32_t id, const std::string& path, uint32_t flags) {
        if (handles.size() >= MAX_HANDLES)
            return status(id, FAILURE);
        fs::Entry e;
        const bool exists = fs::stat(path, e);
        if (exists && e.dir)
            return status(id, FAILURE);
        Handle h;
        h.path = path;
        h.isVirtual = fs::isVirtual(path);
        h.writing = flags & (F_WRITE | F_APPEND);
        h.reading = flags & F_READ;
        h.append = flags & F_APPEND;
        const char* mode = "rb";
        if (h.writing) {
            if (!exists && !(flags & F_CREAT))
                return status(id, NO_FILE);
            if (exists && (flags & F_CREAT) && (flags & F_EXCL))
                return status(id, FAILURE);
            mode = h.append ? (h.reading ? "a+b" : "ab")
                   : h.isVirtual ? "wb"
                   : !exists || (flags & F_TRUNC) ? (h.reading ? "w+b" : "wb") : "r+b";
        } else if (!exists) {
            return status(id, why(path, false) == DENIED ? DENIED : NO_FILE);
        }
        h.f = fs::open(path, mode);
        if (!h.f)
            return status(id, why(path, h.writing));
        if (h.isVirtual && !h.writing) {
            std::vector<char> b(4096);
            size_t n;
            while (h.data.size() < VIRTUAL_MAX && !p.stop() && (n = fread(b.data(), 1, b.size(), h.f)) > 0)
                h.data.append(b.data(), n);
            fs::close(h.f);
            h.f = nullptr;
        }
        give(id, std::move(h));
    }

    void close(uint32_t id, Reader& r) {
        uint32_t k = 0;
        Handle* h = handle(r, &k);
        if (!h)
            return status(id, FAILURE);
        bool ok = true;
        if (h->f)
            ok = fs::close(h->f) || !h->writing;
        if (h->writing)
            setTime(h->path, h->mtime);
        handles.erase(k);
        status(id, ok ? OK : FAILURE);
    }

    bool seek(Handle& h, uint64_t at) {
        if (h.pos == at)
            return true;
        if (h.isVirtual || at > 0x7fffffff || fseek(h.f, long(at), SEEK_SET) != 0)
            return false;
        h.pos = at;
        return true;
    }

    std::vector<char> buf;

    void read(uint32_t id, Reader& r) {
        Handle* h = handle(r);
        const uint64_t at = u64(r);
        const size_t n = std::min<size_t>(r.u32(), MAX_READ);
        if (!h || h->dir || !r.ok || (h->writing && !h->reading))
            return status(id, FAILURE);
        if (!h->f) { // віртуальний
            if (at >= h->data.size())
                return status(id, END);
            return send(Writer(DATA).u32(id).str(h->data.substr(size_t(at), n)));
        }
        if (h->writing) // між записом і читанням stdio вимагає fseek
            h->pos = UINT64_MAX;
        if (!seek(*h, at))
            return status(id, FAILURE);
        buf.resize(MAX_READ);
        const size_t got = fread(buf.data(), 1, n, h->f);
        const bool bad = ferror(h->f);
        clearerr(h->f);
        h->pos = h->writing || bad ? UINT64_MAX : at + got;
        if (bad)
            return status(id, FAILURE);
        if (!got)
            return status(id, END);
        send(Writer(DATA).u32(id).str(buf.data(), got));
    }

    void write(uint32_t id, Reader& r) {
        Handle* h = handle(r);
        const uint64_t at = u64(r);
        const Bytes d = r.str();
        if (!h || !h->f || !h->writing || !r.ok)
            return status(id, FAILURE);
        if (!h->append && !seek(*h, at))
            return status(id, FAILURE);
        const bool ok = fwrite(d.data(), 1, d.size(), h->f) == d.size();
        h->pos = ok ? h->pos + d.size() : UINT64_MAX;
        status(id, ok ? OK : FAILURE);
    }

    // truncate і час; права й власник — мовчки
    void setStat(uint32_t id, Handle* h, const std::string& path, const Attrs& a) {
        fs::Entry e;
        if (!h && path != "/" && !fs::stat(path, e))
            return status(id, NO_FILE);
        if (!fs::writable(path))
            return status(id, DENIED);
        bool ok = true;
        if (a.hasSize && !fs::isVirtual(path)) {
            FILE* f = h ? h->f : fs::open(path, "r+b");
            ok = f && (!h || h->writing) && truncateTo(f, a.size);
            if (h)
                h->pos = UINT64_MAX;
            else if (f)
                ok = fs::close(f) && ok;
        }
        if (h && h->writing)
            h->mtime = a.mtime ? a.mtime : h->mtime;
        else
            setTime(path, a.mtime);
        status(id, ok ? OK : FAILURE);
    }

    void openDir(uint32_t id, const std::string& path) {
        if (handles.size() >= MAX_HANDLES)
            return status(id, FAILURE);
        Handle h;
        h.path = path;
        h.dir = true;
        fs::Entry e;
        if (path == "/") {
            for (const std::string& root : fs::roots())
                h.list.push_back({root.substr(1), true, 0});
            for (const char* v : {fs::PROC, fs::SYS, fs::DEV, fs::ROM})
                if (std::none_of(h.list.begin(), h.list.end(), [v](const fs::Entry& x) { return x.name == v + 1; }))
                    h.list.push_back({v + 1, true, 0});
        } else if (!fs::stat(path, e)) {
            return status(id, why(path, false) == DENIED ? DENIED : NO_FILE);
        } else if (!e.dir) {
            return status(id, FAILURE);
        } else if (!fs::list(path, h.list)) {
            return status(id, why(path, false));
        }
        h.list.insert(h.list.begin(), {{".", true, 0}, {"..", true, 0}});
        give(id, std::move(h));
    }

    void readDir(uint32_t id, Reader& r) {
        Handle* h = handle(r);
        if (!h || !h->dir)
            return status(id, FAILURE);
        if (h->next >= h->list.size())
            return status(id, END);
        const size_t n = std::min(DIR_BATCH, h->list.size() - h->next);
        Writer w(NAME);
        w.u32(id).u32(uint32_t(n));
        for (size_t i = 0; i < n; i++) {
            const fs::Entry& e = h->list[h->next++];
            Writer a;
            uint32_t mtime = 0;
            attrs(a, shell::resolvePath(h->path, e.name), e, &mtime);
            w.str(e.name).str(longName(e, mtime));
            w.b += a.b;
        }
        send(w);
    }

    std::string longName(const fs::Entry& e, uint32_t mtime) { // рядок "ls -l" — його друкує sftp
        char when[24] = "Jan  1  1970";
        const time_t t = time_t(mtime);
        struct tm tm = {};
#ifdef NILKA_SIM
        localtime_s(&tm, &t);
#else
        localtime_r(&t, &tm);
#endif
        if (mtime)
            strftime(when, sizeof(when), time(nullptr) - t > 180 * 86400 ? "%b %e  %Y" : "%b %e %H:%M", &tm);
        char b[96];
        snprintf(b, sizeof(b), "%s   1 %-8.16s %-8.16s %10llu %s ", e.dir ? "drwxr-xr-x" : "-rw-r--r--", owner.c_str(),
                 owner.c_str(), static_cast<unsigned long long>(e.size), when);
        return b + e.name;
    }

    void rename(uint32_t id, const std::string& from, const std::string& to, bool replace) {
        fs::Entry e, t;
        if (!fs::stat(from, e))
            return status(id, NO_FILE);
        if (from != to && fs::stat(to, t)) { // FAT сам не замінює; ім'я в іншому регістрі — той самий файл
            const bool same = from.size() == to.size() && std::equal(from.begin(), from.end(), to.begin(), [](char a, char b) {
                                  return tolower(uint8_t(a)) == tolower(uint8_t(b));
                              });
            if (!same && (!replace || t.dir || e.dir || !fs::writable(from) || !fs::remove(to)))
                return status(id, fs::writable(to) && fs::writable(from) ? FAILURE : DENIED);
        }
        if (fs::rename(from, to))
            return status(id, OK);
        status(id, !fs::writable(from) ? DENIED : why(to, true));
    }

    void request(const Bytes& m) {
        Reader r(m);
        const uint8_t type = r.u8();
        if (type == INIT)
            return send(Writer(VERSION).u32(3).str("posix-rename@openssh.com").str("1"));
        const uint32_t id = r.u32();
        fs::Entry e;
        switch (type) {
            case OPEN: {
                const std::string f = path(r);
                const uint32_t flags = r.u32();
                return r.ok ? open(id, f, flags) : status(id, BAD_MESSAGE);
            }
            case CLOSE:
                return close(id, r);
            case READ:
                return read(id, r);
            case WRITE:
                return write(id, r);
            case STAT:
            case LSTAT:
                return stat(id, path(r));
            case FSTAT: {
                Handle* h = handle(r);
                if (!h)
                    return status(id, FAILURE);
                if (h->f && h->writing)
                    fflush(h->f); // розмір — разом із буфером
                return stat(id, h->path);
            }
            case SETSTAT: {
                const std::string f = path(r);
                return setStat(id, nullptr, f, readAttrs(r));
            }
            case FSETSTAT: {
                Handle* h = handle(r);
                return h && !h->dir ? setStat(id, h, h->path, readAttrs(r)) : status(id, FAILURE);
            }
            case OPENDIR:
                return openDir(id, path(r));
            case READDIR:
                return readDir(id, r);
            case REMOVE:
            case RMDIR: {
                const std::string f = path(r);
                if (!fs::stat(f, e))
                    return status(id, NO_FILE);
                if (e.dir != (type == RMDIR))
                    return status(id, FAILURE);
                return result(id, fs::remove(f), f);
            }
            case MKDIR: {
                const std::string f = path(r);
                return result(id, !fs::stat(f, e) && fs::mkdir(f), f);
            }
            case REALPATH: {
                const std::string f = path(r);
                return send(Writer(NAME).u32(id).u32(1).str(f).str(f).u32(0));
            }
            case RENAME: {
                const std::string a = path(r), b = path(r);
                return rename(id, a, b, false);
            }
            case EXTENDED:
                if (r.str() == "posix-rename@openssh.com") {
                    const std::string a = path(r), b = path(r);
                    return rename(id, a, b, true);
                }
                return status(id, UNSUPPORTED);
            default: // READLINK, SYMLINK — посилань немає
                return status(id, UNSUPPORTED);
        }
    }
};

} // namespace

int sftp(Pipe& p, const std::string& home) {
    Sftp s(p, home);
    Bytes m;
    for (;;) {
        uint8_t h[4];
        if (!p.readAll(h, 4))
            return p.stop() ? 1 : 0;
        const uint32_t n = uint32_t(h[0]) << 24 | uint32_t(h[1]) << 16 | uint32_t(h[2]) << 8 | h[3];
        if (n < 1 || n > MAX_PACKET)
            return 1;
        m.resize(n);
        if (!p.readAll(&m[0], n))
            return 1;
        s.request(m);
    }
}

} // namespace ssh
