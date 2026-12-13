#include "zip.h"

#include <cstdlib>
#include <cstring>

#include <lvgl.h>
#include <nilka.h>

#define LODEPNG_NO_COMPILE_CPP // лише C-функції (C++-обгортки lodepng тут не потрібні)
#include "src/libs/lodepng/lodepng.h"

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

bool Reader::open(const std::string& path, std::string* err) {
    close();
    f = fs::open(path, "rb");
    if (!f)
        return fail(err, "can't open " + path);
    fseek(f, 0, SEEK_END);
    const long size = ftell(f);
    if (size < 22)
        return close(), fail(err, "not a zip");
    // Кінець центрального каталогу: в останніх 22 + 65535 байтах (коментар)
    const long tail = size < 22 + 65535 ? size : 22 + 65535;
    std::vector<uint8_t> buf(static_cast<size_t>(tail));
    fseek(f, size - tail, SEEK_SET);
    if (fread(buf.data(), 1, buf.size(), f) != buf.size())
        return close(), fail(err, "read error");
    long eocd = -1;
    for (long i = tail - 22; i >= 0; i--)
        if (u32(&buf[size_t(i)]) == 0x06054b50) {
            eocd = i;
            break;
        }
    if (eocd < 0)
        return close(), fail(err, "not a zip");
    const uint8_t* e = &buf[size_t(eocd)];
    const uint16_t count = u16(e + 10);
    const uint32_t cdSize = u32(e + 12), cdOff = u32(e + 16);
    if (cdOff == 0xFFFFFFFF || long(cdOff) + long(cdSize) > size)
        return close(), fail(err, "zip64 / broken zip");
    std::vector<uint8_t> cd(cdSize);
    fseek(f, long(cdOff), SEEK_SET);
    if (fread(cd.data(), 1, cd.size(), f) != cd.size())
        return close(), fail(err, "read error");
    size_t p = 0;
    for (uint16_t i = 0; i < count; i++) {
        if (p + 46 > cd.size() || u32(&cd[p]) != 0x02014b50)
            return close(), fail(err, "broken central directory");
        const uint8_t* h = &cd[p];
        Entry en;
        const uint16_t flags = u16(h + 8);
        en.method = u16(h + 10);
        en.crc = u32(h + 16);
        en.csize = u32(h + 20);
        en.size = u32(h + 24);
        const uint16_t nl = u16(h + 28), xl = u16(h + 30), cl = u16(h + 32);
        en.local = u32(h + 42);
        if (p + 46 + nl > cd.size())
            return close(), fail(err, "broken central directory");
        en.name.assign(reinterpret_cast<const char*>(h + 46), nl);
        if (flags & 1)
            return close(), fail(err, en.name + ": encrypted");
        list.push_back(en);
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

bool Reader::readRaw(const Entry& e, uint8_t*& data, size_t& n, std::string* err) {
    data = nullptr;
    n = 0;
    if (!f)
        return fail(err, "not open");
    if (e.size > MAX_ENTRY || e.csize > MAX_ENTRY)
        return fail(err, e.name + ": too big");
    uint8_t lh[30];
    fseek(f, long(e.local), SEEK_SET);
    if (fread(lh, 1, 30, f) != 30 || u32(lh) != 0x04034b50)
        return fail(err, e.name + ": bad local header");
    fseek(f, long(e.local) + 30 + u16(lh + 26) + u16(lh + 28), SEEK_SET);
    uint8_t* comp = static_cast<uint8_t*>(nilka::os::reallocLarge(nullptr, e.csize ? e.csize : 1));
    if (!comp)
        return fail(err, "out of memory");
    if (fread(comp, 1, e.csize, f) != e.csize) {
        nilka::os::reallocLarge(comp, 0);
        return fail(err, e.name + ": read error");
    }
    if (e.method == 0) {
        data = comp;
        n = e.csize;
    } else if (e.method == 8) {
        unsigned char* out = nullptr;
        size_t outN = 0;
        const unsigned r = lodepng_inflate(&out, &outN, comp, e.csize, &lodepng_default_decompress_settings);
        nilka::os::reallocLarge(comp, 0);
        if (r) {
            lv_free(out);
            return fail(err, e.name + ": inflate error");
        }
        // Своїм алокатором (виклик звільняє reallocLarge)
        data = static_cast<uint8_t*>(nilka::os::reallocLarge(nullptr, outN ? outN : 1));
        if (!data) {
            lv_free(out);
            return fail(err, "out of memory");
        }
        if (outN)
            memcpy(data, out, outN);
        lv_free(out);
        n = outN;
    } else {
        nilka::os::reallocLarge(comp, 0);
        return fail(err, e.name + ": unsupported method " + std::to_string(e.method));
    }
    if (n != e.size || nilka::crypto::crc32(data, n) != e.crc) {
        nilka::os::reallocLarge(data, 0);
        data = nullptr;
        return fail(err, e.name + ": CRC mismatch");
    }
    return true;
}

bool Reader::read(const Entry& e, std::string& out, std::string* err) {
    uint8_t* d;
    size_t n;
    if (!readRaw(e, d, n, err))
        return false;
    out.assign(reinterpret_cast<const char*>(d), n);
    nilka::os::reallocLarge(d, 0);
    return true;
}

bool Reader::extract(const Entry& e, const std::string& dst, std::string* err) {
    if (e.dir()) {
        mkdirs(dst);
        return true;
    }
    uint8_t* d;
    size_t n;
    if (!readRaw(e, d, n, err))
        return false;
    mkdirs(fs::parent(dst));
    FILE* o = fs::open(dst, "wb");
    bool ok = o && fwrite(d, 1, n, o) == n;
    if (o)
        ok = fclose(o) == 0 && ok;
    nilka::os::reallocLarge(d, 0);
    if (!ok) {
        fs::remove(dst);
        return fail(err, "can't write " + dst);
    }
    return true;
}

} // namespace zip
