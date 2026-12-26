// tar, gzip / gunzip / zcat. Усе потоком (gzstream.h): розмір архіву не обмежений пам'яттю; крім конвеєра — він у
// пам'яті цілком. tar пише ustar (довгі імена — запис GNU 'L'), читає ustar, GNU і pax; власники й права не зберігаються
// (FAT їх не має): у архіві root, 0644 / 0755. Права доступу — як у будь-якої команди.
#include <time.h>

#include <algorithm>
#include <memory>

#include "cmdutil.h"
#include "gzstream.h"
#include "system/pkg/zip.h"

namespace shell {

namespace fs = nilka::fs;

namespace {

bool stopped(Shell& sh) {
    return sh.interrupted && sh.interrupted();
}

constexpr size_t BLOCK = 512, IO = 4096;

// ---------------------------------------------------------------- читання tar

uint64_t number(const uint8_t* p, size_t n) {
    uint64_t v = 0;
    if (p[0] & 0x80) { // GNU: двійкове, старшим байтом уперед
        for (size_t i = 0; i < n; i++)
            v = v << 8 | (i ? p[i] : p[i] & 0x7F);
        return v;
    }
    for (size_t i = 0; i < n && p[i]; i++)
        if (p[i] >= '0' && p[i] <= '7')
            v = v << 3 | uint64_t(p[i] - '0');
    return v;
}

std::string text(const uint8_t* p, size_t n) {
    const void* z = memchr(p, 0, n);
    return std::string(reinterpret_cast<const char*>(p), z ? size_t(static_cast<const uint8_t*>(z) - p) : n);
}

struct TarEntry {
    std::string name;
    char type; // '0' файл, '5' папка, решта — посилання й пристрої
    uint64_t size;
    uint64_t mtime;
};

// Подавати байти архіву шматками будь-якого розміру
class TarParser {
public:
    std::function<bool(const TarEntry&)> begin;             // false — вміст не потрібен
    std::function<bool(const uint8_t*, size_t)> data;       // false — припинити все
    std::function<bool()> end;
    std::string err;
    bool finished = false; // нульовий блок — кінець архіву

    bool feed(const uint8_t* d, size_t n) {
        while (n && !finished) {
            if (left) { // вміст файлу
                const size_t k = size_t(std::min<uint64_t>(left, n));
                if (want && !data(d, k))
                    return false;
                if (meta)
                    metaText.append(reinterpret_cast<const char*>(d), k);
                d += k;
                n -= k;
                left -= k;
                if (!left && !finishEntry())
                    return false;
                continue;
            }
            if (pad) {
                const size_t k = std::min(pad, n);
                d += k;
                n -= k;
                pad -= k;
                continue;
            }
            const size_t k = std::min(BLOCK - have, n);
            memcpy(block + have, d, k);
            have += k;
            d += k;
            n -= k;
            if (have == BLOCK) {
                have = 0;
                if (!header())
                    return false;
            }
        }
        return true;
    }
    bool complete() const { // не обірвано посеред запису
        return finished || (any && !left && !pad && !have);
    }

private:
    bool header() {
        if (std::all_of(block, block + BLOCK, [](uint8_t c) { return c == 0; })) {
            finished = true;
            return true;
        }
        uint32_t sum = 0;
        for (size_t i = 0; i < BLOCK; i++)
            sum += i >= 148 && i < 156 ? ' ' : block[i];
        if (sum != number(block + 148, 8)) {
            err = any ? "corrupt archive" : "this does not look like a tar archive";
            return false;
        }
        any = true;
        TarEntry e;
        e.name = text(block, 100);
        if (!memcmp(block + 257, "ustar\0", 6) && block[345]) // у GNU ("ustar  ") на цьому місці часи
            e.name = text(block + 345, 155) + "/" + e.name;
        e.size = number(block + 124, 12);
        e.mtime = number(block + 136, 12);
        e.type = block[156] ? char(block[156]) : '0';
        if (e.type == '7')
            e.type = '0';
        left = e.size;
        pad = size_t((BLOCK - e.size % BLOCK) % BLOCK);
        meta = 0;
        want = false;
        if (e.type == 'L' || e.type == 'K' || e.type == 'x' || e.type == 'g') {
            if (e.size > 65536) {
                err = "corrupt archive";
                return false;
            }
            meta = e.type;
            metaText.clear();
        } else {
            if (!longName.empty())
                e.name = longName;
            if (hasPaxSize) {
                left = e.size = paxSize;
                pad = size_t((BLOCK - e.size % BLOCK) % BLOCK);
            }
            longName.clear();
            hasPaxSize = false;
            if (e.type == '0' && !e.name.empty() && e.name.back() == '/')
                e.type = '5';
            if (e.type != '0' && e.type != '5' && (e.type == '1' || e.type == '2'))
                left = pad = 0;
            opened = true;
            want = begin(e);
            if (!err.empty())
                return false;
        }
        return left ? true : finishEntry();
    }

