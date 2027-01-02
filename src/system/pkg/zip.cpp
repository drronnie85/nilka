#include "zip.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>

#include <lvgl.h>
#include <nilka.h>

#define LODEPNG_NO_COMPILE_CPP // лише C-функції (C++-обгортки lodepng тут не потрібні)
#include "src/libs/lodepng/lodepng.h"

#include "../shell/gzstream.h"

namespace zip {

namespace {

namespace fs = nilka::fs;

uint16_t u16(const uint8_t* p) {
    return uint16_t(p[0] | p[1] << 8);
}
uint32_t u32(const uint8_t* p) {
    return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}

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

} // namespace

bool safeName(const std::string& n) {
    if (n.empty() || n[0] == '/' || n.find('\\') != std::string::npos || n.find(':') != std::string::npos)
        return false;
    size_t s = 0;
    while (s <= n.size()) {
        size_t e = n.find('/', s);
        if (e == std::string::npos)
            e = n.size();
        if (n.compare(s, e - s, "..") == 0 && e - s == 2)
            return false;
        // "etc./x", "a /b": FAT відкидає крапки й пробіли в кінці частини — "etc." стало б "etc"
        if (e > s && (n[e - 1] == '.' || n[e - 1] == ' ') && !(e - s == 1 && n[s] == '.'))
            return false;
        s = e + 1;
    }
    return true;
}

Reader::~Reader() {
    close();
}

void Reader::close() {
    if (f)
        fclose(f);
    f = nullptr;
    list.clear();
}

bool Reader::open(const std::string& path, std::string* err, const Keep& keep) {
    close();
    f = fs::open(path, "rb");
    if (!f)
        return fail(err, "can't open " + path);
    fseek(f, 0, SEEK_END);
    const long size = ftell(f);
    if (size < 22)
        return close(), fail(err, "not a zip");
    // Кінець центрального каталогу: в останніх 22 + 65535 байтах (коментар). Шматками з кінця, каталог — потоком: разом це
    // бувало пів архіву в пам'яті
    constexpr long STEP = 512;
    uint8_t buf[STEP + 22], e[22];
    long eocd = -1;
    for (long end = size; eocd < 0 && end >= 22 && size - end <= 65535;) {
        const long from = std::max(0L, end - long(sizeof(buf)));
        fseek(f, from, SEEK_SET);
        if (fread(buf, 1, size_t(end - from), f) != size_t(end - from))
            return close(), fail(err, "read error");
        for (long i = end - from - 22; i >= 0; i--)
            if (u32(buf + i) == 0x06054b50) {
                eocd = from + i;
                memcpy(e, buf + i, 22);
                break;
            }
        if (from == 0)
            break;
        end = from + 21;
    }
    if (eocd < 0)
        return close(), fail(err, "not a zip");
    const uint16_t count = u16(e + 10);
    const uint32_t cdSize = u32(e + 12), cdOff = u32(e + 16);
    if (cdOff == 0xFFFFFFFF || uint64_t(cdOff) + cdSize > uint64_t(size))
        return close(), fail(err, "zip64 / broken zip");
    fseek(f, long(cdOff), SEEK_SET);
    if (!keep && count <= cdSize / 46)
        list.reserve(count);
    size_t p = 0;
    for (uint16_t i = 0; i < count; i++) {
        uint8_t h[46];
        if (p + 46 > cdSize || fread(h, 1, 46, f) != 46 || u32(h) != 0x02014b50)
            return close(), fail(err, "broken central directory");
        Entry en;
        const uint16_t flags = u16(h + 8);
        en.method = u16(h + 10);
        en.crc = u32(h + 16);
        en.csize = u32(h + 20);
        en.size = u32(h + 24);
        const uint16_t nl = u16(h + 28), xl = u16(h + 30), cl = u16(h + 32);
        en.local = u32(h + 42);
        en.name.resize(p + 46 + nl > cdSize ? 0 : nl);
        if (en.name.size() != nl || fread(&en.name[0], 1, nl, f) != nl)
            return close(), fail(err, "broken central directory");
        if (flags & 1)
            return close(), fail(err, en.name + ": encrypted");
        if (!keep || keep(en))
            list.push_back(std::move(en));
        if (xl + cl)
            fseek(f, xl + cl, SEEK_CUR);
        p += 46 + size_t(nl) + xl + cl;
    }
    return true;
}

const Entry* Reader::find(const std::string& name) const {
    for (const Entry& e : list)
        if (e.name == name)
            return &e;
    return nullptr;
}

bool Reader::stream(const Entry& e, const Sink& out, std::string* err, FILE* written) {
    if (!f)
        return fail(err, "not open");
    if (e.method != 0 && e.method != 8)
        return fail(err, e.name + ": unsupported method " + std::to_string(e.method));
    uint8_t lh[30];
    fseek(f, long(e.local), SEEK_SET);
    if (fread(lh, 1, 30, f) != 30 || u32(lh) != 0x04034b50 || (e.method == 0 && e.csize != e.size))
        return fail(err, e.name + ": bad local header");
    fseek(f, long(e.local) + 30 + u16(lh + 26) + u16(lh + 28), SEEK_SET);
    uint32_t left = e.csize, total = 0, crc = 0;
    bool writeFailed = false, readFailed = false;
    const gz::Source source = [&](uint8_t* d, size_t n) -> size_t {
        n = left < n ? left : n;
        const size_t got = n ? fread(d, 1, n, f) : 0;
        readFailed = got != n;
        left -= uint32_t(got);
        return got;
    };
    const gz::Sink sink = [&](const uint8_t* d, size_t n) {
        if (n > e.size - total) // «zip-бомба»: більше, ніж заявлено, не розпаковуємо
            return false;
        total += uint32_t(n);
        crc = nilka::crypto::crc32(d, n, crc);
        writeFailed = !out(d, n);
        return !writeFailed;
    };
    std::string why;
    bool ok = true;
    if (e.method == 8) {
        gz::History past;
        if (written)
            past = [&](size_t pos, uint8_t* d, size_t n) {
                const bool got = fseek(written, long(pos), SEEK_SET) == 0 && fread(d, 1, n, written) == n;
                return fseek(written, 0, SEEK_END) == 0 && got;
            };
        ok = gz::inflate(source, sink, why, e.size ? e.size : 1, past);
    } else {
        std::vector<uint8_t> buf(NILKA_LITE ? 2048 : 16384);
        for (size_t n; ok && (n = source(buf.data(), buf.size())) > 0;)
            ok = sink(buf.data(), n);
    }
    if (writeFailed)
        return fail(err, "write error");
    if (readFailed)
        return fail(err, e.name + ": read error");
    if (!ok && !why.empty())
        return fail(err, e.name + ": " + why);
    if (!ok || total != e.size || crc != e.crc)
        return fail(err, e.name + ": CRC mismatch");
    return true;
}

bool Reader::read(const Entry& e, std::string& out, std::string* err) {
    out.clear();
    if (e.size > MAX_ENTRY)
        return fail(err, e.name + ": too big");
    return stream(e, [&](const uint8_t* d, size_t n) {
        out.append(reinterpret_cast<const char*>(d), n);
        return true;
    }, err);
}

bool Reader::head(const Entry& e, std::string& out, const std::function<bool(const std::string&)>& more, std::string* err) {
    out.clear();
    bool want = true;
#if NILKA_LITE // далі заголовка не розпаковуємо: вікно на 32 КБ без PSRAM не вміститься, а CRC звірить extract
    std::string why;
    return stream(e, [&](const uint8_t* d, size_t n) {
        out.append(reinterpret_cast<const char*>(d), n);
        return want = more(out);
    }, &why) || !want || fail(err, why);
#endif
    return stream(e, [&](const uint8_t* d, size_t n) {
        for (size_t i = 0; want && i < n; i += 512) {
            out.append(reinterpret_cast<const char*>(d + i), std::min<size_t>(512, n - i));
            want = more(out);
        }
        return true;
    }, err);
}

bool Reader::test(const Entry& e, std::string* err) {
    return e.dir() || stream(e, [](const uint8_t*, size_t) { return true; }, err);
}

bool Reader::extract(const Entry& e, const std::string& dst, std::string* err) {
    if (e.dir()) {
        mkdirs(dst);
        return true;
    }
    fs::Entry st;
    const bool exists = fs::stat(dst, st);
#if NILKA_LITE // поруч і замінити: test() потребував би вікна цілком у пам'яті
    if (exists && !st.dir && !fs::isLink(dst)) {
        const std::string tmp = dst + ".new";
        fs::remove(tmp);
        if (!extract(e, tmp, err))
            return false;
        if (fs::remove(dst) && fs::rename(tmp, dst))
            return true;
        fs::remove(tmp);
        return fail(err, "can't write " + dst);
    }
#endif
    if (exists && !test(e, err)) // пошкоджений запис не має зіпсувати наявний файл
        return false;
    mkdirs(fs::parent(dst));
    FILE* o = fs::open(dst, NILKA_LITE ? "w+b" : "wb");
    if (!o)
        return fail(err, "can't write " + dst);
    bool wrote = true;
    bool ok = stream(e, [&](const uint8_t* d, size_t n) { return wrote = fwrite(d, 1, n, o) == n; }, err, NILKA_LITE ? o : nullptr);
    wrote = fclose(o) == 0 && wrote;
    if (ok && wrote)
        return true;
    fs::remove(dst);
    return wrote ? false : fail(err, "can't write " + dst);
}

// ---------------------------------------------------------------- запис

namespace {

void w16(uint8_t* p, uint32_t v) {
    p[0] = uint8_t(v);
    p[1] = uint8_t(v >> 8);
}
void w32(uint8_t* p, uint32_t v) {
    w16(p, v);
    w16(p + 2, v >> 16);
}

bool precompressed(const std::string& name) {
    static const char* const EXT[] = {".jpg", ".jpeg", ".png", ".gif", ".mp3", ".zip", ".gz", ".mjpeg", ".webp"};
    std::string n = name;
    for (char& ch : n)
        ch = char(tolower(uint8_t(ch)));
    for (const char* x : EXT) {
        const size_t l = strlen(x);
        if (n.size() >= l && n.compare(n.size() - l, l, x) == 0)
            return true;
    }
    return false;
}

} // namespace

Writer::~Writer() {
    abort();
}

bool Writer::open(const std::string& p, std::string* err) {
    abort();
    path = p;
    f = fs::open(p, "wb");
    if (!f)
        return fail(err, "can't create " + p);
    struct tm t;
    if (nilka::timesync::local(t) && t.tm_year >= 80) {
        dosTime = uint16_t(t.tm_hour << 11 | t.tm_min << 5 | t.tm_sec / 2);
        dosDate = uint16_t((t.tm_year - 80) << 9 | (t.tm_mon + 1) << 5 | t.tm_mday);
    }
    return true;
}

void Writer::abort() {
    if (!f)
        return;
    fclose(f);
    f = nullptr;
    fs::remove(path);
    list.clear();
}

// Локальний заголовок у поточній позиції (зсув — e.local)
bool Writer::header(const Entry& e) {
    uint8_t h[30] = {};
    w32(h, 0x04034b50);
    w16(h + 4, 20);
    w16(h + 6, 0x0800); // UTF-8 імена
    w16(h + 8, e.method);
    w16(h + 10, dosTime);
    w16(h + 12, dosDate);
    w32(h + 14, e.crc);
    w32(h + 18, e.csize);
    w32(h + 22, e.size);
    w16(h + 26, uint32_t(e.name.size()));
    return fwrite(h, 1, 30, f) == 30 && fwrite(e.name.data(), 1, e.name.size(), f) == e.name.size();
}

bool Writer::put(const std::string& name, uint16_t method, uint32_t crc, uint32_t csize, uint32_t size,
                 const uint8_t* data, std::string* err) {
    Entry e;
    e.name = name;
    e.method = method;
    e.crc = crc;
    e.csize = csize;
    e.size = size;
    e.local = uint32_t(ftell(f));
    if (!header(e) || (csize && fwrite(data, 1, csize, f) != csize))
        return fail(err, "write error");
    list.push_back(e);
    return true;
}

bool Writer::addDir(const std::string& name, std::string* err) {
    if (!f)
        return fail(err, "not open");
    return put(name.back() == '/' ? name : name + "/", 0, 0, 0, 0, nullptr, err);
}

bool Writer::addData(const std::string& name, const std::string& data, std::string* err) {
    if (!f)
        return fail(err, "not open");
    const uint8_t* d = reinterpret_cast<const uint8_t*>(data.data());
    const uint32_t crc = nilka::crypto::crc32(d, data.size());
    unsigned char* out = nullptr;
    size_t outN = 0;
    if (!data.empty() && !lodepng_deflate(&out, &outN, d, data.size(), &lodepng_default_compress_settings) &&
        outN < data.size()) {
        const bool ok = put(name, 8, crc, uint32_t(outN), uint32_t(data.size()), out, err);
        lv_free(out);
        return ok;
    }
    lv_free(out);
    return put(name, 0, crc, uint32_t(data.size()), uint32_t(data.size()), d, err);
}

bool Writer::addFile(const std::string& name, const std::string& src, bool compress, std::string* err) {
    if (!f)
        return fail(err, "not open");
    fs::Entry st;
    if (!fs::stat(src, st) || st.dir)
        return fail(err, "can't read " + src);
    if (st.size >= 0xFFFFFFFFull || uint64_t(ftell(f)) + st.size >= 0xFFFFFFF0ull)
        return fail(err, src + ": too big (zip64 is not supported)");
    FILE* in = fs::open(src, "rb");
    if (!in)
        return fail(err, "can't read " + src);
    // Стиснення: файл, результат і таблиці lodepng водночас у пам'яті; замало — краще stored, ніж відмова
    const uint64_t room = uint64_t(nilka::sys::freePsram()) + nilka::sys::freeHeap();
    if (compress && st.size && st.size <= DEFLATE_MAX && !precompressed(name) && room > st.size * 3 + 256 * 1024) {
        std::string data(size_t(st.size), '\0');
        const bool rd = fread(&data[0], 1, data.size(), in) == data.size();
        fclose(in);
        if (!rd)
            return fail(err, "can't read " + src);
        return addData(name, data, err);
    }
    // stored потоком: заголовок з нулями, дані, потім CRC/розміри на місце
    Entry e;
    e.name = name;
    e.local = uint32_t(ftell(f));
    if (!header(e)) {
        fclose(in);
        return fail(err, "write error");
    }
    std::vector<uint8_t> buf(NILKA_LITE ? 2048 : 16384);
    uint32_t crc = 0, total = 0;
    bool ok = true;
    for (size_t n; ok && (n = fread(buf.data(), 1, buf.size(), in)) > 0;) {
        ok = fwrite(buf.data(), 1, n, f) == n;
        crc = nilka::crypto::crc32(buf.data(), n, crc);
        total += uint32_t(n);
    }
    ok = ok && !ferror(in);
    fclose(in);
    if (!ok)
        return fail(err, "can't copy " + src);
    e.crc = crc;
    e.csize = e.size = total;
    const long end = ftell(f);
    uint8_t fix[12];
    w32(fix, crc);
    w32(fix + 4, total);
    w32(fix + 8, total);
    fseek(f, long(e.local) + 14, SEEK_SET);
    ok = fwrite(fix, 1, 12, f) == 12;
    fseek(f, end, SEEK_SET);
    if (!ok)
        return fail(err, "write error");
    list.push_back(e);
    return true;
}

bool Writer::close(std::string* err) {
    if (!f)
        return fail(err, "not open");
    if (list.size() > 0xFFFF) {
        abort();
        return fail(err, "too many files (max 65535)");
    }
    const uint32_t cdOff = uint32_t(ftell(f));
    bool ok = true;
    for (const Entry& e : list) {
        uint8_t h[46] = {};
        w32(h, 0x02014b50);
        w16(h + 4, 20 | 3 << 8); // версія, «Unix»
        w16(h + 6, 20);
        w16(h + 8, 0x0800);
        w16(h + 10, e.method);
        w16(h + 12, dosTime);
        w16(h + 14, dosDate);
        w32(h + 16, e.crc);
        w32(h + 20, e.csize);
        w32(h + 24, e.size);
        w16(h + 28, uint32_t(e.name.size()));
        w32(h + 38, e.dir() ? (040755u << 16 | 0x10) : (0100644u << 16));
        w32(h + 42, e.local);
        ok = ok && fwrite(h, 1, 46, f) == 46 && fwrite(e.name.data(), 1, e.name.size(), f) == e.name.size();
    }
    const uint32_t cdSize = uint32_t(ftell(f)) - cdOff;
    uint8_t end[22] = {};
    w32(end, 0x06054b50);
    w16(end + 8, uint32_t(list.size()));
    w16(end + 10, uint32_t(list.size()));
    w32(end + 12, cdSize);
    w32(end + 16, cdOff);
    ok = ok && fwrite(end, 1, 22, f) == 22;
    ok = fs::close(f) && ok;
    f = nullptr;
    if (!ok) {
        fs::remove(path);
        list.clear();
        return fail(err, "write error");
    }
    list.clear();
    return true;
}

} // namespace zip
