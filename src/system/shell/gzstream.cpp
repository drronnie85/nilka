#include "gzstream.h"

#include <lvgl.h>
#include <nilka.h>
#include <string.h>

#include <algorithm>
#include <new>

#define LODEPNG_NO_COMPILE_CPP // лише C-функції
#include "src/libs/lodepng/lodepng.h"

namespace gz {

namespace {

uint32_t crcTable[256];

void crcInit() {
    if (crcTable[1])
        return;
    for (uint32_t i = 255; i < 256; i--) { // [1] — останньою з ненульових: ознака готовності для інших тасків
        uint32_t c = i;
        for (int k = 0; k < 8; k++)
            c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        crcTable[i] = c;
    }
}

uint32_t crcUpdate(uint32_t crc, const uint8_t* d, size_t n) {
    crc = ~crc;
    while (n--)
        crc = crcTable[(crc ^ *d++) & 255] ^ (crc >> 8);
    return ~crc;
}

// ---------------------------------------------------------------- inflate (RFC 1951)

constexpr int FAST_BITS = NILKA_LITE ? 8 : 9;
constexpr size_t WINDOW = 32768, INBUF = NILKA_LITE ? 1024 : 4096;
// Вікно — сторінками, кожна береться, коли до неї дійшло: без PSRAM цілого шматка на 32 КБ у купі вже немає, а 2 КБ — є
constexpr size_t PAGE = NILKA_LITE ? 2048 : WINDOW;
constexpr size_t SPARE = 16 * 1024; // з History вікно не росте, коли вільної RAM лишилось менше

// Без PSRAM пам'яті може бракувати лише на мить (прийом WiFi бере до 8 КБ) — почекати, а не зривати розпакування
void* grab(size_t n) {
    void* p = nilka::os::reallocLarge(nullptr, n);
#if NILKA_LITE
    for (int i = 0; !p && i < 20; i++) {
        nilka::os::sleepMs(50);
        p = nilka::os::reallocLarge(nullptr, n);
    }
#endif
    return p;
}

struct Huffman {
    uint16_t fast[1 << FAST_BITS]; // символ << 4 | довжина; 0 — код довший за FAST_BITS або не існує
    uint16_t count[16];
    uint16_t symbol[288];

    // Повний набір кодів — обов'язковий (виняток: один-єдиний код відстані); false — зіпсовано
    bool build(const uint8_t* lens, int n, bool allowIncomplete) {
        memset(fast, 0, sizeof(fast));
        memset(count, 0, sizeof(count));
        for (int i = 0; i < n; i++)
            count[lens[i]]++;
        const int used = n - count[0];
        count[0] = 0;
        int left = 1;
        for (int l = 1; l < 16; l++) {
            left = (left << 1) - count[l];
            if (left < 0)
                return false;
        }
        if (left > 0 && !(allowIncomplete && used <= 1))
            return false;
        uint16_t offs[16], code[16];
        offs[1] = 0;
        code[1] = 0;
        for (int l = 1; l < 15; l++) {
            offs[l + 1] = uint16_t(offs[l] + count[l]);
            code[l + 1] = uint16_t((code[l] + count[l]) << 1);
        }
        for (int s = 0; s < n; s++) {
            const int l = lens[s];
            if (!l)
                continue;
            symbol[offs[l]++] = uint16_t(s);
            const uint32_t c = code[l]++;
            if (l > FAST_BITS)
                continue;
            uint32_t rev = 0; // у потоці код іде старшим бітом уперед
            for (int b = 0; b < l; b++)
                rev |= ((c >> b) & 1) << (l - 1 - b);
            for (uint32_t i = rev; i < (1u << FAST_BITS); i += 1u << l)
                fast[i] = uint16_t(s << 4 | l);
        }
        return true;
    }
};

class Inflater {
public:
    Inflater(const Source& in, const Sink& out, size_t windowSize, const History& past)
        : in(in), out(out), past(past), windowSize(uint32_t(windowSize)) {
    }
    ~Inflater() {
        for (uint8_t* p : pages)
            nilka::os::reallocLarge(p, 0);
    }
    bool outOfMemory() const {
        return noMemory;
    }