    bool finishEntry() {
        if (meta == 'L') {
            longName = metaText.c_str();
        } else if (meta == 'x') { // "ДОВЖИНА ключ=значення\n"...
            size_t i = 0;
            while (i < metaText.size()) {
                const size_t len = size_t(strtoul(metaText.c_str() + i, nullptr, 10)), sp = metaText.find(' ', i);
                if (!len || len > metaText.size() - i || sp == std::string::npos || sp + 1 >= i + len)
                    break;
                const std::string kv = metaText.substr(sp + 1, i + len - sp - 2);
                if (kv.compare(0, 5, "path=") == 0)
                    longName = kv.substr(5);
                else if (kv.compare(0, 5, "size=") == 0) {
                    paxSize = strtoull(kv.c_str() + 5, nullptr, 10);
                    hasPaxSize = true;
                }
                i += len;
            }
        }
        meta = 0;
        const bool w = want;
        want = false;
        return !w || end();
    }

    uint8_t block[BLOCK];
    size_t have = 0, pad = 0;
    uint64_t left = 0, paxSize = 0;
    bool any = false, want = false, opened = false, hasPaxSize = false;
    char meta = 0;
    std::string metaText, longName;
};

// ---------------------------------------------------------------- запис tar

struct TarWriter {
    Shell& sh;
    gz::Sink out;
    bool verbose;
    Output& log;
    std::string self; // сам архів — не додавати в себе
    size_t errors = 0;
    bool dead = false; // запис не вдався — далі нема сенсу

    bool put(const void* d, size_t n) {
        if (!dead && !out(static_cast<const uint8_t*>(d), n))
            dead = true;
        return !dead;
    }
    bool padding(uint64_t size) {
        static constexpr uint8_t zero[BLOCK] = {};
        const size_t p = size_t((BLOCK - size % BLOCK) % BLOCK);
        return !p || put(zero, p);
    }
    bool header(const std::string& name, char type, uint64_t size) {
        if (name.size() > 100 && type != 'L') {
            if (!header("././@LongLink", 'L', name.size() + 1) || !put(name.c_str(), name.size() + 1) ||
                !padding(name.size() + 1))
                return false;
        }
        char b[BLOCK] = {};
        memcpy(b, name.data(), std::min<size_t>(name.size(), 100));
        const time_t now = time(nullptr);
        snprintf(b + 100, 8, "%07o", type == '5' ? 0755 : 0644);
        snprintf(b + 108, 8, "%07o", 0);
        snprintf(b + 116, 8, "%07o", 0);
        if (size < (uint64_t(1) << 33)) {
            snprintf(b + 124, 12, "%011llo", (unsigned long long)size);
        } else {
            b[124] = char(0x80);
            for (int i = 0; i < 8; i++)
                b[135 - i] = char(size >> (8 * i));
        }
        snprintf(b + 136, 12, "%011llo", (unsigned long long)(now > 1600000000 ? now : 0)); // час ще не синхронізовано — 0
        memset(b + 148, ' ', 8);
        b[156] = type;
        memcpy(b + 257, "ustar\0" "00", 8);
        strcpy(b + 265, "root");
        strcpy(b + 297, "root");
        unsigned sum = 0;
        for (size_t i = 0; i < BLOCK; i++)
            sum += uint8_t(b[i]);
        snprintf(b + 148, 8, "%06o", sum);
        return put(b, BLOCK);
    }