    bool run(std::string& err) {
        bool first = true;
        for (;;) {
            align();
            const int a = byte();
            if (a < 0) {
                if (!first)
                    return true;
                return fail(err, "empty input");
            }
            const int b = byte();
            if (a != 0x1f || b != 0x8b) {
                if (!first) // хвіст після архіву (нулі доповнення тощо) — як gzip, ігноруємо
                    return true;
                return fail(err, "not in gzip format");
            }
            first = false;
            if (!header())
                return fail(err, eof ? "unexpected end of file" : "unsupported gzip header");
            crc = 0;
            total = 0;
            winPos = flushed = 0;
            filled = 0;
            if (!blocks() || !flush()) {
                if (stopped) {
                    err.clear();
                    return false;
                }
                return fail(err, eof ? "unexpected end of file" : "corrupt data");
            }
            align();
            const uint32_t wantCrc = u32(), wantSize = u32();
            if (eof)
                return fail(err, "unexpected end of file");
            if (wantCrc != crc || wantSize != total)
                return fail(err, "checksum error");
        }
    }

    // Один потік deflate без обгортки gzip
    bool raw(std::string& err) {
        if (blocks() && flush())
            return true;
        if (!stopped)
            return fail(err, eof ? "unexpected end of file" : "corrupt data");
        err.clear();
        return false;
    }

private:
    static bool fail(std::string& err, const char* e) {
        err = e;
        return false;
    }

    int rawByte() {
        if (inPos == inLen) {
            inLen = in(inBuf, INBUF);
            inPos = 0;
            if (!inLen)
                return -1;
        }
        return inBuf[inPos++];
    }
    // Доповнити бітовий буфер; за кінцем входу — нулі, eof — коли їх справді взяли
    void fill(int need) {
        while (nbits < need) {
            const int c = rawByte();
            if (c < 0) {
                padding += 8;
                nbits += 8;
                continue;
            }
            bitbuf |= uint32_t(c) << nbits;
            nbits += 8;
        }
    }
    void drop(int n) {
        bitbuf >>= n;
        nbits -= n;
        if (nbits < padding)
            eof = true;
    }
    uint32_t bits(int n) {
        if (!n)
            return 0;
        fill(n);
        const uint32_t v = bitbuf & ((1u << n) - 1);
        drop(n);
        return v;
    }
    void align() {
        drop(nbits & 7);
    }
    int byte() { // після align
        if (nbits >= 8) {
            const int v = int(bits(8));
            return eof ? -1 : v;
        }
        return padding ? -1 : rawByte();
    }
    uint32_t u32() {
        uint32_t v = 0;
        for (int i = 0; i < 4; i++) {
            const int c = byte();
            if (c < 0) {
                eof = true;
                return 0;
            }
            v |= uint32_t(c) << (8 * i);
        }
        return v;
    }

    bool header() {
        const int method = byte(), flags = byte();
        for (int i = 0; i < 6; i++)
            byte(); // mtime, xfl, os
        if (method != 8 || flags < 0 || (flags & 0xE0))
            return false;
        auto skipString = [this] {
            int c;
            while ((c = byte()) > 0) {
            }
            return c == 0;
        };
        if (flags & 4) {
            const int lo = byte(), hi = byte();
            if (lo < 0 || hi < 0)
                return false;
            for (int n = lo | hi << 8; n > 0; n--)
                if (byte() < 0)
                    return false;
        }
        if ((flags & 8) && !skipString())
            return false;
        if ((flags & 16) && !skipString())
            return false;
        if (flags & 2) {
            byte();
            if (byte() < 0)
                return false;
        }
        return true;
    }

    int decode(const Huffman& h) {
        fill(15);
        const uint16_t f = h.fast[bitbuf & ((1u << FAST_BITS) - 1)];
        if (f) {
            drop(f & 15);
            return f >> 4;
        }
        int code = 0, first = 0, index = 0;
        uint32_t b = bitbuf;
        for (int l = 1; l < 16; l++, b >>= 1) {
            code |= int(b & 1);
            const int c = h.count[l];
            if (code - c < first) {
                drop(l);
                return h.symbol[index + (code - first)];
            }
            index += c;
            first = (first + c) << 1;
            code <<= 1;
        }
        return -1;
    }