    void problem(const std::string& path, const char* what) {
        sh.err().printf("tar: %s: %s\n", path.c_str(), what);
        errors++;
    }

    void add(const std::string& path, const std::string& name) {
        if (dead || stopped(sh) || path == self)
            return;
        fs::Entry e;
        if (fs::isVirtual(path))
            return;
        if (path == "/")
            e = {"", true, 0};
        else if (!fs::stat(path, e)) {
            problem(path, "no such file or directory");
            return;
        }
        if (verbose && !name.empty())
            log.printf("%s%s\n", name.c_str(), e.dir ? "/" : "");
        if (e.dir) {
            if (!name.empty() && !header(name + "/", '5', 0))
                return;
            std::vector<fs::Entry> items;
            if (!fs::list(path, items)) {
                problem(path, "can't read directory");
                return;
            }
            for (const fs::Entry& c : items)
                add(path == "/" ? "/" + c.name : path + "/" + c.name, name.empty() ? c.name : name + "/" + c.name);
            return;
        }
        FILE* f = fs::open(path, "rb");
        if (!f) {
            problem(path, openError(path));
            return;
        }
        // Розмір уже в заголовку: файл укоротився — доповнюємо нулями, виріс — зайве не беремо
        std::vector<uint8_t> buf(IO);
        uint64_t left = e.size;
        header(name, '0', e.size);
        while (left && !dead && !stopped(sh)) {
            size_t n = fread(buf.data(), 1, size_t(std::min<uint64_t>(left, IO)), f);
            if (!n) {
                problem(path, "file shrank while reading, padded with zeros");
                std::fill(buf.begin(), buf.end(), uint8_t(0));
                while (left && !dead) {
                    n = size_t(std::min<uint64_t>(left, IO));
                    put(buf.data(), n);
                    left -= n;
                }
                break;
            }
            put(buf.data(), n);
            left -= n;
        }
        fclose(f);
        padding(e.size);
    }
};

// "./a//b/" -> "a/b", "/home/x" -> "home/x"
std::string clean(const std::string& typed) {
    std::string out;
    for (size_t i = 0; i < typed.size();) {
        size_t e = typed.find('/', i);
        if (e == std::string::npos)
            e = typed.size();
        const std::string part = typed.substr(i, e - i);
        if (!part.empty() && part != ".")
            out += (out.empty() ? "" : "/") + part;
        i = e + 1;
    }
    return out;
}

bool wanted(const std::string& name, const Args& only) {
    if (only.empty())
        return true;
    for (const std::string& w : only) {
        const std::string n = clean(w);
        if (name == n || name.compare(0, n.size() + 1, n + "/") == 0)
            return true;
    }
    return false;
}

void mkdirs(const std::string& dir) {
    for (size_t i = dir.find('/', 1); i != std::string::npos; i = dir.find('/', i + 1)) {
        fs::Entry e;
        if (!fs::stat(dir.substr(0, i), e))
            fs::mkdir(dir.substr(0, i));
    }
    fs::mkdir(dir);
}

bool endsWith(const std::string& s, const char* e) {
    const size_t n = strlen(e);
    return s.size() > n && !s.compare(s.size() - n, n, e);
}

void tarCreate(Shell& sh, const std::string& file, const std::string& dir, bool gzip, bool verbose, const Args& names) {
    if (names.empty()) {
        sh.fail("tar: nothing to archive\n");
        return;
    }
    const bool toStdout = file.empty() || file == "-";
    if (toStdout && !sh.piped) {
        sh.fail("tar: refusing to write the archive to the terminal (use -f FILE)\n");
        return;
    }
    const std::string path = toStdout ? "" : sh.resolve(file), tmp = path + ".tmp";
    FILE* f = nullptr;
    if (!toStdout && !(f = fs::open(tmp, "wb"))) { // під тимчасовим іменем: невдача не зіпсує наявний архів
        sh.fail("tar: %s: %s\n", file.c_str(), openError(tmp));
        return;
    }
    gz::Sink raw = [&](const uint8_t* d, size_t n) {
        if (f)
            return fwrite(d, 1, n, f) == n;
        sh.o().write(reinterpret_cast<const char*>(d), n);
        return true;
    };
    std::unique_ptr<gz::Compressor> z;
    if (gzip)
        z = std::make_unique<gz::Compressor>(raw);
    TarWriter w{sh, gzip ? gz::Sink([&](const uint8_t* d, size_t n) { return z->write(d, n); }) : raw, verbose,
                toStdout ? sh.err() : sh.o(), path};
    for (const std::string& n : names) {
        const std::string src = resolvePath(dir, n);
        if (src != tmp)
            w.add(src, clean(n));
    }
    static constexpr uint8_t zero[BLOCK * 2] = {};
    w.put(zero, sizeof(zero));
    bool ok = !w.dead && (!z || z->finish());
    if (f)
        ok = fs::close(f) && ok;
    if (stopped(sh) || !ok) {
        if (f)
            fs::remove(tmp);
        sh.fail(stopped(sh) ? "tar: interrupted\n" : "tar: write error\n");
        return;
    }
    if (f) {
        fs::remove(path);
        if (!fs::rename(tmp, path)) {
            fs::remove(tmp);
            sh.fail("tar: can't write %s\n", file.c_str());
            return;
        }
    }
    if (w.errors)
        sh.status = 1;
}

void tarRead(Shell& sh, const std::string& file, const std::string& dir, bool list, bool verbose, bool toOut, const Args& only) {
    Input in;
    if (!in.open(sh, file))
        return;
    size_t errors = 0;
    FILE* f = nullptr;
    std::string current;
    std::unique_ptr<fs::WriteBatch> batch; // дрібні файли на SD — пачками
    if (!list && !toOut)
        batch.reset(new fs::WriteBatch);
    TarParser p;
    p.begin = [&](const TarEntry& e) {
        std::string name = e.name;
        while (name.size() > 2 && name.compare(0, 2, "./") == 0)
            name.erase(0, 2);
        while (name.size() > 1 && name.back() == '/')
            name.pop_back();
        if (name == "." || name == "./" || !wanted(name, only))
            return false;
        if (list) {
            if (verbose) {
                char when[24] = "-";
                const time_t t = time_t(e.mtime);
                if (e.mtime)
                    if (const tm* lt = localtime(&t))
                        strftime(when, sizeof(when), "%Y-%m-%d %H:%M", lt);
                sh.o().printf("%c %10llu %16s %s\n", e.type == '5' ? 'd' : e.type == '0' ? '-' : 'l',
                              (unsigned long long)e.size, when, e.name.c_str());
            } else {
                sh.o().printf("%s\n", e.name.c_str());
            }
            return false;
        }
        if (e.type != '0' && e.type != '5') { // посилань і пристроїв у нас немає
            sh.err().printf("tar: %s: links are not supported, skipped\n", name.c_str());
            errors++;
            return false;
        }
        if (toOut)
            return e.type == '0';
        if (!zip::safeName(name)) {
            sh.err().printf("tar: %s: unsafe name, skipped\n", name.c_str());
            errors++;
            return false;
        }
        if (verbose)
            sh.o().printf("%s\n", e.name.c_str());
        current = fs::join(dir, name);
        if (e.type == '5') {
            mkdirs(current);
            if (!isDir(current)) {
                sh.err().printf("tar: %s: can't create directory\n", current.c_str());
                errors++;
            }
            return false;
        }
        f = fs::open(current, "wb");
        if (!f) {
            mkdirs(fs::parent(current));
            f = fs::open(current, "wb");
        }
        if (!f) {
            sh.err().printf("tar: %s: %s\n", current.c_str(), openError(current));
            errors++;
        }
        return f != nullptr;
    };
    bool writeFailed = false;
    p.data = [&](const uint8_t* d, size_t n) {
        if (toOut)
            sh.o().write(reinterpret_cast<const char*>(d), n);
        else if (fwrite(d, 1, n, f) != n)
            writeFailed = true;
        return !writeFailed && !stopped(sh);
    };
    p.end = [&] {
        if (f && !fs::close(f))
            writeFailed = true;
        f = nullptr;
        return !writeFailed;
    };

    // Стиснений чи ні — за першими байтами
    uint8_t head[2];
    size_t headLen = in.read(reinterpret_cast<char*>(head), 2), headPos = 0;
    const bool gzip = headLen == 2 && head[0] == 0x1f && head[1] == 0x8b;
    gz::Source src = [&](uint8_t* d, size_t n) -> size_t {
        size_t k = 0;
        while (k < n && headPos < headLen)
            d[k++] = head[headPos++];
        return k ? k : in.read(reinterpret_cast<char*>(d), n);
    };
    bool ok = true;
    std::string err;
    if (gzip) {
        ok = gz::decompress(src, [&](const uint8_t* d, size_t n) { return p.feed(d, n) && !stopped(sh); }, err);
    } else {
        std::vector<uint8_t> buf(IO);
        size_t n;
        while (ok && !p.finished && (n = src(buf.data(), buf.size())) > 0)
            ok = p.feed(buf.data(), n) && !stopped(sh);
    }
    if (f) { // обірвано посеред файлу: половинку не лишати
        fclose(f);
        fs::remove(current);
    }
    if (batch && !batch->finish())
        writeFailed = true;
    if (stopped(sh))
        sh.fail("tar: interrupted\n");
    else if (writeFailed)
        sh.fail("tar: %s: write error (disk full?)\n", current.c_str());
    else if (!p.err.empty())
        sh.fail("tar: %s\n", p.err.c_str());
    else if (!ok)
        sh.fail("tar: %s\n", err.empty() ? "read error" : err.c_str());
    else if (!p.complete())
        sh.fail("tar: unexpected end of archive\n");
    else if (errors)
        sh.status = 1;
}

void cmdTar(Shell& sh, const Args& a) {
    Args b = a;
    if (b.size() > 1 && !b[1].empty() && b[1][0] != '-') { // старий стиль: tar czf A.tgz DIR
        // Значення для f і C — наступні слова по черзі, тож розкладаємо на окремі прапорці
        const std::string letters = b[1];
        Args v = {b[0]};
        size_t next = 2;
        for (char c : letters) {
            v.push_back(std::string("-") + c);
            if ((c == 'f' || c == 'C') && next < b.size())
                v.push_back(b[next++]);
        }
        v.insert(v.end(), b.begin() + long(std::min(next, b.size())), b.end());
        b = v;
    }
    const Opts o = parseOpts(b, "fC");
    const int modes = int(o.has('c')) + int(o.has('x')) + int(o.has('t'));
    for (char c : o.flags)
        if (!strchr("cxtzvfCOp", c)) {
            sh.fail("tar: unknown option -%c\n", c);
            return;
        }
    if (modes != 1) {
        usage(sh, a);
        return;
    }
    const std::string dir = o.value('C').empty() ? sh.cwd : sh.resolve(o.value('C'));
    if (!isDir(dir)) {
        sh.fail("tar: %s: no such directory\n", dir.c_str());
        return;
    }
    const std::string& file = o.value('f');
    if (o.has('c'))
        tarCreate(sh, file, dir, o.has('z') || endsWith(file, ".gz") || endsWith(file, ".tgz"), o.has('v'), o.rest);
    else
        tarRead(sh, file, dir, o.has('t'), o.has('v'), o.has('O'), o.rest);
}

// ---------------------------------------------------------------- gzip

void gzipOne(Shell& sh, const std::string& name, bool unpack, bool toOut, bool keep, bool force) {
    const char* me = sh.cmdName.c_str();
    const bool std_ = name.empty() || name == "-";
    Input in;
    if (!std_ && isDir(sh.resolve(name))) {
        sh.fail("%s: %s: is a directory\n", me, name.c_str());
        return;
    }
    const std::string path = std_ ? "" : sh.resolve(name);
    std::string dst;
    if (!std_ && !toOut) {
        if (!unpack) {
            if (endsWith(path, ".gz") || endsWith(path, ".tgz")) {
                sh.fail("%s: %s: already compressed\n", me, name.c_str());
                return;
            }
            dst = path + ".gz";
        } else if (endsWith(path, ".tgz")) {
            dst = path.substr(0, path.size() - 4) + ".tar";
        } else if (endsWith(path, ".gz")) {
            dst = path.substr(0, path.size() - 3);
        } else {
            sh.fail("%s: %s: unknown suffix (use -c)\n", me, name.c_str());
            return;
        }
        fs::Entry e;
        if (!force && fs::stat(dst, e)) {
            sh.fail("%s: %s already exists (use -f)\n", me, dst.c_str());
            return;
        }
    } else if (!unpack && !sh.piped) {
        sh.fail("%s: refusing to write compressed data to the terminal\n", me);
        return;
    }
    if (!in.open(sh, name))
        return;
    FILE* f = nullptr;
    if (!dst.empty() && !(f = fs::open(dst, "wb"))) {
        sh.fail("%s: %s: %s\n", me, dst.c_str(), openError(dst));
        return;
    }
    bool writeFailed = false;
    const gz::Sink out = [&](const uint8_t* d, size_t n) {
        if (f)
            writeFailed = fwrite(d, 1, n, f) != n;
        else
            sh.o().write(reinterpret_cast<const char*>(d), n);
        return !writeFailed && !stopped(sh);
    };
    const gz::Source src = [&](uint8_t* d, size_t n) { return in.read(reinterpret_cast<char*>(d), n); };
    std::string err;
    bool ok;
    if (unpack) {
        ok = gz::decompress(src, out, err);
    } else {
        gz::Compressor z(out);
        std::vector<uint8_t> buf(IO);
        size_t n;
        ok = true;
        while (ok && (n = src(buf.data(), buf.size())) > 0)
            ok = z.write(buf.data(), n);
        ok = ok && z.finish();
    }
    if (f && !fs::close(f)) {
        ok = false;
        writeFailed = true;
    }
    if (!ok) {
        if (f)
            fs::remove(dst);
        const char* why = stopped(sh) ? "interrupted" : writeFailed ? "write error" : err.empty() ? "out of memory" : err.c_str();
        sh.fail("%s: %s: %s\n", me, std_ ? "stdin" : name.c_str(), why);
        return;
    }
    in.close(); // відкритий файл не видаляти
    if (f && !keep)
        fs::remove(path);
}

void gzipAll(Shell& sh, const Args& a, bool unpack, bool toOut) {
    Args b;
    for (const std::string& s : a) // рівень стиснення -1..-9 приймаємо й ігноруємо
        if (!(s.size() == 2 && s[0] == '-' && s[1] >= '1' && s[1] <= '9'))
            b.push_back(s);
    const Opts o = parseOpts(b);
    for (char c : o.flags)
        if (!strchr("cdkfqn", c)) {
            usage(sh, a);
            return;
        }
    for (const std::string& n : inputs(o)) {
        if (stopped(sh))
            return;
        gzipOne(sh, n, unpack || o.has('d'), toOut || o.has('c'), o.has('k'), o.has('f'));
    }
}

void cmdGzip(Shell& sh, const Args& a) {
    gzipAll(sh, a, false, false);
}
void cmdGunzip(Shell& sh, const Args& a) {
    gzipAll(sh, a, true, false);
}
void cmdZcat(Shell& sh, const Args& a) {
    gzipAll(sh, a, true, true);
}

} // namespace

extern const Command TAR_COMMANDS[] = {
    {"tar", "tar -c|-x|-t [-z] [-v] [-O] [-f FILE] [-C DIR] [NAME...]  (-c create, -x extract, -t list; .gz — automatically)", cmdTar},
    {"gzip", "gzip [-c] [-d] [-k] [-f] [FILE...]  (-d — decompress, -k — keep FILE, -c — to stdout)", cmdGzip},
    {"gunzip", "gunzip [-c] [-k] [-f] [FILE...]", cmdGunzip},
    {"zcat", "zcat [FILE...]", cmdZcat},
};
extern const size_t TAR_COMMANDS_COUNT = sizeof(TAR_COMMANDS) / sizeof(TAR_COMMANDS[0]);

} // namespace shell