    bool flush() {
        if (winPos == flushed)
            return true;
        while (flushed < winPos) {
            const size_t n = std::min<size_t>(winPos - flushed, PAGE - flushed % PAGE);
            const uint8_t* d = &at(flushed);
            crc = crcUpdate(crc, d, n);
            total += uint32_t(n);
            if (!out(d, n)) {
                stopped = true;
                return false;
            }
            flushed += uint32_t(n);
        }
        return true;
    }
    // Сторінка для winPos: нова, а бракує пам'яті — найдавніша (її вміст далі читає past)
    bool newPage() {
        constexpr uint32_t N = WINDOW / PAGE;
        const uint32_t cur = winPos / PAGE;
        uint8_t*& p = pages[cur];
        if (!past || nilka::sys::heapInternal().free > SPARE)
            p = static_cast<uint8_t*>(nilka::os::reallocLarge(nullptr, std::min<size_t>(PAGE, windowSize)));
        if (!p && past) {
            if (!flush())
                return false;
            for (uint32_t i = 1; !p && i < N; i++)
                std::swap(p, pages[(cur + i) % N]);
        }
        if (!p) // без History потрібна кожна, з нею — хоч одна
            p = static_cast<uint8_t*>(grab(std::min<size_t>(PAGE, windowSize)));
        noMemory = !p;
        return p;
    }
    // Байт за dist до winPos; -1 — немає
    int back(uint32_t dist) {
        const uint32_t i = (winPos - dist) & (windowSize - 1), page = i / PAGE;
        // Поточна сторінка, взята заново, старого вмісту далі за winPos не має
        if (!past || (pages[page] && !(fresh && page == winPos / PAGE && i >= winPos)))
            return at(i);
        const uint32_t pos = total + (winPos - flushed) - dist;
        if (pos < oldPos || pos >= oldPos + oldLen) {
            oldPos = pos;
            oldLen = std::min<uint32_t>(sizeof(old), total - pos);
            if (!past(oldPos, old, oldLen)) {
                oldLen = 0;
                return -1;
            }
        }
        return old[pos - oldPos];
    }
    uint8_t& at(uint32_t i) {
        return pages[i / PAGE][i % PAGE];
    }
    bool put(uint8_t c) {
        if (winPos % PAGE == 0) {
            fresh = !pages[winPos / PAGE];
            if (fresh && !newPage())
                return false;
        }
        at(winPos++) = c;
        if (winPos < windowSize)
            return true;
        if (!flush())
            return false;
        winPos = flushed = 0;
        filled = windowSize;
        return true;
    }

    bool codes(const Huffman& ll, const Huffman& dd) {
        static constexpr uint16_t LBASE[] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                             31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
        static constexpr uint8_t LEXT[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
        static constexpr uint16_t DBASE[] = {1,   2,   3,   4,   5,   7,    9,    13,   17,   25,   33,   49,   65,    97,    129,
                                             193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
        static constexpr uint8_t DEXT[] = {0, 0, 0, 0, 1, 1, 2, 2,  3,  3,  4,  4,  5,  5,  6,
                                           6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
        for (;;) {
            int s = decode(ll);
            if (s < 0 || eof)
                return false;
            if (s < 256) {
                if (!put(uint8_t(s)))
                    return false;
                continue;
            }
            if (s == 256)
                return true;
            s -= 257;
            if (s >= 29)
                return false;
            const uint32_t len = LBASE[s] + bits(LEXT[s]);
            const int d = decode(dd);
            if (d < 0 || d >= 30)
                return false;
            const uint32_t dist = DBASE[d] + bits(DEXT[d]);
            if (eof || dist > std::max(filled, winPos))
                return false;
            for (uint32_t i = 0; i < len; i++) {
                const int c = back(dist);
                if (c < 0 || !put(uint8_t(c)))
                    return false;
            }
        }
    }

    bool dynamicTables() {
        static constexpr uint8_t ORDER[] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
        const int nl = int(bits(5)) + 257, nd = int(bits(5)) + 1, nc = int(bits(4)) + 4;
        if (nl > 286 || nd > 30)
            return false;
        uint8_t lens[320] = {};
        for (int i = 0; i < nc; i++)
            lens[ORDER[i]] = uint8_t(bits(3));
        if (!lit.build(lens, 19, false))
            return false;
        memset(lens, 0, 19);
        for (int i = 0; i < nl + nd;) {
            const int s = decode(lit);
            if (s < 0 || eof)
                return false;
            if (s < 16) {
                lens[i++] = uint8_t(s);
                continue;
            }
            if (s == 16 && !i)
                return false;
            const uint8_t v = s == 16 ? lens[i - 1] : 0;
            int rep = s == 16 ? 3 + int(bits(2)) : s == 17 ? 3 + int(bits(3)) : 11 + int(bits(7));
            if (i + rep > nl + nd)
                return false;
            while (rep--)
                lens[i++] = v;
        }
        return lens[256] && lit.build(lens, nl, true) && dist.build(lens + nl, nd, true);
    }

    bool blocks() {
        bool last;
        do {
            last = bits(1) != 0;
            const uint32_t type = bits(2);
            if (eof || type == 3)
                return false;
            if (type == 0) {
                align();
                const uint32_t n = bits(16), inv = bits(16);
                if (eof || n != (~inv & 0xFFFF))
                    return false;
                for (uint32_t i = 0; i < n; i++) {
                    const int c = byte();
                    if (c < 0) {
                        eof = true;
                        return false;
                    }
                    if (!put(uint8_t(c)))
                        return false;
                }
                continue;
            }
            if (type == 1) {
                uint8_t lens[288];
                for (int i = 0; i < 288; i++)
                    lens[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
                lit.build(lens, 288, false);
                memset(lens, 5, 32);
                dist.build(lens, 32, false);
            } else if (!dynamicTables()) {
                return false;
            }
            if (!codes(lit, dist))
                return false;
        } while (!last);
        return true;
    }

    const Source& in;
    const Sink& out;
    const History& past;
    uint32_t bitbuf = 0;
    int nbits = 0, padding = 0;
    bool eof = false, stopped = false;
    size_t inPos = 0, inLen = 0;
    uint32_t winPos = 0, flushed = 0, filled = 0;
    uint32_t crc = 0, total = 0;
    Huffman lit, dist;
    uint8_t inBuf[INBUF];
    uint8_t* pages[WINDOW / PAGE] = {};
    bool noMemory = false, fresh = false;
    uint8_t old[NILKA_LITE ? 512 : 4]; // прочитане past
    uint32_t oldPos = 0, oldLen = 0;
    const uint32_t windowSize; // степінь двійки
};

} // namespace

namespace {

bool unpack(const Source& in, const Sink& out, std::string& err, bool raw, size_t size, const History& past) {
    crcInit();
    size_t win = 512;
    while (win < WINDOW && (!size || win < size))
        win *= 2;
    // До 32 КБ вікна й ~7 КБ решти: у PSRAM, не на стеку
    void* mem = grab(sizeof(Inflater));
    if (!mem) {
        err = "out of memory";
        return false;
    }
    auto* z = new (mem) Inflater(in, out, win, past);
    const bool ok = raw ? z->raw(err) : z->run(err);
    if (z->outOfMemory())
        err = "out of memory";
    z->~Inflater();
    nilka::os::reallocLarge(mem, 0);
    return ok;
}

} // namespace

bool decompress(const Source& in, const Sink& out, std::string& err, size_t size) {
    return unpack(in, out, err, false, size, nullptr);
}

bool inflate(const Source& in, const Sink& out, std::string& err, size_t size, const History& past) {
    return unpack(in, out, err, true, size, past);
}

// ---------------------------------------------------------------- стиснення

Compressor::Compressor(Sink o) : out(std::move(o)) {
    crcInit();
    buf = static_cast<uint8_t*>(nilka::os::reallocLarge(nullptr, CHUNK));
}

Compressor::~Compressor() {
    if (buf)
        nilka::os::reallocLarge(buf, 0);
}

bool Compressor::flush() {
    uint8_t* z = nullptr;
    size_t zn = 0;
    if (lodepng_deflate(&z, &zn, buf, len, &lodepng_default_compress_settings)) {
        lv_free(z);
        return false;
    }
    static constexpr uint8_t HEAD[10] = {0x1f, 0x8b, 8, 0, 0, 0, 0, 0, 0, 3}; // без імені й часу, ОС — Unix
    uint8_t tail[8];
    const uint32_t v[2] = {crcUpdate(0, buf, len), uint32_t(len)};
    for (int i = 0; i < 8; i++)
        tail[i] = uint8_t(v[i / 4] >> (8 * (i % 4)));
    const bool ok = out(HEAD, sizeof(HEAD)) && out(z, zn) && out(tail, sizeof(tail));
    lv_free(z);
    len = 0;
    any = true;
    return ok;
}

bool Compressor::write(const uint8_t* d, size_t n) {
    if (!buf)
        return false;
    while (n) {
        const size_t k = std::min(n, CHUNK - len);
        memcpy(buf + len, d, k);
        len += k;
        d += k;
        n -= k;
        if (len == CHUNK && !flush())
            return false;
    }
    return true;
}

bool Compressor::finish() {
    return buf && (len || !any ? flush() : true);
}

} // namespace gz
